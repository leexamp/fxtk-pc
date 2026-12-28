/**
 * fxtk_font_stb.c — v2.4 sokol 路径的文本层 (stb_truetype + sokol_gfx)
 *
 * 与 fxtk_font.c (SDL_ttf 版) 实现同一套文本 API, 但:
 *  - 字体解析/光栅化用 vendored stb_truetype, 不依赖 SDL_ttf / SDL_Renderer
 *  - 纹理用 sokol_gfx 创建 (fxtk_sokol_tex_t), 通过驱动的 blit_tex 绘制
 *  - 纹理按 (字号, 字符串, 前景色, 背景色) 缓存, LRU 淘汰; 同时保留 CPU 侧像素,
 *    以便离屏画布(抗锯齿/自绘)走像素路径 —— 与 SDL 版行为一致
 *  - 宽度查询按字形 advance 累加 (缓存), 为逐字符排版(textedit 光标/换行)服务
 *
 * 文本绘制: 透明底文字(FX_TEXT_NOBG)走共享 1024x1024 字形图集(按字形+字号+颜色缓存),
 * 一帧内连续文字共用同一纹理槽 → 合并进同一条 GPU draw call; 实底文字与离屏路径保留整串 LRU 纹理缓存,
 * 淘汰的 GPU 句柄延迟到 sg_commit 后销毁(防止本帧待画命令引用已释放句柄)。
 */
#define _POSIX_C_SOURCE 200809L
#define STB_TRUETYPE_IMPLEMENTATION
#include "vendor/stb/stb_truetype.h"

#include "fxtk_sokol.h"
#include "fxtk_backends.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32) && !defined(ESP_PLATFORM)
  #include <sys/mman.h>
  #include <sys/stat.h>
  #include <fcntl.h>
  #include <unistd.h>
#endif

/* 框架钩子 (fxtk_draw.c 提供) */
extern int  fxtk_is_offing(void);
extern void fxtk_put_px(int x, int y, uint32_t c);
extern void fxtk_put_px_alpha(int x, int y, uint32_t c, int a);   /* v2.5.1(H3) */
extern void fxtk_text_blit(void *tex, int x, int y, int w, int h);
extern void fxtk_text_blit_sub(void *tex, int ax, int ay, int w, int h, int dx, int dy);
extern const fx_driver_t *fxtk_draw_get_driver(void);

#define FONT_MAX  8
#define TC_MAX    512   /* 实底整串纹理缓存槽(按实际使用惰性分配纹理/紧凑像素); 透明底走字形图集不占此表 */
#define ADV_CACHE 1024   /* 每字号 advance 直接映射缓存 (8KB); 命中免去 cmap 二分查找 */

typedef struct { uint32_t tag; int adv; } adv_ent_t;   /* tag = cp+1, 0 = 空槽 */

typedef struct {
    int size;
    int ok;
    stbtt_fontinfo info;
    unsigned char *data;      /* 指向全字号共享的字体文件数据 (只读, 不归本槽所有) */
    float scale;
    int ascent, descent, linegap;
    adv_ent_t adv_cache[ADV_CACHE];   /* 未缩放字形 advance (font units), 随字号槽 memset 失效 */
} font_t;

static font_t s_fonts[FONT_MAX];
static int    s_font_n = 0;
static int    s_cur_size = 16;
static char   s_path[512];

/* v2.5.6: 字号 → 设备像素 = 逻辑字号 × dpi。
 * 几何坐标走 drv->width/设计宽(物理像素), HiDPI 下物理像素翻倍; 而字号此前是绝对像素、
 * 不乘 dpi → 字相对放大后的几何小了一半 (用户实测 200% 缩放"字体过小")。
 * 测量与绘制都经 font_get(), 在这里统一乘 dpi, 两边天然一致。
 * dpi<=1 时原样返回 → 非 HiDPI 环境的渲染逐字节不变 (金图不受影响)。 */
static int font_dev_size(int size)
{
    if (size <= 0) size = s_cur_size;
    float d = fx_dpi_scale();
    if (d <= 1.0f) return size;
    int s = (int)((float)size * d + 0.5f);
    return s > 0 ? s : 1;
}

