/**
 * fxtk_font.c — v2 极致性能版: 文字 GPU 纹理缓存 (零 CPU 上传)
 */
#define _POSIX_C_SOURCE 200809L   /* 让 <string.h> 暴露 strdup (严格 -std 下会隐式声明) */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "fxtk.h"
#include "fxtk_backends.h"   /* v2.5.6: fx_dpi_scale —— 字号按 dpi 换算设备像素 */
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

extern SDL_Renderer *fxtk_get_sdl_renderer(void);
extern void fxtk_flush_driver_batch(void);
extern int fxtk_is_offing(void);
extern void fxtk_text_blit(void *tex,int x,int y,int w,int h);
extern void fxtk_put_px(int x, int y, uint32_t c);   /* v2.3.1: 旧声明是 uint16_t, 与定义(fxtk_draw.c uint32_t)类型冲突 UB, LTO 实证 */
extern void fxtk_put_px_alpha(int x, int y, uint32_t c, int a);   /* v2.5.1(H3) */

/* 4 路组相联: 每次查找只比对同组 4 个槽, 不再线性扫描全部槽位; 容量 64 → 512 减少多文本界面抖动 */
#define TC_SETS 128
#define TC_WAYS 4
#define TEXT_CACHE_SIZE (TC_SETS * TC_WAYS)
typedef struct {
    TTF_Font *font;
    char *s;         /* 保存完整字符串 */
    fx_color_t fg, bg;
    uint32_t hash;   /* 键哈希, 命中先比哈希再比字符串 */
    int w, h;
    SDL_Texture *tex;
    uint32_t *argb;  /* 离屏按需分配的像素副本: 仅离屏绘制过的条目保留, 纯上屏条目只占 GPU 纹理 */
    uint32_t age;
} tc_entry_t;
static tc_entry_t s_tc[TEXT_CACHE_SIZE];
static uint32_t s_tc_clock = 0;

/* ---- 字符串/键哈希 (FNV-1a) ---- */
static uint32_t str_hash(const char *s, uint32_t h)
{ while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; } return h; }
static uint32_t tc_keyhash(TTF_Font *f, const char *s, fx_color_t fg, fx_color_t bg)
{
    uint32_t h = 2166136261u;
    h = str_hash(s, h);
    h = (h ^ (uint32_t)fg) * 16777619u;
    h = (h ^ (uint32_t)bg) * 16777619u;
    h = (h ^ (uint32_t)(uintptr_t)f) * 16777619u;
    return h;
}

static tc_entry_t *tc_lookup(TTF_Font *font, const char *s, fx_color_t fg, fx_color_t bg, uint32_t h)
{
    int base = (int)(h & (TC_SETS - 1)) * TC_WAYS;
    for (int i = base; i < base + TC_WAYS; i++) {
        if (s_tc[i].s && s_tc[i].hash == h && s_tc[i].font == font &&
            s_tc[i].fg == fg && s_tc[i].bg == bg && strcmp(s_tc[i].s, s) == 0) {
            s_tc[i].age = ++s_tc_clock;
            return &s_tc[i];
        }
    }
    return NULL;
}
static tc_entry_t *tc_evict(uint32_t h)
{
    int base = (int)(h & (TC_SETS - 1)) * TC_WAYS;
    int min_i = base;
    for (int i = base; i < base + TC_WAYS; i++) {
        if (!s_tc[i].s) { min_i = i; goto found; }
        if (s_tc[i].age < s_tc[min_i].age) min_i = i;
    }
    free(s_tc[min_i].s);
    free(s_tc[min_i].argb);
    if (s_tc[min_i].tex) SDL_DestroyTexture(s_tc[min_i].tex);
found:
    memset(&s_tc[min_i], 0, sizeof(s_tc[min_i]));
    return &s_tc[min_i];
}

static TTF_Font *g_font = NULL;
static int g_font_size = 16;
static char s_font_path[160];

/* v2.5.6: 字号 → 设备像素 = 逻辑字号 × dpi (与 stb 后端同一语义)。
 * HiDPI 下物理帧缓冲翻倍, 字号若不乘 dpi 会相对几何小一半(用户实测 200% "字体过小")。
 * 测量(TTF_SizeUTF8)与绘制都用设备字号, 两边一致; dpi<=1 原样返回 → 现有渲染/金图零变化。 */
static int font_dev_size(int size)
{
    if (size <= 0) return g_font_size > 0 ? g_font_size : 16;   /* 0 = 当前设备字号(防重复乘 dpi) */
    float d = fx_dpi_scale();
    if (d <= 1.0f) return size;
    int s = (int)((float)size * d + 0.5f);
    return s > 0 ? s : 1;
}