typedef struct {
    font_t *f;
    uint64_t hash;
    uint32_t age;
    int w, h;
    fxtk_sokol_tex_t tex;
    unsigned char *px;        /* 离屏路径用紧凑像素: bpp=1 存 alpha(nobg), bpp=3 存 RGB(非透明底) */
    fx_color_t fg;            /* bpp=1 时的前景色 */
    uint8_t bpp;
} tc_t;
static tc_t   s_tc[TC_MAX];
static uint32_t s_clock = 0;
int fxtk_text_created = 0;      /* 诊断: 已创建纹理数(缓存未命中) */
int fxtk_text_evicted = 0;

/* ================= 字体加载 ================= */

static const char *default_font_paths[] = {
    "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
    "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "C:/Windows/Fonts/msyh.ttc",
    "C:/Windows/Fonts/simhei.ttf",
    "C:/Windows/Fonts/arial.ttf",
    NULL
};

/* 全字号共享同一份字体文件数据: stb_truetype 的 fontinfo 各自持有指针但共享底层字节。
 * POSIX 优先只读 mmap 文件 —— 未访问的字表页不进入物理内存, 内核内存紧张时可直接回收干净页;
 * mmap 不可用回退 fx_file_read。0 号槽永不淘汰, 该缓冲随进程生命周期常驻, 各槽均不得 free。 */
static void *s_font_data = NULL;

static void *load_font_shared(const char *path, int *out_sz)
{
#if !defined(_WIN32) && !defined(ESP_PLATFORM)
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size < 2147483647LL) {
            void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
            close(fd);
            if (m != MAP_FAILED) { *out_sz = (int)st.st_size; return m; }
        } else {
            close(fd);
        }
    }
#endif
    return fx_file_read(path, out_sz);
}

void fxtk_font_init(const char *unused_path, int size)
{
    (void)unused_path;
    if (s_path[0]) return;
    const char *env = getenv("FXTK_FONT");
    const char *try_list[16];
    int n = 0;
    if (env && env[0]) try_list[n++] = env;
    for (int i = 0; default_font_paths[i] && n < 15; i++) try_list[n++] = default_font_paths[i];
    try_list[n] = NULL;

    for (int i = 0; i < n; i++) {
        int sz = 0;
        void *data = load_font_shared(try_list[i], &sz);
        if (!data || sz <= 0) continue;
        snprintf(s_path, sizeof(s_path), "%s", try_list[i]);
        /* 首个字号在此加载, 后续字号复用同一份数据 */
        font_t *f = &s_fonts[0];
        s_cur_size = size;                 /* 逻辑字号 (font_dev_size 的缺省值) */
        int devsz = font_dev_size(size);   /* 设备字号 = 逻辑 × dpi */
        s_font_data = data;
        f->data = (unsigned char *)s_font_data;
        f->ok = stbtt_InitFont(&f->info, f->data, stbtt_GetFontOffsetForIndex(f->data, 0));
        f->size = devsz;
        f->scale = f->ok ? /* v2.4.1: 字号语义对齐 SDL_ttf —— SDL_ttf 的 size 是【EM 大小】,
             * 而 ScaleForPixelHeight 是让 ascent+descent 等于 size(ascent-descent 通常比 EM 大 ~15%),
             * 于是同样名义字号在 sokol 版看着更小。改用 EM 映射后两边视觉一致。 */
            stbtt_ScaleForMappingEmToPixels(&f->info, (float)devsz) : 0.0f;
        if (f->ok) {
            stbtt_GetFontVMetrics(&f->info, &f->ascent, &f->descent, &f->linegap);
            s_font_n = 1;
            fx_log(FX_LOG_INFO, "[font-stb] %s (size=%d, ascent=%d)", s_path, devsz, f->ascent);
            return;
        }
        s_font_data = NULL;
        f->data = NULL;
        s_path[0] = 0;
    }
    fx_log(FX_LOG_ERROR, "[font-stb] 无法加载任何字体 (可用 FXTK_FONT 指定)");
}

static font_t *font_get(int size)
{
    size = font_dev_size(size);   /* 逻辑字号 → 设备像素 (× dpi), 见 font_dev_size */
    for (int i = 0; i < s_font_n; i++)
        if (s_fonts[i].size == size) return &s_fonts[i];
    if (!s_path[0] || !s_font_data || !s_fonts[0].ok) return s_font_n ? &s_fonts[0] : NULL;
    int slot = s_font_n;
    if (slot >= FONT_MAX) {          /* 满了: 淘汰最久未用的字号(1 号起, 0 号留作默认),
                                      * 旧实现直接退回 16px → 演示里"字号滑杆只能小范围缩放" */
        slot = 1;
        int cur_dev = font_dev_size(s_cur_size);   /* 保留当前逻辑字号对应的设备尺寸 */
        for (int i = 2; i < FONT_MAX; i++)
            if (s_fonts[i].size != cur_dev && s_fonts[i].size < s_fonts[slot].size) slot = i;
        memset(&s_fonts[slot], 0, sizeof(font_t));   /* data 为共享指针, 这里绝不 free */
    } else {
        s_font_n++;
    }
    font_t *f = &s_fonts[slot];
    memset(f, 0, sizeof(*f));
    f->data = (unsigned char *)s_font_data;
    f->ok = stbtt_InitFont(&f->info, f->data, stbtt_GetFontOffsetForIndex(f->data, 0));
    if (!f->ok) { memset(f, 0, sizeof(*f)); return &s_fonts[0]; }
    f->size = size;
    f->scale = /* v2.4.1: 字号语义对齐 SDL_ttf —— SDL_ttf 的 size 是【EM 大小】,
             * 而 ScaleForPixelHeight 是让 ascent+descent 等于 size(ascent-descent 通常比 EM 大 ~15%),
             * 于是同样名义字号在 sokol 版看着更小。改用 EM 映射后两边视觉一致。 */
            stbtt_ScaleForMappingEmToPixels(&f->info, (float)size);
    stbtt_GetFontVMetrics(&f->info, &f->ascent, &f->descent, &f->linegap);
    return f;
}

void  fxtk_font_set_size(int size) { if (size > 0) s_cur_size = size; }
void *fxtk_font_size(int size) { return (void *)font_get(size); }

/* v2.5.6: 补齐公开头文件声明、但两个字体后端都漏实现的 fxtk_font_height()。
 * 与 SDL_ttf 的 TTF_FontHeight 对齐: ascent - descent + linegap 换算成像素高。 */
int fxtk_font_height(int size)
{
    font_t *f = font_get(size);
    if (!f || !f->ok) return 0;
    return (int)((float)(f->ascent - f->descent + f->linegap) * f->scale + 0.5f);
}

/* ================= 文本度量 ================= */