void fxtk_font_init(const char *unused_path, int size)
{
    (void)unused_path;
    if (TTF_Init() == -1) {
        printf("TTF_Init failed: %s\n", TTF_GetError());
        return;
    }
    int devsz = font_dev_size(size);
    const char *env = getenv("FXTK_FONT");
    const char *fb[] = {
        env,
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/arial.ttf",
    };
    for (int i = 0; i < (int)(sizeof(fb)/sizeof(fb[0])); i++) {
        if (!fb[i]) continue;
        g_font = TTF_OpenFont(fb[i], devsz);
        if (g_font) {
            snprintf(s_font_path, sizeof(s_font_path), "%s", fb[i]);
            printf("[font] SUCCESS: %s (h=%d)\n", s_font_path, TTF_FontHeight(g_font));
            g_font_size = devsz;
            return;
        }
    }
    printf("[font] ALL FAILED!\n");
}

/* ---- 文本宽度缓存 (v2.3) ----
 * 旧实现 fx_text_width/fxtk_text_width_size 每次都调 TTF_SizeUTF8; 而按钮/标签每帧都要量文字宽度
 * (2816 控件压测下每帧 1276 次), 该耗时在 libSDL2_ttf 内部, gprof 看不到却是大头。
 * 开放寻址哈希表, 查找 ~50ns, 对比 TTF 的微秒级。 */
#define WC_SIZE 4096
#define WC_PROBES 16
typedef struct { TTF_Font *f; char *key; uint32_t hash; int w; } wc_entry_t;
static wc_entry_t s_wc[WC_SIZE];
static void wc_clear(void)
{ for (int i = 0; i < WC_SIZE; i++) { free(s_wc[i].key); s_wc[i].key = NULL; } }
static int wc_get(TTF_Font *f, const char *s, int *w)
{
    uint32_t h = str_hash(s, 2166136261u ^ (uint32_t)(uintptr_t)f);
    for (int i = 0; i < WC_PROBES; i++) {
        int k = (int)((h + (uint32_t)i) & (WC_SIZE - 1));
        if (!s_wc[k].key) return 0;
        if (s_wc[k].hash == h && s_wc[k].f == f && strcmp(s_wc[k].key, s) == 0) { *w = s_wc[k].w; return 1; }
    }
    return 0;
}
static void wc_put(TTF_Font *f, const char *s, int w)
{
    /* 有界开放寻址 + 满链覆盖首槽: 不再像旧版 75% 满载就全表清空重建导致测量抖动 */
    uint32_t h = str_hash(s, 2166136261u ^ (uint32_t)(uintptr_t)f);
    int victim = -1;
    for (int i = 0; i < WC_PROBES; i++) {
        int k = (int)((h + (uint32_t)i) & (WC_SIZE - 1));
        if (!s_wc[k].key) { victim = k; break; }
        if (s_wc[k].hash == h && s_wc[k].f == f && strcmp(s_wc[k].key, s) == 0) { s_wc[k].w = w; return; }
    }
    if (victim < 0) {
        victim = (int)(h & (WC_SIZE - 1));
        free(s_wc[victim].key);
        s_wc[victim].key = NULL;
    }
    s_wc[victim].key = strdup(s);
    if (!s_wc[victim].key) return;
    s_wc[victim].f = f; s_wc[victim].hash = h; s_wc[victim].w = w;
}

int fx_text_width(const char *s)
{
    if (!g_font || !s) return 0;
    int w;
    if (wc_get(g_font, s, &w)) return w;
    int h;
    TTF_SizeUTF8(g_font, s, &w, &h);
    wc_put(g_font, s, w);
    return w;
}

static void blit_argb_pixels(const uint32_t *argb, int w, int h, int x, int y)
{
    for (int ty = 0; ty < h; ty++)
        for (int tx = 0; tx < w; tx++) {
            uint32_t p = argb[ty*w+tx];
            unsigned a = (p >> 24) & 0xFF;
            if (!a) continue;
            uint32_t rgb = (p >> 16) & 0xFFFFFF;
            if (a >= 255) fxtk_put_px(x+tx, y+ty, rgb);
            else fxtk_put_px_alpha(x+tx, y+ty, rgb, (int)a);
        }
}

static SDL_Texture *make_argb_tex(SDL_Renderer *ren, const uint32_t *argb, int w, int h, int nobg)
{
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (tex) {
        SDL_UpdateTexture(tex, NULL, argb, w * 4);
        SDL_SetTextureBlendMode(tex, nobg ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    }
    return tex;
}

void fx_draw_text_c(int x, int y, const char *s, fx_color_t fg, fx_color_t bg)
{
    if (!g_font || !s) return;
    SDL_Renderer *ren = fxtk_get_sdl_renderer();
    if (!ren) return;

    int offing = fxtk_is_offing();
    int nobg = (bg == FX_TEXT_NOBG);
    uint32_t kh = tc_keyhash(g_font, s, fg, bg);
    tc_entry_t *hit = tc_lookup(g_font, s, fg, bg, kh);
    if (hit && offing && hit->argb) {
        blit_argb_pixels(hit->argb, hit->w, hit->h, x, y);
        return;
    }
    if (hit && hit->tex && !offing) {
        fxtk_text_blit(hit->tex, x, y, hit->w, hit->h);   /* 偏移+裁剪 */
        return;
    }
    if (hit && hit->argb && !offing) {
        /* 离屏缓存条目首次上屏: 直接用已有像素建纹理, 不重跑 TTF */
        hit->tex = make_argb_tex(ren, hit->argb, hit->w, hit->h, nobg);
        if (hit->tex) {
            fxtk_text_blit(hit->tex, x, y, hit->w, hit->h);
            return;
        }
    }

    /* 24bit RGB 直接取通道 */
    uint8_t r_fg = (uint8_t)((fg >> 16) & 0xFF);
    uint8_t g_fg = (uint8_t)((fg >> 8) & 0xFF);
    uint8_t b_fg = (uint8_t)(fg & 0xFF);
    SDL_Color c_fg = {r_fg, g_fg, b_fg, 255};

    SDL_Surface *surf = TTF_RenderUTF8_Blended(g_font, s, c_fg);
    if (!surf) return;

    SDL_Surface *fmt_surf = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(surf);
    if (!fmt_surf) return;

    uint8_t r_bg = (uint8_t)((bg >> 16) & 0xFF);
    uint8_t g_bg = (uint8_t)((bg >> 8) & 0xFF);
    uint8_t b_bg = (uint8_t)(bg & 0xFF);

    uint32_t *src_px = (uint32_t *)fmt_surf->pixels;
    int w = fmt_surf->w;
    int h = fmt_surf->h;
    int pitch = fmt_surf->pitch / 4;

    uint32_t *argb_buf = (uint32_t *)malloc((size_t)w * h * 4);
    if (!argb_buf) { SDL_FreeSurface(fmt_surf); return; }
    for (int ty = 0; ty < h; ty++) {
        for (int tx = 0; tx < w; tx++) {
            uint32_t p = src_px[ty * pitch + tx];
            uint8_t alpha = (p >> 24) & 0xFF;
            uint8_t r = (p >> 16) & 0xFF;
            uint8_t g = (p >> 8) & 0xFF;
            uint8_t b = p & 0xFF;
            if (nobg) {
                argb_buf[ty * w + tx] = ((uint32_t)alpha << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            } else {
                uint8_t fr = (r * alpha + r_bg * (255 - alpha)) / 255;
                uint8_t fg_v = (g * alpha + g_bg * (255 - alpha)) / 255;
                uint8_t fb = (b * alpha + b_bg * (255 - alpha)) / 255;
                argb_buf[ty * w + tx] = 0xFF000000 | ((uint32_t)fr << 16) | ((uint32_t)fg_v << 8) | fb;
            }
        }
    }
    SDL_FreeSurface(fmt_surf);

    if (hit) {
        /* 已有 GPU 纹理但首次走离屏: 原地补上 CPU 像素副本供后续离屏复用, 不淘汰原有纹理 */
        hit->argb = argb_buf;
        hit->w = w; hit->h = h;
        hit->age = ++s_tc_clock;
        blit_argb_pixels(argb_buf, w, h, x, y);
        return;
    }

    tc_entry_t *slot = tc_evict(kh);
    char *scpy = strdup(s);
    if (!scpy) {
        if (offing) blit_argb_pixels(argb_buf, w, h, x, y);
        else { SDL_Texture *t = make_argb_tex(ren, argb_buf, w, h, nobg); if (t) fxtk_text_blit(t, x, y, w, h); if (t) SDL_DestroyTexture(t); }
        free(argb_buf);
        return;
    }
    slot->font = g_font;
    slot->s = scpy;
    slot->fg = fg; slot->bg = bg;
    slot->hash = kh;
    slot->w = w; slot->h = h;
    slot->age = ++s_tc_clock;
    if (offing) {
        slot->argb = argb_buf;
        slot->tex = NULL;
        blit_argb_pixels(argb_buf, w, h, x, y);
    } else {
        /* 纯上屏字符串不常驻 CPU 像素缓冲, 建完 GPU 纹理即释放 */
        slot->argb = NULL;
        slot->tex = make_argb_tex(ren, argb_buf, w, h, nobg);
        if (!slot->tex) blit_argb_pixels(argb_buf, w, h, x, y);
        else fxtk_text_blit(slot->tex, x, y, w, h);
        free(argb_buf);
    }
}

void fx_draw_text(int x, int y, const char *s)
{
    fx_draw_text_c(x, y, s, FX_WHITE, FX_TEXT_NOBG);   /* v2.5.1(H3): 与 sokol 一致, 默认透明底 */
}

int fx_text_width_n(const char *s, int n)
{
    if (!s || n <= 0) return 0;
    char sbuf[80];
    char *t = (n < (int)sizeof(sbuf)) ? sbuf : (char *)malloc((size_t)n + 1);   /* v2.3: 短串免 malloc (逐字符测量路径调用极频繁) */
    if (!t) return 0;
    memcpy(t, s, (size_t)n); t[n] = 0;
    int w = fx_text_width(t);
    if (t != sbuf) free(t);
    return w;
}
void fx_draw_text_c_n(int x, int y, const char *s, int n, fx_color_t fg, fx_color_t bg)
{
    if (!s || n <= 0) return;
    char *t = (char *)malloc((size_t)n + 1);
    if (!t) return;   /* v2.3.1: OOM 防护 */
    memcpy(t, s, (size_t)n); t[n] = 0;
    fx_draw_text_c(x, y, t, fg, bg);
    free(t);
}

#define FC_N 8
static struct { int size; TTF_Font *f; } s_fc[FC_N];
static void tc_drop_font(TTF_Font *ft)
{ for(int i=0;i<TEXT_CACHE_SIZE;i++) if(s_tc[i].font==ft){ if(s_tc[i].tex)SDL_DestroyTexture(s_tc[i].tex);
free(s_tc[i].argb); free(s_tc[i].s);
s_tc[i].tex=NULL;s_tc[i].argb=NULL;s_tc[i].s=NULL;s_tc[i].fg=s_tc[i].bg=0;s_tc[i].font=NULL;s_tc[i].age=0;s_tc[i].hash=0; }
  wc_clear();   /* 宽度缓存按字体指针索引, 字体销毁后必须失效 (防指针复用读到旧宽度) */ }
void fxtk_font_set_size(int size)
{
    TTF_Font *f = (TTF_Font *)fxtk_font_size(size);
    if (f) g_font = f;
}
void *fxtk_font_size(int size)
{
    size = font_dev_size(size);   /* 逻辑字号 → 设备像素 (× dpi) */
    if (size <= 0 || !s_font_path[0]) return g_font;
    for (int k = 0; k < FC_N; k++)
        if (s_fc[k].f && s_fc[k].size == size) return s_fc[k].f;
    static int s_fail[8];
    for (int k=0;k<8;k++) if(s_fail[k]==size) return g_font;
    TTF_Font *f = TTF_OpenFont(s_font_path, size);
    if (!f) { for(int k=0;k<8;k++) if(!s_fail[k]){s_fail[k]=size;break;} fprintf(stderr, "[fontcache] size=%d OPEN FAIL: %s\n", size, TTF_GetError()); return g_font; }
    int slot=-1; 
    for(int k=0;k<FC_N;k++) if(!s_fc[k].f){slot=k;break;}
    if(slot<0){ slot=0;
    if (s_fc[0].f!=g_font){ tc_drop_font(s_fc[0].f); TTF_CloseFont(s_fc[0].f); }
    s_fc[0].f=NULL; s_fc[0].size=0; }   /* 别关正在用的 g_font, 防 use-after-free */
    s_fc[slot].f=f; s_fc[slot].size=size;
    return f;
}
/* v2.5.6: 公开头文件早就声明了它, 但两个字体后端都没实现 —— 调用即链接失败。
 * 语义与 TTF_FontHeight 一致: 该字号的行高(像素), 供垂直居中/多行排版使用。 */
int fxtk_font_height(int size)
{
    TTF_Font *f = (TTF_Font *)fxtk_font_size(size);
    return f ? TTF_FontHeight(f) : 0;
}
int fxtk_text_width_size(int size, const char *t)
{
    TTF_Font *f = (TTF_Font *)fxtk_font_size(size);
    int w, h;
    if (!f || !t) return 0;
    if (wc_get(f, t, &w)) return w;   /* v2.3: 宽度缓存 (旧: 每帧每控件一次 TTF_SizeUTF8) */
    TTF_SizeUTF8(f, t, &w, &h);
    wc_put(f, t, w);
    return w;
}
void fxtk_draw_text_size(int size, int x, int y, const char *t, fx_color_t fg, fx_color_t bg)
{
    if (size <= 0) size = 16;
    if (size > 120) size = 120;   /* 防超大窗口字号撑爆 */
    TTF_Font *old = g_font;
    g_font = (TTF_Font *)fxtk_font_size(size);
    fx_draw_text_c(x, y, t, fg, bg);
    g_font = old;
}