static uint32_t utf8_next(const char *s, int *adv)
{
    const unsigned char *p = (const unsigned char *)s;
    uint32_t cp = p[0];
    if (cp < 0x80) { *adv = 1; return cp; }
    if ((cp & 0xE0) == 0xC0) { cp = ((cp & 0x1F) << 6) | (p[1] & 0x3F); *adv = 2; return cp; }
    if ((cp & 0xF0) == 0xE0) { cp = ((cp & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); *adv = 3; return cp; }
    cp = ((cp & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F); *adv = 4; return cp;
}

static int font_advance(font_t *f, uint32_t cp)
{
    adv_ent_t *e = &f->adv_cache[cp & (ADV_CACHE - 1)];
    if (e->tag == cp + 1) return e->adv;
    int a, b;
    stbtt_GetCodepointHMetrics(&f->info, (int)cp, &a, &b);
    e->tag = cp + 1; e->adv = a;
    return a;
}

static int measure(font_t *f, const char *s, int n)
{
    if (!f || !f->ok || !s) return 0;
    float w = 0.0f;
    int i = 0;
    while (s[i] && (n < 0 || i < n)) {
        int adv; uint32_t cp = utf8_next(s + i, &adv);
        w += (float)font_advance(f, cp) * f->scale;
        i += adv;
    }
    return (int)(w + 0.5f);
}

int fx_text_width(const char *s) { return measure(font_get(s_cur_size), s, -1); }

int fx_text_width_n(const char *s, int n)
{
    if (!s || n <= 0) return 0;
    return measure(font_get(s_cur_size), s, n);
}

int fxtk_text_width_size(int size, const char *t)
{
    if (!t) return 0;
    return measure(font_get(size), t, -1);
}

/* ================= 纹理缓存 ================= */

static void tc_free(tc_t *e)
{
    if (e->tex.img.id != SG_INVALID_ID || e->tex.view.id != SG_INVALID_ID)
        fxtk_sokol_defer_destroy_tex(&e->tex);   /* 延迟到本帧 sg_commit 后销毁: 待提交 draw 可能仍引用它 */
    free(e->px);
    memset(e, 0, sizeof(*e));
}

/* 把字符串光栅化成 RGBA (前景色叠在背景色上, 与 SDL 版一致) */
static unsigned char *rasterize(font_t *f, const char *s, fx_color_t fg, fx_color_t bg,
                               int *out_w, int *out_h)
{
    int w = measure(f, s, -1) + 2;
    int h = (int)((f->ascent - f->descent) * f->scale + 0.5f) + 2;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    unsigned char *px = (unsigned char *)malloc((size_t)w * h * 4);
    if (!px) return NULL;
    int nobg = (bg == FX_TEXT_NOBG);   /* v2.6: 透明背景模式 —— 只写字形覆盖度, 不铺底色 */
    unsigned char br = (unsigned char)((bg >> 16) & 0xFF), bgc = (unsigned char)((bg >> 8) & 0xFF), bb = (unsigned char)(bg & 0xFF);
    unsigned char fr = (unsigned char)((fg >> 16) & 0xFF), fgc = (unsigned char)((fg >> 8) & 0xFF), fb = (unsigned char)(fg & 0xFF);
    /* 字节序(2026-09 修正): sokol 的 SG_PIXELFORMAT_RGBA8 是标准 RGBA 布局 —— 内存第 0 字节 = R。
     * 以前这里按 B,G,R 写(说是"实测"), 那是被回读路径的双重互换骗了: 结果彩色文字/彩色底反色
     * (蓝字变橙字), 而且与顶点色互相矛盾。纹理与顶点现在统一成【byte0 = R】。 */
    if (nobg) {
        /* v2.5.1(H3): 透明底像素存【前景色】+ alpha=0; 离屏路径按 alpha 做 src-over,
         * 不再把背景色 RGB 写进缓冲(旧行为会让透明底变成实心色块)。 */
        for (int i = 0; i < w * h; i++) { px[i*4+0] = fr; px[i*4+1] = fgc; px[i*4+2] = fb; px[i*4+3] = 0; }
    } else {
        for (int i = 0; i < w * h; i++) { px[i*4+0] = br; px[i*4+1] = bgc; px[i*4+2] = bb; px[i*4+3] = 255; }
    }

    int baseline = (int)(f->ascent * f->scale + 0.5f) + 1;
    float x = 1.0f;
    int i = 0;
    while (s[i]) {
        int adv; uint32_t cp = utf8_next(s + i, &adv);
        int gw = 0, gh = 0, gx = 0, gy = 0;
        unsigned char *bmp = stbtt_GetCodepointBitmap(&f->info, f->scale, f->scale, (int)cp, &gw, &gh, &gx, &gy);
        if (bmp) {
            int ox = (int)x + gx, oy = baseline + gy;
            for (int yy = 0; yy < gh; yy++) {
                int py = oy + yy;
                if (py < 0 || py >= h) continue;
                for (int xx = 0; xx < gw; xx++) {
                    int pxx = ox + xx;
                    if (pxx < 0 || pxx >= w) continue;
                    unsigned int a = bmp[yy * gw + xx];
                    if (!a) continue;
                    unsigned char *d = &px[((size_t)py * w + pxx) * 4];
                    if (nobg) {   /* 透明底: 颜色=fg, alpha=覆盖度, 由 GPU 混合 */
                        d[0] = fr; d[1] = fgc; d[2] = fb;
                        if (a > d[3]) d[3] = (unsigned char)a;
                    } else {
                        d[0] = (unsigned char)((fr  * a + d[0] * (255 - a)) / 255);   /* R */
                        d[1] = (unsigned char)((fgc * a + d[1] * (255 - a)) / 255);   /* G */
                        d[2] = (unsigned char)((fb  * a + d[2] * (255 - a)) / 255);   /* B */
                    }
                }
            }
            stbtt_FreeBitmap(bmp, NULL);
        }
        x += (float)font_advance(f, cp) * f->scale;
        i += adv;
    }
    *out_w = w; *out_h = h;
    return px;
}

/* 64 位 FNV-1a 哈希直接存槽位 + 4 路组相联: 查找只比同组 4 个整数哈希,
 * 不再每次 lookup 做 snprintf 格式化和 128 次字符串 strcmp。 */
#define TC_SETS (TC_MAX / 4)
static uint64_t tc_hash(font_t *f, const char *s, fx_color_t fg, fx_color_t bg)
{
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    h ^= (uint64_t)(unsigned)(f ? f->size : 0) * 1099511628211ULL;
    h ^= (uint64_t)(unsigned)fg * 1099511628211ULL;
    h ^= (uint64_t)(unsigned)bg * 1099511628211ULL;
    return h;
}
static tc_t *tc_find(font_t *f, uint64_t h)
{
    int base = (int)(h & (TC_SETS - 1)) * 4;
    for (int i = base; i < base + 4; i++)
        if (s_tc[i].f == f && s_tc[i].hash == h) { s_tc[i].age = ++s_clock; return &s_tc[i]; }
    return NULL;
}

static tc_t *tc_alloc(uint64_t h)
{
    int base = (int)(h & (TC_SETS - 1)) * 4;
    int oldest = base;
    for (int i = base; i < base + 4; i++) {
        if (!s_tc[i].f) { oldest = i; break; }
        if (s_tc[i].age < s_tc[oldest].age) oldest = i;
    }
    if (s_tc[oldest].f) {
        fxtk_text_evicted++;
        tc_free(&s_tc[oldest]);
    }
    return &s_tc[oldest];
}

/* ================= 共享字形图集 (FX_TEXT_NOBG 直接上屏路径) =================
 * sokol 的非 immutable 图像底层是 3 槽轮换纹理(防 GPU 读写冒险), 跨帧内容不能保证落在当前槽。
 * 因此这里采用"槽位固定、每帧重传本帧用到的字形"模型:
 *  - 字形位图(RGBA)只在缓存未命中时光栅化并常驻小堆缓冲, 图集分配固定矩形 (ax,ay) 不挪动;
 *  - 每帧绘制前把本帧用到的不同字形用 sg_write_image_transient 上传到【当前轮换槽】一次(up_frame 去重),
 *    全部发生在 pass 绑定纹理之前 → 同一槽内像素绝对正确, 且满足 transient 当帧写过才能绑定的校验;
 *  - 所有字形共用一张图集纹理 → 相邻文字四边形全部合并进同一条 GPU draw call。
 * 图集位置耗尽时整表重置(释放 rgba、清缓存、重置货架游标), 保证任意两个存活缓存项不共享图集矩形。 */
#define GA_W 1024
#define GA_H 1024
#define GC_WAYS 4
#define GC_SETS 512

typedef struct {
    uint32_t cp1;           /* cp + 1 (0 = 空槽) */
    uint32_t scale_key;     /* f->scale * 65536 */
    uint32_t fg;            /* RGB 前景色 */
    uint32_t up_frame;      /* 最近一次上传到的 s_ga_frame 序号 */
    int16_t ax, ay, w, h, gx, gy;
    unsigned char *rgba;    /* w*h*4 字形像素(颜色=fg, alpha=覆盖度), 空格等空字形为 NULL */
} gc_ent_t;

static gc_ent_t s_gc[GC_SETS * GC_WAYS];
static sg_image s_ga_img;
static sg_view  s_ga_view;
static fxtk_sokol_tex_t s_ga_tex;
static int s_ga_sx = 1, s_ga_sy = 1, s_ga_sh = 0;
static uint32_t s_ga_frame = 1;

void fxtk_font_stb_frame_end(void) { s_ga_frame++; }

static void ga_clear_cache_entries(void)
{
    for (int i = 0; i < GC_SETS * GC_WAYS; i++) {
        free(s_gc[i].rgba);
        s_gc[i].rgba = NULL;
        s_gc[i].cp1 = 0;
    }
}

static int ga_ensure(void)
{
    if (s_ga_img.id != SG_INVALID_ID) return 1;
    s_ga_img = sg_make_image(&(sg_image_desc){
        .width = GA_W, .height = GA_H, .pixel_format = SG_PIXELFORMAT_RGBA8,
        .usage.write_transient = true, .label = "fxtk-glyph-atlas" });
    if (s_ga_img.id == SG_INVALID_ID) return 0;
    s_ga_view = sg_make_view(&(sg_view_desc){
        .texture = { .image = s_ga_img }, .label = "fxtk-glyph-atlas-view" });
    if (s_ga_view.id == SG_INVALID_ID) { sg_destroy_image(s_ga_img); s_ga_img.id = SG_INVALID_ID; return 0; }
    s_ga_tex.img = s_ga_img; s_ga_tex.view = s_ga_view; s_ga_tex.w = GA_W; s_ga_tex.h = GA_H;
    s_ga_sx = 1; s_ga_sy = 1; s_ga_sh = 0;
    ga_clear_cache_entries();
    return 1;
}

static int ga_shelf_once(int gw, int gh, int *ox, int *oy)
{
    if (s_ga_sx + gw + 1 > GA_W) {
        s_ga_sx = 1;
        s_ga_sy += s_ga_sh + 1;
        s_ga_sh = 0;
    }
    if (s_ga_sy + gh + 1 > GA_H || gw + 2 >= GA_W) return 0;
    *ox = s_ga_sx; *oy = s_ga_sy;
    s_ga_sx += gw + 1;
    if (gh > s_ga_sh) s_ga_sh = gh;
    return 1;
}

static int ga_shelf(int gw, int gh, int *ox, int *oy)
{
    if (ga_shelf_once(gw, gh, ox, oy)) return 1;
    /* 图集货架满: 整表清空(释放旧字形缓冲并释放其槽位), 保证不覆盖仍被缓存引用的旧矩形 */
    ga_clear_cache_entries();
    s_ga_sx = 1; s_ga_sy = 1; s_ga_sh = 0;
    return ga_shelf_once(gw, gh, ox, oy);
}

static int ga_glyph(font_t *f, uint32_t cp, uint32_t fg_rgb, gc_ent_t **out)
{
    uint32_t sk = (uint32_t)(f->scale * 65536.0f);
    uint32_t h = (uint32_t)(cp * 2654435761u) ^ (sk * 2246822519u) ^ (fg_rgb * 3266489917u);
    h ^= h >> 15;
    int base = (int)(h & (GC_SETS - 1)) * GC_WAYS;
    int slot = base + (int)((h >> 20) & (GC_WAYS - 1));
    for (int i = base; i < base + GC_WAYS; i++) {
        gc_ent_t *e = &s_gc[i];
        if (e->cp1 == cp + 1 && e->scale_key == sk && e->fg == fg_rgb) { *out = e; return 1; }
        if (!e->cp1) { slot = i; break; }
    }
    gc_ent_t *e = &s_gc[slot];
    int gw = 0, gh = 0, gx = 0, gy = 0;
    unsigned char *bmp = stbtt_GetCodepointBitmap(&f->info, f->scale, f->scale, (int)cp, &gw, &gh, &gx, &gy);
    if (gw > 0 && gh > 0 && bmp) {
        int ax = 0, ay = 0;
        if (!ga_shelf(gw, gh, &ax, &ay)) { stbtt_FreeBitmap(bmp, NULL); return 0; }
        unsigned char *rgba = (unsigned char *)malloc((size_t)gw * gh * 4);
        if (!rgba) { stbtt_FreeBitmap(bmp, NULL); return 0; }
        unsigned char fr = (unsigned char)(fg_rgb >> 16), fgc = (unsigned char)(fg_rgb >> 8), fb = (unsigned char)fg_rgb;
        for (int k = 0; k < gw * gh; k++) {
            rgba[k * 4 + 0] = fr; rgba[k * 4 + 1] = fgc; rgba[k * 4 + 2] = fb;
            rgba[k * 4 + 3] = bmp[k];
        }
        free(e->rgba);
        e->rgba = rgba;
        e->ax = (int16_t)ax; e->ay = (int16_t)ay;
        e->w = (int16_t)gw; e->h = (int16_t)gh;
        e->gx = (int16_t)gx; e->gy = (int16_t)gy;
        e->up_frame = 0;
    } else {
        free(e->rgba);
        e->rgba = NULL;
        e->ax = e->ay = e->w = e->h = e->gx = e->gy = 0;
    }
    if (bmp) stbtt_FreeBitmap(bmp, NULL);
    e->cp1 = cp + 1; e->scale_key = sk; e->fg = fg_rgb;
    *out = e;
    return 1;
}

static int ga_draw_string(font_t *f, const char *s, int x, int y, fx_color_t fg)
{
    const gc_ent_t *order[256];
    int16_t dxs[256], dys[256];
    int n = 0;
    const fx_driver_t *drv = fxtk_draw_get_driver();
    if (!drv || !drv->blit_tex || !ga_ensure()) return 0;
    int baseline = (int)(f->ascent * f->scale + 0.5f) + 1;
    uint32_t fg_rgb = fg & 0xFFFFFFu;
    float xf = 1.0f;
    int i = 0;
    /* 第一遍: 确保全部字形已光栅化入缓存(失败则整条回退字符串缓存路径, 不画半串) */
    while (s[i]) {
        int adv; uint32_t cp = utf8_next(s + i, &adv);
        gc_ent_t *g = NULL;
        if (!ga_glyph(f, cp, fg_rgb, &g)) return 0;
        if (g->w > 0 && g->h > 0 && g->rgba) {
            if (n >= 256) return 0;
            order[n] = g;
            dxs[n] = (int16_t)(x + (int)xf + g->gx);
            dys[n] = (int16_t)(y + baseline + g->gy);
            n++;
        }
        xf += (float)font_advance(f, cp) * f->scale;
        i += adv;
    }
    /* 第二遍: 把本帧用到的不同字形上传到当前轮换槽一次, 再发四边形 */
    for (int k = 0; k < n; k++) {
        gc_ent_t *g = (gc_ent_t *)order[k];
        if (g->up_frame != s_ga_frame) {
            sg_write_image_transient(&(sg_write_image_desc){
                .src = { .data = { g->rgba, (size_t)g->w * g->h * 4 },
                         .bytes_per_row = g->w * 4, .bytes_per_slice = (size_t)g->w * 4 * g->h },
                .dst = { .image = s_ga_img, .mip_level = 0, .x = g->ax, .y = g->ay, .slice = 0 },
                .size = { .width = g->w, .height = g->h, .num_slices = 1 } });
            g->up_frame = s_ga_frame;
        }
        fxtk_text_blit_sub(&s_ga_tex, g->ax, g->ay, g->w, g->h, dxs[k], dys[k]);
    }
    return 1;
}

/* ================= 绘制 ================= */

static void draw_pixels_offscreen(const tc_t *e, int x, int y)
{
    int w = e->w, h = e->h;
    if (!e->px) return;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            size_t k = (size_t)j * w + i;
            if (e->bpp == 1) {
                unsigned a = e->px[k];
                if (!a) continue;
                uint32_t rgb = e->fg & 0xFFFFFFu;
                if (a >= 255) fxtk_put_px(x + i, y + j, rgb);
                else fxtk_put_px_alpha(x + i, y + j, rgb, (int)a);
            } else {
                const unsigned char *p = &e->px[k * 3];
                uint32_t rgb = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
                fxtk_put_px(x + i, y + j, rgb);
            }
        }
}

void fx_draw_text_c(int x, int y, const char *s, fx_color_t fg, fx_color_t bg)
{
    if (!s || !s[0]) return;
    font_t *f = font_get(s_cur_size);
    if (!f || !f->ok) return;
    if (!fxtk_is_offing() && bg == FX_TEXT_NOBG && fx_color_alpha(fg) >= 255) {
        if (ga_draw_string(f, s, x, y, fg)) return;
    }

    uint64_t kh = tc_hash(f, s, fg, bg);
    tc_t *e = tc_find(f, kh);
    if (!e) {
        int w = 0, h = 0;
        unsigned char *rgba = rasterize(f, s, fg, bg, &w, &h);
        if (!rgba) return;
        int nobg = (bg == FX_TEXT_NOBG);
        int bpp = nobg ? 1 : 3;
        unsigned char *compact = (unsigned char *)malloc((size_t)w * h * (size_t)bpp);
        if (!compact) { free(rgba); return; }
        for (int k = 0; k < w * h; k++) {
            if (nobg) compact[k] = rgba[k * 4 + 3];
            else { compact[k * 3] = rgba[k * 4]; compact[k * 3 + 1] = rgba[k * 4 + 1]; compact[k * 3 + 2] = rgba[k * 4 + 2]; }
        }
        e = tc_alloc(kh);
        e->hash = kh;
        e->f = f; e->w = w; e->h = h; e->px = compact; e->bpp = (uint8_t)bpp;
        e->fg = fg & 0xFFFFFFu; e->age = ++s_clock;
        e->tex.img = sg_make_image(&(sg_image_desc){
            .width = w, .height = h, .pixel_format = SG_PIXELFORMAT_RGBA8,
            .usage.dynamic_update = true, .label = "fxtk-text" });
        if (e->tex.img.id == SG_INVALID_ID) { free(compact); free(rgba); memset(e, 0, sizeof(*e)); return; }
        e->tex.view = sg_make_view(&(sg_view_desc){ .texture = { .image = e->tex.img }, .label = "fxtk-text-view" });
        if (e->tex.view.id == SG_INVALID_ID) {
            sg_destroy_image(e->tex.img); free(compact); free(rgba); memset(e, 0, sizeof(*e)); return;
        }
        fxtk_text_created++;
        e->tex.w = w; e->tex.h = h;
        sg_update_image(e->tex.img, &(sg_image_data){ .mip_levels[0] = { rgba, (size_t)w * h * 4 } });
        free(rgba);   /* GPU 纹理已上传; CPU 侧只留紧凑副本供离屏路径使用 */
    }
    if (fxtk_is_offing() || e->tex.img.id == SG_INVALID_ID) {   /* 离屏画布: 走像素路径 */
        draw_pixels_offscreen(e, x, y);
        return;
    }
    fxtk_text_blit(&e->tex, x, y, e->w, e->h);
}

void fx_draw_text(int x, int y, const char *s) { fx_draw_text_c(x, y, s, FX_WHITE, FX_TEXT_NOBG); }   /* v2.6: 默认透明底 */

void fx_draw_text_c_n(int x, int y, const char *s, int n, fx_color_t fg, fx_color_t bg)
{
    if (!s || n <= 0) return;
    char sbuf[128];
    char *t = (n < (int)sizeof(sbuf) - 1) ? sbuf : (char *)malloc((size_t)n + 1);
    if (!t) return;
    memcpy(t, s, (size_t)n); t[n] = 0;
    fx_draw_text_c(x, y, t, fg, bg);
    if (t != sbuf) free(t);
}

void fxtk_draw_text_size(int size, int x, int y, const char *t, fx_color_t fg, fx_color_t bg)
{
    if (size <= 0) size = 16;
    if (size > 120) size = 120;
    int old = s_cur_size;
    s_cur_size = size;
    fx_draw_text_c(x, y, t, fg, bg);
    s_cur_size = old;
}
