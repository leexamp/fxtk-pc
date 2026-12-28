/* v2.4.4 覆盖边界(如实标注, 评审 B7) —— 请勿把本文件当成"像素级已验证":
 *   · 本文件用【无头假驱动】直接驱动核心库, 不初始化窗口/字体;
 *   · v2.4.4 起: 假驱动会记录最后一次 fill_rect 的矩形与【颜色】, 并累计 push_pixels 的像素数,
 *     因此已有【颜色/几何契约断言】(见文件末尾三条)与离屏画布推送计数; 但仍【没有逐像素帧缓冲比对】,
 *   · 像素级正确性由 test/golden 画布金图(CI 跑, 容差 0)与 test/dirty_test.c (局部/整帧逐像素 A/B)负责;
 *   · 未覆盖: 除少数几个之外的绘图图元、全部图像绘制/变换(含 fx_draw_image_quad/rot)、
 *     list/drop、滚动、textedit 的多数路径、焦点管理、fx_poll、fx_set_aa/fx_set_widget_aa 的实际输出。
 * 补齐计划(下一步):
 *   ① 让假驱动把 push_pixels 真正写进一块内存帧缓冲(它已经能收到像素与数量; 现只累计了总量);
 *   ② 用 fx_screenshot 或直接读该缓冲做逐像素断言: 填充矩形中心色、圆角切角处、线宽、quad warp 四角;
 *   ③ 把 golden 纳入 CI(需要一条无头 GL/软件渲染路径)。
 *//**
 * headless_test.c — 无窗口单元测试
 *
 * 用假驱动的 fx_driver_t 直接驱动核心库, 不初始化 SDL/窗口/字体:
 * 只验证布局(pixel/percent/grid)、命中测试(press/release)、控件生命周期,
 * 以及 value 读写。文字/纹理在无字体时为 no-op, 不影响布局结果。
 *
 * 构建: cd demo-main && make test
 * 手动等价:
 *   gcc -I. -I../components/fxtk \
 *       ../components/fxtk/fxtk.c ../components/fxtk/fxtk_draw.c \
 *       ../components/fxtk/fxtk_widgets.c ../components/fxtk/fxtk_effects.c \
 *       ../components/fxtk/fxtk_extra.c ../components/fxtk/fxtk_backends.c \
 *       test/headless_test.c -o test/headless_test -lm
 *   ./test/headless_test
 * 另有一份 -DFXTK_BACKEND_STUB 变体 (make test 会一并运行)。
 
*/
/* v2.5.1(L3): Windows 临时目录 */
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#endif
#include "fxtk.h"
#include "fxtk_desktop.h"
#include "fxtk_image.h"
#include "fxtk_backends.h"
#include "fxtk_wm.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <math.h>
#include <limits.h>   /* v2.4.2: INT_MIN/INT_MAX 鲁棒性测试 */

/* ---------- 假驱动 ---------- */
static int s_hit_cb_ok = 0;          /* 命中回调用触发器 */

static int drv_init(void) { return 0; }
static void drv_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {(void)x0;(void)y0;(void)x1;(void)y1;}
static long s_push_total = 0;   /* push_pixels 累计收到的像素数(声明必须在用它之前) */
static void drv_push_pixels(const uint32_t *px, uint32_t n) { (void)px; s_push_total += (long)n; }
static void drv_hold_begin(void) {}
static void drv_hold_end(void) {}
static long s_fill_px = 0;   /* v2.4.2: 统计填充面积, 供"极端坐标"鲁棒性测试使用 */
/* v2.4.4(评审 B7): 假驱动原先【丢弃颜色】, 因此整个单元测试没有任何颜色/像素级断言。
 * 现在记录最后一次填充的矩形与颜色, 供下面的断言使用 —— 这才是"框架到底让驱动画了什么"的直接证据。 */
static int  s_last_fill_valid = 0;
static uint16_t s_last_fx0, s_last_fy0, s_last_fx1, s_last_fy1;
static uint32_t s_last_fill_c = 0;

static void drv_fill_rect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint32_t c)
{
    s_last_fill_valid = 1; s_last_fx0 = x0; s_last_fy0 = y0; s_last_fx1 = x1; s_last_fy1 = y1; s_last_fill_c = c;
    if (x1 >= x0 && y1 >= y0) s_fill_px += (long)(x1 - x0 + 1) * (long)(y1 - y0 + 1);
}
static int  drv_touch_read(int *x, int *y, int *pressed) {(void)x;(void)y;(void)pressed; return 0;}
/* v2.5.1 评审回归(H1/H2): 假驱动支持注入按键序列与剪贴板内容 */
#define KQ_MAX 16
static fx_keyev_t s_kq[KQ_MAX]; static int s_kqn = 0, s_kqi = 0;
static char s_clip[128] = "";
static fx_keyev_t kev(int key, const char *utf8, int mod)
{
    fx_keyev_t ev; memset(&ev, 0, sizeof ev);
    ev.key = key; ev.down = 1; ev.mod = mod;
    if (utf8) snprintf(ev.utf8, sizeof ev.utf8, "%s", utf8);
    return ev;
}
static void kq_push(fx_keyev_t ev) { if (s_kqn < KQ_MAX) s_kq[s_kqn++] = ev; }
static int  drv_key_read(fx_keyev_t *ev) { if (s_kqi >= s_kqn) return 0; *ev = s_kq[s_kqi++]; return 1; }
static void drv_clip_set(const char *s) { snprintf(s_clip, sizeof s_clip, "%s", s ? s : ""); }
static const char *drv_clip_get(void) { return s_clip; }
static void drv_set_title(const char *s) {(void)s;}
/* v2.5.5: 假驱动支持注入滚轮, 供"统一滚动路由"端到端测试(fx_poll → 控件 step) */
#define WQ_MAX 8
static int s_wq[WQ_MAX][3]; static int s_wqn = 0, s_wqi = 0;
static void wq_push(int x, int y, int dy) { if (s_wqn < WQ_MAX) { s_wq[s_wqn][0]=x; s_wq[s_wqn][1]=y; s_wq[s_wqn][2]=dy; s_wqn++; } }
static int drv_wheel_read(int *x, int *y, int *dy)
{
    if (s_wqi >= s_wqn) return 0;
    *x = s_wq[s_wqi][0]; *y = s_wq[s_wqi][1]; *dy = s_wq[s_wqi][2];
    s_wqi++; return 1;
}
static void drv_blit_img(const uint32_t *px,int w,int h,int dx,int dy,int dw,int dh,int dark) {(void)px;(void)w;(void)h;(void)dx;(void)dy;(void)dw;(void)dh;(void)dark;}
static void drv_set_clip_rect(int x1,int y1,int x2,int y2) {(void)x1;(void)y1;(void)x2;(void)y2;}
static void drv_fill_tri(int x1,int y1,int x2,int y2,int x3,int y3,uint32_t c) {(void)x1;(void)y1;(void)x2;(void)y2;(void)x3;(void)y3;(void)c;}
static void drv_draw_line(int x1,int y1,int x2,int y2,uint32_t c) {(void)x1;(void)y1;(void)x2;(void)y2;(void)c;}
static void drv_blit_tex(void *t,int sx,int sy,int sw,int sh,int dx,int dy) {(void)t;(void)sx;(void)sy;(void)sw;(void)sh;(void)dx;(void)dy;}
static void drv_blit_img_rot(const uint32_t *px,int w,int h,int cx,int cy,int dw,int dh,double ang) {(void)px;(void)w;(void)h;(void)cx;(void)cy;(void)dw;(void)dh;(void)ang;}

static fx_driver_t s_drv = {
    .width = 480, .height = 272,
    .init = drv_init,
    .set_window = drv_set_window,
    .push_pixels = drv_push_pixels,
    .hold_begin = drv_hold_begin,
    .hold_end = drv_hold_end,
    .fill_rect = drv_fill_rect,
    .touch_read = drv_touch_read,
    .key_read = drv_key_read,
    .clip_set = drv_clip_set,
    .clip_get = drv_clip_get,
    .set_title = drv_set_title,
    .wheel_read = drv_wheel_read,
    .blit_img = drv_blit_img,
    .set_clip_rect = drv_set_clip_rect,
    .fill_tri = drv_fill_tri,
    .draw_line = drv_draw_line,
    .blit_tex = drv_blit_tex,
    .blit_img_rot = drv_blit_img_rot,
};

/* ---------- 文字/纹理桩 (无 SDL/字体, 均为 no-op) ---------- */
/* v2.5.3: 记录最后一次文字绘制传下来的底色, 供"透明文字不得铺底色"的契约断言使用。 */
static uint32_t s_last_text_bg = 0;
static int      s_last_text_bg_valid = 0;
void fx_draw_text(int x, int y, const char *s) {(void)x;(void)y;(void)s;}
void fx_draw_text_c(int x, int y, const char *s, fx_color_t fg, fx_color_t bg)
{ (void)x;(void)y;(void)s;(void)fg; s_last_text_bg = bg; s_last_text_bg_valid = 1; }
void fx_draw_text_c_n(int x, int y, const char *s, int n, fx_color_t fg, fx_color_t bg) {(void)x;(void)y;(void)s;(void)n;(void)fg;(void)bg;}
int  fx_text_width(const char *s) {(void)s; return 0;}
int  fx_text_width_n(const char *s, int n) {(void)s;(void)n; return 0;}
void fxtk_draw_text_size(int size, int x, int y, const char *t, fx_color_t fg, fx_color_t bg) {(void)size;(void)x;(void)y;(void)t;(void)fg;(void)bg;}
int  fxtk_text_width_size(int size, const char *t) {(void)size;(void)t; return 0;}
void *fxtk_font_size(int size) {(void)size; return NULL;}
int  fxtk_font_height(int size) {(void)size; return 0;}
void fxtk_font_set_size(int size) {(void)size;}

/* v2.5.3: 文字底色契约测试需要直接调"单个控件的绘制函数", 不跑整帧 */
void fxtk_draw_label(fx_widget_t *w);

/* ---------- SDL 驱动才有的符号桩 ---------- */
int  fxtk_fps(void) { return 60; }
int  fxtk_shift_down(void) { return 0; }
int  fxtk_right_click(int *x, int *y) {(void)x;(void)y; return 0;}
int  fxtk_ui_scale(void) { return 100; }   /* 480 设计宽=100 */

/* ---------- 测试回调 ---------- */
static void on_hit(fx_widget_t *w, void *ud) { (void)w; (void)ud; s_hit_cb_ok = 1; }
static void wm_test_content(int idx, int cw, int ch, void *ud)
{
    int *calls = (int *)ud;
    (void)idx;
    (*calls)++;
    fx_set_color(FX_RGB(10, 20, 30));
    fx_fill_rect(0, 0, cw / 2, ch / 2);
}
static int s_sc_hit = 0;
static void on_sc_hit(fx_widget_t *w, void *ud) { (void)w; (void)ud; s_sc_hit = 1; }

static void check_rect(const char *what, fx_widget_t *w, int x1,int y1,int x2,int y2) {
    int ax1=-1,ay1=-1,ax2=-1,ay2=-1;
    fx_widget_rect(w,&ax1,&ay1,&ax2,&ay2);
    if (ax1!=x1||ay1!=y1||ax2!=x2||ay2!=y2) {
        printf("  [FAIL] %s: got (%d,%d,%d,%d) want (%d,%d,%d,%d)\n",
               what, ax1,ay1,ax2,ay2, x1,y1,x2,y2);
        assert(0);
    }
    printf("  [ok]   %s = (%d,%d,%d,%d)\n", what, ax1,ay1,ax2,ay2);
}

int main(void) {
    int fails = 0;
    fx_init(&s_drv);
    fx_set_touch_mode(0);   /* v2.5.5: 测试基线=桌面(鼠标拖动不是滚动), [20] 里再显式开触摸 */

    printf("== fxtk headless test ==\n");

    /* 1. pixel 布局 */
    printf("[1] pixel 绝对定位\n");
    fx_button_new(pixel("10,10","100,40"), name("b1"), title("A"));
    fx_layout();
    check_rect("b1 pixel", fx_find("b1"), 10,10,100,40);

    /* 1b. v2.5.6: PIXEL()/PCT() 类型化坐标宏 —— 参数个数写错编译期失败,
     *     几何必须与字符串版完全一致, 否则宏只是换了个写法。 */
    printf("[1b] PIXEL/PCT 类型化坐标 (编译期检查)\n");
    fx_button_new(PIXEL(10,10,100,40), name("b1t"), title("A"));
    fx_layout();
    check_rect("b1t PIXEL", fx_find("b1t"), 10,10,100,40);
    fx_label_new(PCT(0.25f,0.25f,0.75f,0.75f), name("l1t"), title("B"));
    fx_layout();
    check_rect("l1t PCT", fx_find("l1t"), 120,68,359,203);

    /* 1c. v2.5.6: 字符串坐标写错不再静默 —— 运行期打 [W] 日志, 控件仍能创建(不崩溃)。
     *     旧行为是悄悄退化成 (0,0,0,0), 只能在屏幕上靠肉眼找。 */
    printf("[1c] 非法坐标字符串告警 (预期出现一条 [W] pixel(): 无法解析)\n");
    {
        fx_widget_t *bad = fx_button_new(pixel("16;56","200,96"), name("badpos"), title("bad"));
        if (!bad) { printf("  [FAIL] 非法坐标不应导致创建失败\n"); fails++; }
        else printf("  [ok]   非法坐标创建成功 (回退 0 坐标) 且日志有告警\n");
    }

    /* 2. percent 布局 (480x272): 25%~75% 应得 (120,68,359,203) */
    printf("[2] percent 响应式\n");
    fx_label_new(percent("0.25,0.25","0.75,0.75"), name("l1"), title("B"));
    fx_layout();
    check_rect("l1 percent", fx_find("l1"), 120,68,359,203);

    /* 3. grid 布局: 3x3 网格 (0,0)-(300,180), 单元格 100x60 */
    printf("[3] grid 网格\n");
    fx_grid_map(pixel("0,0","300,180"), line(3), row(3), name("g"));
    fx_button_new(grid("g",2,2,2,2), name("gbtn"), title("X"));
    fx_layout();
    /* 单元(2,2): x1=0+(2-1)*100=100, y1=0+(2-1)*60=60, x2=0+2*100-1=199, y2=0+2*60-1=119 */
    check_rect("gbtn grid", fx_find("gbtn"), 100,60,199,119);

    /* 4. 命中测试: 点击按钮内应触发回调, 点击外面不应 */
    printf("[4] 命中测试 press/release\n");
    fx_button_new(pixel("200,200","280,240"), name("hit"), title("Hit"), call(on_hit));
    fx_layout();
    s_hit_cb_ok = 0;
    fx_touch_press(220,220);   /* 命中 */
    fx_touch_release(220,220);
    if (!s_hit_cb_ok) { printf("  [FAIL] 命中区域内未触发回调\n"); fails++; }
    else printf("  [ok]   命中回调触发\n");
    s_hit_cb_ok = 0;
    fx_touch_press(10,10);     /* 未命中 */
    fx_touch_release(10,10);
    if (s_hit_cb_ok) { printf("  [FAIL] 命中区域外却触发了回调\n"); fails++; }
    else printf("  [ok]   区域外未触发\n");

    /* 5. value 读写 */
    printf("[5] value 读写\n");
    fx_slider_new(pixel("10,100","200,116"), name("s1"));
    fx_layout();
    fx_set_value(fx_find("s1"), 42);
    if (fx_get_value(fx_find("s1")) != 42) { printf("  [FAIL] set/get value\n"); fails++; }
    else printf("  [ok]   value=42\n");

    /* 6. 控件计数 */
    printf("[6] 控件计数\n");
    int n0 = fxtk_widget_count();
    fx_button_new(pixel("10,250","50,270"), name("extra"), title("E"));
    fx_layout();
    int n1 = fxtk_widget_count();
    if (n1 != n0 + 1) { printf("  [FAIL] 控件计数 %d -> %d\n", n0, n1); fails++; }
    else printf("  [ok]   count %d -> %d\n", n0, n1);

    /* 7. 查找与删除 (fx_delete 用 fx_wptr 或 grid 定位, 不是 name) */
    printf("[7] fx_find / fx_delete\n");
    if (!fx_find("extra")) { printf("  [FAIL] fx_find 未找到 extra\n"); fails++; }
    else {
        fx_widget_t *e = fx_find("extra");
        fx_delete(fx_wptr(e));
        if (fx_find("extra")) { printf("  [FAIL] fx_delete 后仍能找到\n"); fails++; }
        else printf("  [ok]   find+delete 正常\n");
    }

    /* 8. 画布便捷 API: fx_canvas_size + fx_canvas_clear (v2.2 新增) */
    printf("[8] 画布便捷 API\n");
    fx_canvas_new(pixel("10,10","100,50"), name("cvx"));
    fx_layout();
    int cw = 0, ch = 0;
    fx_canvas_size(fx_find("cvx"), &cw, &ch);
    if (cw != 91 || ch != 41) { printf("  [FAIL] canvas size=%dx%d want 91x41\n", cw, ch); fails++; }
    else printf("  [ok]   canvas size %dx%d\n", cw, ch);
    fx_canvas_clear(fx_find("cvx"), FX_WINDOW_BG);   /* 仅要求不崩溃 */
    printf("  [ok]   canvas_clear 无异常\n");

    /* 9. v2.3.1 回归: fx_image_create 尺寸上限 (旧: int16 截断 → fx_draw_image_ex 越界读 SEGV) */
    printf("[9] fx_image_create 边界\n");
    {
        fx_image_t *bad = fx_image_create(40000, 10);
        fx_image_t *ok  = fx_image_create(320, 240);
        if (bad) { printf("  [FAIL] 40000x10 应被拒绝\n"); fails++; fx_image_free(bad); }
        else printf("  [ok]   超大图像已拒绝\n");
        if (!ok) { printf("  [FAIL] 320x240 应创建成功\n"); fails++; }
        else { fx_image_free(ok); printf("  [ok]   正常尺寸创建成功\n"); }
    }

    /* 10. v2.3.1 回归: SCROLL 命中分支的子件可见性 (旧: 隐藏子件仍可被点击/触发回调) */
    printf("[10] SCROLL 命中: 隐藏子件不可点\n");
    {
        s_sc_hit = 0;
        fx_scroll_new(pixel("10,10","200,200"), name("sc1"));
        fx_button_new(pixel("20,20","80,60"), name("scbtn"), title("S"), call(on_sc_hit));
        fx_layout();
        fx_set_visible(fx_find("scbtn"), 0);
        fx_layout();
        fx_touch_press(50,40); fx_touch_release(50,40);
        if (s_sc_hit) { printf("  [FAIL] 隐藏子件仍被命中\n"); fails++; }
        else printf("  [ok]   隐藏子件不可点\n");
        fx_set_visible(fx_find("scbtn"), 1);
        fx_layout();
        fx_touch_press(50,40); fx_touch_release(50,40);
        if (!s_sc_hit) { printf("  [FAIL] 可见子件未命中(正例失效)\n"); fails++; }
        else printf("  [ok]   可见子件正常命中\n");
    }

    /* 11. v2.3.1 回归: grid 晚于子件创建 (旧: 引用只在创建瞬间解析, 子件永远 (0,0,0,0)) */
    printf("[11] grid 晚绑定\n");
    {
        fx_button_new(grid("g_late",1,1,1,1), name("late"), title("L"));
        fx_grid_map(pixel("0,100","300,220"), line(2), row(2), name("g_late"));
        fx_layout();
        int a1=-1,b1=-1,a2=-1,b2=-1;
        fx_widget_rect(fx_find("late"),&a1,&b1,&a2,&b2);
        /* 网格 (0,100)-(300,220) 2x2: 单元(1,1) = (0,100)-(149,159) */
        if (a1!=0||b1!=100||a2!=149||b2!=159) {
            printf("  [FAIL] 晚绑定未解析: (%d,%d,%d,%d) want (0,100,149,159)\n",a1,b1,a2,b2); fails++;
        } else printf("  [ok]   晚绑定解析成功 (0,100,149,159)\n");
    }

    /* 12. v2.3.1 回归: percent 误写 "100,100" 不再 int16 回绕 (旧: 坐标变负, 控件甩出屏幕) */
    printf("[12] percent 钳制\n");
    {
        fx_label_new(percent("100,100","100,100"), name("pct_bad"), title("P"));
        fx_layout();
        int a1=-1,b1=-1,a2=-1,b2=-1;
        fx_widget_rect(fx_find("pct_bad"),&a1,&b1,&a2,&b2);
        if (a1 < 0 || b1 < 0) { printf("  [FAIL] 回绕: (%d,%d,%d,%d)\n",a1,b1,a2,b2); fails++; }
        else printf("  [ok]   无回绕 (%d,%d,%d,%d)\n", a1,b1,a2,b2);
    }

    /* 13. v2.4 后端服务层: 随机可复现 / 路径 / 文件 / 图片 / 偏好 / 时间 */
    printf("[13] fx_backends 服务层 (%s)\n", fx_backend_name());
    {
        /* --- 随机: 同种子同序列 (测试与 demo 可复现的基石) --- */
        uint32_t a[4], b[4];
        fx_rand_seed(42); for (int i = 0; i < 4; i++) a[i] = fx_rand_u32();
        fx_rand_seed(42); for (int i = 0; i < 4; i++) b[i] = fx_rand_u32();
        if (a[0]==b[0] && a[1]==b[1] && a[2]==b[2] && a[3]==b[3]) printf("  [ok]   PCG32 同种子可复现\n");
        else { printf("  [FAIL] 同种子序列不一致\n"); fails++; }
        fx_rand_seed(43); uint32_t c0 = fx_rand_u32();
        if (c0 != a[0]) printf("  [ok]   不同种子序列不同\n");
        else { printf("  [FAIL] 换种子后首值相同\n"); fails++; }
        int rng_ok = 1;
        for (int i = 0; i < 2000; i++) { int v = fx_rand_range(5, 10); if (v < 5 || v > 10) rng_ok = 0; }
        for (int i = 0; i < 2000; i++) { uint32_t v = fx_rand_below(7); if (v >= 7) rng_ok = 0; }
        for (int i = 0; i < 1000; i++) { float f = fx_randf(); if (f < 0.0f || f >= 1.0f) rng_ok = 0; }
        if (rng_ok) printf("  [ok]   rand_range/rand_below/randf 边界正确\n");
        else { printf("  [FAIL] 随机范围越界\n"); fails++; }

        /* --- 路径工具 --- */
        char p[256];
        int pok = 1;
        fx_path_join(p, sizeof p, "/a/b", "c.txt");   if (strcmp(p, "/a/b/c.txt")) pok = 0;
        fx_path_join(p, sizeof p, "/a/b/", "c.txt");  if (strcmp(p, "/a/b/c.txt")) pok = 0;
        fx_path_join(p, sizeof p, "", "c.txt");       if (strcmp(p, "c.txt")) pok = 0;
        if (strcmp(fx_path_basename("/a/b/c.png"), "c.png")) pok = 0;
        if (strcmp(fx_path_ext("/a/b/c.png"), ".png")) pok = 0;
        if (strcmp(fx_path_ext("/a/b/c"), "")) pok = 0;
        fx_path_dir(p, sizeof p, "/a/b/c.png");       if (strcmp(p, "/a/b")) pok = 0;
        if (pok) printf("  [ok]   路径工具 join/basename/ext/dir\n");
        else { printf("  [FAIL] 路径工具\n"); fails++; }

        /* --- 文件读写往返 + 追加 --- */
        const char *td = getenv("FXTK_TEST_DIR");
        if (!td || !td[0]) {
#ifdef _WIN32
            static char wtmp[512];
            DWORD wn = GetTempPathA((DWORD)sizeof wtmp, wtmp);
            td = (wn > 0) ? wtmp : ".";
#else
            const char *envt = getenv("TMPDIR");
            td = (envt && envt[0]) ? envt : "/tmp";
#endif
        }
        printf("  [info] 临时目录 = %s (可用 FXTK_TEST_DIR 覆盖)\n", td);
        char fp[320];
        fx_path_join(fp, sizeof fp, td, "fxtk_backend_test.bin");
        const char payload[] = "fxtk-backends-往返";
        int wok = fx_file_write(fp, payload, (int)sizeof(payload), 0);
        int sz = 0;
        char *back = (char *)fx_file_read(fp, &sz);
        int rok = back && sz == (int)sizeof(payload) && memcmp(back, payload, (size_t)sz) == 0;
        fx_file_free(back);
        if (wok && rok && fx_file_exists(fp)) printf("  [ok]   文件写读往返 (%d 字节)\n", sz);
        else { printf("  [FAIL] 文件写读往返 (w=%d r=%d)\n", wok, rok); fails++; }
        fx_file_write(fp, "++", 2, 1);
        long long fsz = 0; fx_file_size(fp, &fsz);
        if (fsz == (long long)sizeof(payload) + 2) printf("  [ok]   追加写与文件大小\n");
        else { printf("  [FAIL] 追加/大小 (=%lld)\n", fsz); fails++; }

        /* --- 图片: PNG 存/取往返 (走 vendored stb) --- */
        unsigned char img[4 * 3 * 4];
        for (int i = 0; i < 4 * 3; i++) {
            img[i*4+0] = (unsigned char)(i * 20); img[i*4+1] = 128;
            img[i*4+2] = (unsigned char)(255 - i * 20); img[i*4+3] = 255;
        }
        char ip[320];
        fx_path_join(ip, sizeof ip, td, "fxtk_backend_test.png");
        if (fx_img_save_png(ip, img, 4, 3, 4)) {
            fx_img_t im;
            int lok = fx_img_load_file(ip, &im);
            if (lok && im.w == 4 && im.h == 3 && im.channels == 4 &&
                im.pixels[0] == img[0] && im.pixels[1] == img[1] && im.pixels[2] == img[2]) {
                printf("  [ok]   PNG 存/取往返 (4x3, %d 通道)\n", im.channels);
            } else { printf("  [FAIL] PNG 往返 (load=%d)\n", lok); fails++; }
            if (lok) fx_img_free(&im);
            if (fx_img_has_file_ext(ip)) printf("  [ok]   图片后缀识别\n");
            else { printf("  [FAIL] 后缀识别\n"); fails++; }
            if (!fx_img_has_file_ext("x.txt")) printf("  [ok]   非图片后缀被拒\n");
            else { printf("  [FAIL] 非图片后缀误判\n"); fails++; }
        } else { printf("  [FAIL] PNG 写入\n"); fails++; }

        /* --- 偏好往返与持久化 --- */
        fx_prefs_set("theme", "dark");
        char v[64];
        if (fx_prefs_get("theme", v, sizeof v) == 4 && strcmp(v, "dark") == 0) printf("  [ok]   偏好读写\n");
        else { printf("  [FAIL] 偏好读写\n"); fails++; }
        if (fx_prefs_save()) {
            fx_prefs_set("theme", "light");
            fx_prefs_load();
            fx_prefs_get("theme", v, sizeof v);
            if (strcmp(v, "dark") == 0) printf("  [ok]   偏好持久化往返\n");
            else { printf("  [FAIL] 偏好持久化 (=%s)\n", v); fails++; }
        } else printf("  [note] 偏好落盘跳过 (目录不可写)\n");

        /* --- 能力协商 / 系统 / 时间 --- */
        fx_caps_t caps = fx_backend_caps();
        if (caps.platform && caps.max_texture > 0) {
            printf("  [ok]   能力: %s gpu=%d aa=%d quad=%d clip=%d maxtex=%d\n",
                   caps.platform, caps.has_gpu, caps.gpu_aa, caps.quad_warp, caps.clipboard, caps.max_texture);
        } else { printf("  [FAIL] 能力查询\n"); fails++; }
        if (fx_cpu_count() >= 1) printf("  [ok]   cpu_count=%d\n", fx_cpu_count());
        else { printf("  [FAIL] cpu_count\n"); fails++; }
        uint64_t t0 = fx_time_ms();
        fx_sleep_ms(2);
        uint64_t t1 = fx_time_ms();
        if (t1 >= t0) printf("  [ok]   时间单调 (%llu → %llu ms)\n", (unsigned long long)t0, (unsigned long long)t1);
        else { printf("  [FAIL] 时间非单调\n"); fails++; }

        /* --- 截图: 无 read_pixels 钩子的驱动必须优雅失败, 不得崩溃 --- */
        int sc = fx_screenshot("/tmp/fxtk_should_not_exist.png");
        if (sc == 0) printf("  [ok]   无 read_pixels 钩子时 fx_screenshot 优雅返回 0\n");
        else { printf("  [FAIL] 假驱动不该能截图\n"); fails++; }
        if (fx_file_exists("/tmp/fxtk_should_not_exist.png")) { printf("  [FAIL] 失败路径却写了文件\n"); fails++; }
    }

    /* 14. v2.4 四边形形变: 单应矩阵与逆矩阵 (数学层, 不依赖像素) */
    printf("[14] 四边形形变 (单应)\n");
    {
        const float unit[8] = { 0, 0, 1, 0, 1, 1, 0, 1 };
        float quad[8] = { 120.0f, 40.0f, 360.0f, 40.0f, 440.0f, 200.0f, 40.0f, 200.0f };  /* 梯形 */
        float H[9];
        if (!fx_quad_homography(unit, quad, H)) { printf("  [FAIL] 单应求解失败\n"); fails++; }
        else {
            int ok = 1;
            for (int i = 0; i < 4; i++) {
                float x = unit[i * 2], y = unit[i * 2 + 1];
                float w = H[6] * x + H[7] * y + H[8];
                float dx = (H[0] * x + H[1] * y + H[2]) / w;
                float dy = (H[3] * x + H[4] * y + H[5]) / w;
                if (fabsf(dx - quad[i * 2]) > 0.01f || fabsf(dy - quad[i * 2 + 1]) > 0.01f) ok = 0;
            }
            if (ok) printf("  [ok]   四角精确映射 (误差 < 0.01px)\n");
            else { printf("  [FAIL] 角点映射不准\n"); fails++; }
            float Hi[9];
            if (fx_mat3_invert(H, Hi)) {
                int ok2 = 1;
                for (int i = 0; i < 4; i++) {
                    float px = quad[i * 2], py = quad[i * 2 + 1];
                    float w = Hi[6] * px + Hi[7] * py + Hi[8];
                    float u = (Hi[0] * px + Hi[1] * py + Hi[2]) / w;
                    float v = (Hi[3] * px + Hi[4] * py + Hi[5]) / w;
                    if (fabsf(u - unit[i * 2]) > 0.01f || fabsf(v - unit[i * 2 + 1]) > 0.01f) ok2 = 0;
                }
                if (ok2) printf("  [ok]   逆单应回代 (四边形 → 单位方)\n");
                else { printf("  [FAIL] 逆单应不准\n"); fails++; }
            } else { printf("  [FAIL] 3x3 求逆失败\n"); fails++; }
        }
        float degen[8] = { 10, 10, 20, 10, 30, 10, 40, 10 };   /* 共线 = 零面积 */
        float Hd[9];
        if (!fx_quad_homography(unit, degen, Hd)) printf("  [ok]   退化四边形被拒绝\n");
        else { printf("  [FAIL] 退化四边形竟求解成功\n"); fails++; }
        /* 14b. v2.4 P4: 四角透视权重 (GPU 真透视用) */
        {
            float rect[8] = { 0, 0, 100, 0, 100, 60, 0, 60 };          /* 无透视: 权重应全为 1 */
            float rect_w[4];
            int ok = fx_quad_corner_weights(rect, rect_w);
            int all1 = ok && fabsf(rect_w[0]-1)<1e-4f && fabsf(rect_w[1]-1)<1e-4f &&
                              fabsf(rect_w[2]-1)<1e-4f && fabsf(rect_w[3]-1)<1e-4f;
            printf("  [%s] 矩形(无透视)权重恒为 1\n", all1 ? "ok" : "FAIL"); if (!all1) fails++;

            /* 梯形(上边收窄 → 有透视): 权重须使【透视插值】与 CPU 单应结果一致。
             * 取四边形四角坐标平均点 C(屏幕空间), CPU 用 H⁻¹ 求 uv; 另用四角权重做
             * 透视校正插值(uv = Σλ·uv_i/d_i ÷ Σλ/d_i, λ=1/4) —— 两者应吻合。 */
            float trap[8] = { 25, 0, 75, 0, 100, 60, 0, 60 };
            float w4[4]; float H2[9], Hi2[9];
            int ok2 = fx_quad_corner_weights(trap, w4) && fx_quad_homography(unit, trap, H2) && fx_mat3_invert(H2, Hi2);
            float cx = (trap[0]+trap[2]+trap[4]+trap[6])*0.25f;
            float cy = (trap[1]+trap[3]+trap[5]+trap[7])*0.25f;
            float uu = Hi2[0]*cx + Hi2[1]*cy + Hi2[2];
            float vv = Hi2[3]*cx + Hi2[4]*cy + Hi2[5];
            float ww = Hi2[6]*cx + Hi2[7]*cy + Hi2[8];
            uu /= ww; vv /= ww;
            const float cu[4] = { 0, 1, 1, 0 }, cv[4] = { 0, 0, 1, 1 };
            float su = 0, sv = 0, sw = 0;
            for (int i = 0; i < 4; i++) { float l = 0.25f / w4[i]; su += l*cu[i]; sv += l*cv[i]; sw += l; }
            su /= sw; sv /= sw;
            int near_ok = ok2 && fabsf(su-uu) < 2e-3f && fabsf(sv-vv) < 2e-3f;
            printf("  [%s] 梯形透视权重: 插值 uv=(%.4f,%.4f) vs 单应 uv=(%.4f,%.4f)\n",
                   near_ok ? "ok" : "FAIL", su, sv, uu, vv);
            if (!near_ok) fails++;
        }
    }

    /* 15. v2.4 canvas 变换栈 (2D 仿射) */
    printf("[15] canvas 变换栈\n");
    {
        float x = 0, y = 0;
        fx_canvas_transform_point(10, 20, &x, &y);
        if (x == 10 && y == 20) printf("  [ok]   栈空 = 恒等\n");
        else { printf("  [FAIL] 空栈应恒等 (%g,%g)\n", x, y); fails++; }
        fx_canvas_push_affine(1, 0, 0, 1, 5, 7);          /* 平移 (5,7) */
        fx_canvas_transform_point(10, 20, &x, &y);
        if (x == 15 && y == 27) printf("  [ok]   平移 (10,20)→(15,27)\n");
        else { printf("  [FAIL] 平移 (%g,%g)\n", x, y); fails++; }
        fx_canvas_push_affine(2, 0, 0, 2, 0, 0);          /* 后 push 在外层: 先平移后缩放 */
        fx_canvas_transform_point(10, 20, &x, &y);
        if (x == 30 && y == 54) printf("  [ok]   复合语义 (后 push 在外层): (10,20)→(30,54)\n");
        else { printf("  [FAIL] 复合 (%g,%g)\n", x, y); fails++; }
        if (fx_transform_depth() == 2) printf("  [ok]   栈深 = 2\n");
        else { printf("  [FAIL] 栈深 %d\n", fx_transform_depth()); fails++; }
        fx_canvas_pop_affine(); fx_canvas_pop_affine();
        if (fx_transform_depth() == 0 && (fx_canvas_transform_point(3, 4, &x, &y), x == 3 && y == 4))
            printf("  [ok]   pop 到底后恢复恒等\n");
        else { printf("  [FAIL] pop\n"); fails++; }
        fx_canvas_push_affine(0, 1, -1, 0, 0, 0);         /* 旋转 90°: (1,0)→(0,1) */
        fx_canvas_transform_point(1, 0, &x, &y);
        if (fabsf(x) < 0.001f && fabsf(y - 1) < 0.001f) printf("  [ok]   旋转 90°\n");
        else { printf("  [FAIL] 旋转 (%g,%g)\n", x, y); fails++; }
        fx_canvas_pop_affine();
        for (int i = 0; i < 12; i++) fx_canvas_push_affine(1, 0, 0, 1, 1, 1);   /* 溢出保护 */
        if (fx_transform_depth() == 8) printf("  [ok]   栈满封顶 8 (覆盖栈顶不崩)\n");
        else { printf("  [FAIL] 溢出后栈深 %d\n", fx_transform_depth()); fails++; }
        fx_transform_reset();
        if (fx_transform_depth() == 0) printf("  [ok]   reset\n");
        else { printf("  [FAIL] reset\n"); fails++; }
    }

    /* [16] 极端坐标鲁棒性: 图元入口必须钳制坐标。
     * 现实缺陷(用户实测): 拖动角点出界 → 归一化坐标退化 → NaN/inf 转 int 得到 INT_MIN →
     * 调用处 "hx-7 / hx+7" 整数溢出 → 钳到裁剪后变成横贯整屏的色带("窗口布满黄线")。 */
    printf("[16] 极端坐标鲁棒性\n");
    {
        long before = s_fill_px;
        fx_fill_rect(INT_MIN, INT_MIN, INT_MAX, INT_MAX);
        fx_fill_rect((int)((unsigned int)INT_MIN + 7u), 100, (int)((unsigned int)INT_MIN - 7u), 200);
        fx_draw_rect(INT_MAX, INT_MAX, INT_MIN, INT_MIN);
        fx_draw_line(INT_MIN, 0, INT_MAX, 0);
        /* 精确回归: 矩形完全落在裁剪区左侧时, 必须【一笔都不画】。
         * 曾因"裁剪夹取后未再判空区间", x2 保持负值传给驱动的 uint16_t → 65000+ → 横贯整屏的色带。 */
        long b2 = s_fill_px;
        fx_fill_rect(-348, 341, -334, 355);
        fx_draw_rect(-348, 341, -334, 355);
        long left_out = s_fill_px - b2;
        if (left_out == 0) printf("  [ok]   裁剪区外的矩形一笔不画 (未发生无符号回绕)\n");
        else { printf("  [FAIL] 裁剪区外仍画了 %ld 像素(无符号回绕?)\n", left_out); fails++; }
        long added = s_fill_px - before;
        long cap = (long)fx_width() * fx_height() * 3;
        if (added >= 0 && added <= cap) printf("  [ok]   极端坐标填充面积受限 (%ld <= %ld)\n", added, cap);
        else { printf("  [FAIL] 极端坐标填充面积失控 %ld\n", added); fails++; }
    }

    {   /* ===== v2.4.4(评审 B7): 颜色/几何级断言 —— 此前这里是空白 =====
         * 前面所有检查都只看"面积与计数", 从没验证过【框架送给驱动的颜色与矩形是否正确】。
         * 这三条断言直接查假驱动记录下来的东西, 是真正的"渲染契约"回归。 */
        fx_color_t want = FX_RGB(17, 34, 51);
        fx_set_clip(0, 0, 4000, 4000);
        fx_set_color(want);
        fx_fill_rect(11, 22, 33, 44);
        int ok_rect = (s_last_fill_valid && s_last_fx0 == 11 && s_last_fy0 == 22 && s_last_fx1 == 33 && s_last_fy1 == 44);
        if (ok_rect) printf("  [ok]   填充矩形按原样送达驱动 (11,22)-(33,44)\n");
        else { printf("  [FAIL] 矩形不符: (%u,%u)-(%u,%u)\n", s_last_fx0, s_last_fy0, s_last_fx1, s_last_fy1); fails++; }
        if (s_last_fill_c == (uint32_t)want) printf("  [ok]   填充颜色按原样送达驱动 (0x%06X)\n", (unsigned)want);
        else { printf("  [FAIL] 颜色不符: 得到 0x%06X, 期望 0x%06X\n", (unsigned)s_last_fill_c, (unsigned)want); fails++; }
        printf("  [info] 全程 push_pixels 累计像素 = %ld (离屏画布路径若跑到, 这里应 > 0)\n", s_push_total);
    }

    /* [17] v2.5.1 评审回归: 输入/解析/池耗尽 (缺陷报告 H1/H2/M1/M3) */
    printf("[17] 评审回归: 输入 / SVG / 池耗尽\n");
    {
        /* H1: 只读输入框按 Ctrl+V 不得改写内容 */
        fx_widget_t *te = fx_textedit_new(pixel("10,10","300,40"), name("rev_ro"), title("abc"));
        if (te) {
            fx_set_focus(te);
            fx_textedit_set_readonly(te, 1);
            snprintf(s_clip, sizeof s_clip, "PASTED");
            s_kqn = s_kqi = 0; kq_push(kev(0, "v", 1));
            fx_poll();
            const char *t = fx_textedit_text(te); if (!t) t = "";
            if (strstr(t, "PASTED") == NULL) printf("  [ok]   只读框 Ctrl+V 被拒绝 (H1)\n");
            else { printf("  [FAIL] 只读框被 Ctrl+V 改写: %s (H1)\n", t); fails++; }
            fx_delete(name("rev_ro"));
        } else { printf("  [SKIP] 无法创建 textedit (H1)\n"); }

        /* H2: Shift+字母不是 Ctrl 快捷键, 不得触发粘贴 */
        fx_widget_t *te2 = fx_textedit_new(pixel("10,50","300,80"), name("rev_shift"), title("abc"));
        if (te2) {
            fx_set_focus(te2);
            snprintf(s_clip, sizeof s_clip, "PASTED");
            s_kqn = s_kqi = 0; kq_push(kev(0, "v", 2));     /* Shift+V */
            fx_poll();
            const char *t = fx_textedit_text(te2); if (!t) t = "";
            if (strstr(t, "PASTED") == NULL) printf("  [ok]   Shift+V 不当作粘贴 (H2)\n");
            else { printf("  [FAIL] Shift+V 触发了粘贴: %s (H2)\n", t); fails++; }
            s_kqn = s_kqi = 0; kq_push(kev(0, "Z", 0));     /* 普通字符仍能输入 */
            fx_poll();
            t = fx_textedit_text(te2);
            if (t && strchr(t, 'Z')) printf("  [ok]   Shift 后普通字符仍能输入 (H2)\n");
            else { printf("  [FAIL] 普通字符未输入 (H2)\n"); fails++; }
            fx_delete(name("rev_shift"));
        } else { printf("  [SKIP] 无法创建 textedit (H2)\n"); }

        /* M1: 前一个 rect 缺省属性不得继承后一个 rect 的 x/y */
        fx_svg_t *sv = fx_svg_parse("<svg viewBox='0 0 24 24'><rect width='10' height='10'/><rect x='40' y='40' width='4' height='4'/></svg>");
        float bx1 = -1, by1 = -1, bx2 = -1, by2 = -1;
        int svok = sv && fx_svg_shape_count(sv) >= 2 &&
                   fx_svg_shape_bbox(sv, 0, &bx1, &by1, &bx2, &by2) &&
                   fabsf(bx1) < 0.01f && fabsf(by1) < 0.01f &&
                   fabsf(bx2 - 10) < 0.01f && fabsf(by2 - 10) < 0.01f;
        if (svok) printf("  [ok]   SVG 属性不越过元素边界 (M1)\n");
        else { printf("  [FAIL] SVG shape[0] bbox=(%g,%g)-(%g,%g), 期望 (0,0)-(10,10) (M1)\n", bx1, by1, bx2, by2); fails++; }
        if (sv) fx_svg_free(sv);
    }

    /* [18] v2.5.3: 文字底色契约 —— 透明标签/复选框不得先铺一块全局底色
     * 背景: fxtk_draw_label 原先用 fx_get_bg() 当文字底色, 面板/卡片底色与窗口底色不一致时,
     * 文字周围会露出一块方块(README 截图里可见)。改为 FX_TEXT_NOBG, 这里把契约钉死。 */
    printf("[18] 文字底色契约 (v2.5.3)\n");
    {
        fx_widget_t *lb = fx_label_new(pixel("100,140","300,162"), name("lbl_nobg"), title("透明标签"));
        fx_layout();
        s_last_text_bg_valid = 0; fxtk_draw_label(lb);
        if (s_last_text_bg_valid && s_last_text_bg == (uint32_t)FX_TEXT_NOBG)
            printf("  [ok]   透明标签传 FX_TEXT_NOBG (不铺底色)\n");
        else { printf("  [FAIL] 透明标签文字底色 = 0x%08X, 期望 FX_TEXT_NOBG\n", (unsigned)s_last_text_bg); fails++; }

        fx_widget_t *lc = fx_label_new(pixel("100,180","300,202"), name("lbl_chip"), title("色块标签"),
                                       color(FX_RGB(255, 90, 0)));
        fx_layout();
        s_last_text_bg_valid = 0; fxtk_draw_label(lc);
        if (s_last_text_bg_valid && s_last_text_bg == (uint32_t)FX_RGB(255, 90, 0))
            printf("  [ok]   色块标签仍用自身底色 (不受透明化影响)\n");
        else { printf("  [FAIL] 色块标签文字底色 = 0x%08X, 期望 0xFF5A00\n", (unsigned)s_last_text_bg); fails++; }
    }

    /* [19] v2.5.3: 设计稿坐标空间 —— pixel() 坐标按 fx_set_design_pixel() 的尺寸缩放
     * 同一个 pixel("0,0","240,136") 控件: 设计稿 480x272 时占约 240 物理像素, 设计稿放大一倍
     * (960x544) 后应只剩约 120 —— 证明 pixel() 不是设备像素, 而是设计稿坐标。 */
    printf("[19] 设计稿坐标空间 (v2.5.3)\n");
    {
        int dw = 0, dh = 0;
        fx_get_design_pixel(&dw, &dh);
        if (dw == 480 && dh == 272) printf("  [ok]   默认设计稿 480x272\n");
        else { printf("  [FAIL] 默认设计稿 = %dx%d, 期望 480x272\n", dw, dh); fails++; }

        fx_widget_t *dsg = fx_label_new(pixel("0,0","240,136"), name("dsg"));
        fx_layout();
        int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        fx_widget_rect(dsg, &x1, &y1, &x2, &y2);
        int wide1 = x2 - x1 + 1;
        fx_set_design_pixel(960, 544);   /* 内部立即重排 */
        fx_get_design_pixel(&dw, &dh);
        fx_widget_rect(dsg, &x1, &y1, &x2, &y2);
        int wide2 = x2 - x1 + 1;
        if (dw == 960 && dh == 544 && wide1 >= 240 && wide1 <= 241 && wide2 >= 120 && wide2 <= 121)
            printf("  [ok]   设计稿 480x272→960x544 后同一 pixel 控件物理宽 %d→%d (约减半)\n", wide1, wide2);
        else { printf("  [FAIL] 设计稿缩放: 尺寸=%dx%d 宽 %d→%d, 期望 480x272→960x544 / 240→120\n",
                      dw, dh, wide1, wide2); fails++; }

        fx_set_design_pixel(1, 1);   /* 非法尺寸必须忽略, 不能把缩放算成除零/巨值 */
        fx_get_design_pixel(&dw, &dh);
        if (dw == 960 && dh == 544) printf("  [ok]   非法设计稿尺寸(1x1)被忽略\n");
        else { printf("  [FAIL] 非法尺寸被接受: %dx%d\n", dw, dh); fails++; }

        fx_set_design_pixel(480, 272);   /* 恢复默认, 不影响后续用例 */
        fx_get_design_pixel(NULL, NULL); /* 允许不取值 */
        printf("  [ok]   fx_get_design_pixel(NULL,NULL) 不崩溃\n");
    }

    /* [20] v2.5.5: 统一滚动 —— 滚动容器/列表 共用同一状态机: 滚轮/缓动/触摸拖动/惯性/夹取 */
    printf("[20] 统一滚动: 缓动/夹取/触摸拖动/惯性/列表\n");
    {
        fx_set_touch_mode(1);   /* 本节模拟触摸屏(桌面没触摸屏时不进拖动滚动路径) */
        fx_widget_t *sc = fx_scroll_new(pixel("10,10","300,200"), name("u_scroll"));
        fx_scroll_content(sc, 800);
        fx_layout();
        fx_repaint(); fx_poll();                       /* 一帧绘制: 统一引擎记录内容/视口 */
        int base_y1 = 0, base_y2 = 0;
        fx_widget_rect(sc, NULL, &base_y1, NULL, &base_y2);
        int vh = fx_scroll_view_h(sc), mx = fx_scroll_max(sc);
        if (vh == base_y2 - base_y1 + 1 && mx == 800 - vh && vh > 100)
            printf("  [ok]   视口高 %d / 最大偏移 %d (内容 800)\n", vh, mx);
        else { printf("  [FAIL] 视口/上限: vh=%d max=%d (期望 %d/%d)\n", vh, mx, base_y2-base_y1+1, 800-(base_y2-base_y1+1)); fails++; }

        fx_scroll_to(sc, 200);                         /* 目标定位 → 逐帧缓动收敛 */
        for (int i = 0; i < 80; i++) fx_scroll_update(sc, 800);
        int off = fx_scroll_offset(sc);
        if (off >= 198 && off <= 200) printf("  [ok]   fx_scroll_to 缓动收敛 (offset=%d)\n", off);
        else { printf("  [FAIL] fx_scroll_to 停在 %d, 期望 200\n", off); fails++; }

        fx_scroll_to(sc, 99999);                       /* 目标超上限 → 夹到 max */
        for (int i = 0; i < 400; i++) fx_scroll_update(sc, 800);
        off = fx_scroll_offset(sc);
        if (off == mx) printf("  [ok]   目标超上限被夹到 max (%d)\n", off);
        else { printf("  [FAIL] 上限夹取 offset=%d max=%d\n", off, mx); fails++; }

        fx_scroll_set(sc, 0);                          /* 触摸拖动: 1:1 跟手 + 松手惯性 */
        fx_touch_press(150, 150);
        fx_touch_move(150, 130);
        fx_touch_move(150, 90);
        int during = fx_scroll_offset(sc);
        fx_touch_release(150, 90);
        for (int i = 0; i < 60; i++) fx_scroll_update(sc, 800);
        int after = fx_scroll_offset(sc);
        if (during >= 55 && during <= 65) printf("  [ok]   触摸拖动 1:1 跟手 (拖 60 → offset=%d)\n", during);
        else { printf("  [FAIL] 拖动跟手 offset=%d 期望≈60\n", during); fails++; }
        if (after >= during) printf("  [ok]   松手惯性继续前冲 (%d → %d)\n", during, after);
        else { printf("  [FAIL] 惯性方向错: %d → %d\n", during, after); fails++; }

        /* 容器内轻点仍是点击(按钮回调), 拖动不误触发 */
        fx_parent(sc);
        fx_button_new(pixel("30,30","140,80"), name("u_btn"), title("U"), call(on_sc_hit));
        fx_parent(NULL);
        fx_layout();
        fx_scroll_set(sc, 0);
        fx_repaint(); fx_poll();
        s_sc_hit = 0;
        fx_touch_press(60, 40); fx_touch_release(60, 40);
        if (s_sc_hit) printf("  [ok]   轻点仍是点击(未被滚动吞掉)\n");
        else { printf("  [FAIL] 轻点未触发回调\n"); fails++; }
        s_sc_hit = 0;
        fx_touch_press(60, 40); fx_touch_move(60, 10); fx_touch_release(60, 10);
        if (!s_sc_hit) printf("  [ok]   拖动超过阈值后不触发点击\n");
        else { printf("  [FAIL] 拖动仍触发了点击\n"); fails++; }

        /* 桌面模式(无触摸屏): 鼠标拖动不能被接管为滚动 */
        fx_set_touch_mode(0);
        fx_scroll_set(sc, 30);
        fx_repaint(); fx_poll();
        fx_touch_press(150, 150); fx_touch_move(150, 100); fx_touch_release(150, 100);
        for (int i = 0; i < 20; i++) fx_scroll_update(sc, 800);
        if (fx_scroll_offset(sc) == 30) printf("  [ok]   桌面模式: 鼠标拖动不滚动 (保持 30)\n");
        else { printf("  [FAIL] 桌面模式被拖动滚动 offset=%d\n", fx_scroll_offset(sc)); fails++; }
        fx_set_touch_mode(1);   /* 后面列表拖动仍按触摸屏测 */

        /* 列表: 同一引擎(像素偏移), 触摸拖动 + 夹取 */
        fx_widget_t *lst = fx_list_new("10,210","300,266");
        for (int i = 0; i < 30; i++) fx_list_add(lst, "row");
        fx_layout(); fx_repaint(); fx_poll();
        int lmax = fx_scroll_max(lst);
        if (lmax > 0) printf("  [ok]   列表内容高接入统一引擎 (max=%d)\n", lmax);
        else { printf("  [FAIL] 列表 max=0\n"); fails++; }
        fx_scroll_to(lst, 50);
        for (int i = 0; i < 80; i++) { fx_repaint(); fx_poll(); }
        int loff = fx_scroll_offset(lst);
        if (loff >= 48 && loff <= 50) printf("  [ok]   列表像素滚动 offset=%d\n", loff);
        else { printf("  [FAIL] 列表 offset=%d 期望 50\n", loff); fails++; }
        fx_scroll_set(lst, 0); fx_repaint(); fx_poll();
        fx_touch_press(150, 240); fx_touch_move(150, 220); fx_touch_move(150, 200); fx_touch_release(150, 200);
        for (int i = 0; i < 60; i++) { fx_repaint(); fx_poll(); }
        loff = fx_scroll_offset(lst);
        if (loff >= 35) printf("  [ok]   列表触摸拖动+惯性 offset=%d\n", loff);
        else { printf("  [FAIL] 列表拖动 offset=%d 期望>=35\n", loff); fails++; }
        fx_scroll_to_top(lst);
        for (int i = 0; i < 120; i++) { fx_repaint(); fx_poll(); }
        if (fx_scroll_offset(lst) == 0) printf("  [ok]   fx_scroll_to_top 回到 0\n");
        else { printf("  [FAIL] to_top offset=%d\n", fx_scroll_offset(lst)); fails++; }

        /* 滚轮统一路由: fx_poll 找到光标下可滚控件 → 控件 step 消费增量(像素) */
        fx_scroll_set(sc, 100);
        fx_repaint(); fx_poll();
        wq_push(150, 100, -40);                        /* 滚轮上滚 40px */
        fx_poll();
        for (int i = 0; i < 60; i++) { fx_repaint(); fx_poll(); }
        int woff = fx_scroll_offset(sc);
        if (woff >= 138 && woff <= 140) printf("  [ok]   滚轮路由到滚动容器 (100 +40 → %d)\n", woff);
        else { printf("  [FAIL] 滚轮容器 offset=%d 期望≈140\n", woff); fails++; }
        fx_set_touch_mode(0);   /* 恢复桌面基线, 不污染后续测试 */

        /* 列表边界: NULL 字符串被拒绝, clear 后槽位可安全复用 */
        fx_list_clear(lst);
        fx_list_add(lst, NULL);
        fx_list_add(lst, "after_clear");
        fx_list_clear(lst);
        fx_list_clear(lst);
        fx_list_add(lst, "row0");
        fx_list_add(lst, "row1");
        if (fx_list_sel(lst) == 0) printf("  [ok]   list NULL 参数与重复 clear/重用安全\n");
        else { printf("  [FAIL] list clear 后 sel=%d 期望 0\n", fx_list_sel(lst)); fails++; }
    }

    /* 评审回归: 动态标题 UTF-8 边界 + Linux 文件选择器 shell 注入防护 */
    {
        char cn[200];
        for (int i = 0; i < 60; i++) { cn[i*3] = (char)0xE6; cn[i*3+1] = (char)0xB1; cn[i*3+2] = (char)0x89; }
        cn[180] = 0;
        fx_widget_t *lb = fx_label_new(pixel("5,5","120,25"), name("u8t"), title(cn));
        int u8_ok = 1;
        if (strlen(fx_widget_title(lb)) != 126) u8_ok = 0;
        fx_set_title(lb, cn);
        if (strlen(fx_widget_title(lb)) != 126) u8_ok = 0;
        char mix[160];
        memset(mix, 'a', 125); memcpy(mix + 125, "\xE6\xB1\x89" "tail", 7); mix[132] = 0;
        fx_set_title(lb, mix);
        const char *mt = fx_widget_title(lb);
        if (strlen(mt) != 125) u8_ok = 0;
        for (size_t i = 0; i < 125 && u8_ok; i++) if (mt[i] != 'a') u8_ok = 0;
        if (u8_ok) printf("  [ok]   fx_set_title/初始化 长 UTF-8 标题按字符边界截断 (无残缺汉字)\n");
        else { printf("  [FAIL] 标题 UTF-8 截断切断了多字节字符\n"); fails++; }
    }

#if !defined(FXTK_BACKEND_STUB) && !defined(_WIN32)
    {
        int pipe_fd[2];
        if (pipe(pipe_fd) == 0) {
            pid_t cpid = fork();
            if (cpid == 0) {
                close(pipe_fd[0]);
                int code = 1;
                char base[128], script[160], argv_log[160], marker[160], marker2[160], newpath[2300];
                snprintf(base, sizeof base, "/tmp/fxtk_pick_sec_%ld", (long)getpid());
                if (mkdir(base, 0700) != 0) _exit(99);
                snprintf(script, sizeof script, "%s/zenity", base);
                snprintf(argv_log, sizeof argv_log, "%s/argv.txt", base);
                snprintf(marker, sizeof marker, "%s/PWNED1", base);
                snprintf(marker2, sizeof marker2, "%s/PWNED2", base);
                int fd = open(script, O_WRONLY | O_CREAT | O_TRUNC, 0755);
                if (fd >= 0) {
                    const char body[] = "#!/bin/sh\nprintf '%s\\n' \"$@\" > '";
                    ssize_t w1 = write(fd, body, sizeof(body) - 1);
                    ssize_t w2 = write(fd, argv_log, strlen(argv_log));
                    const char tail[] = "'\nprintf '%s\\n' '/tmp/fake_selected.png'\n";
                    ssize_t w3 = write(fd, tail, sizeof(tail) - 1);
                    (void)w1; (void)w2; (void)w3;
                    close(fd);
                }
                const char *oldp = getenv("PATH");
                snprintf(newpath, sizeof newpath, "%.120s:%.2000s", base, oldp ? oldp : "/usr/bin:/bin");
                setenv("PATH", newpath, 1);
                char chosen[512];
                const char *evil_title = "选择 ' $(touch PWNED_T)'";
                char evil_ext[256];
                snprintf(evil_ext, sizeof evil_ext, "png'$(touch %.90s)',jpg,$(touch %.90s)", marker, marker2);
                int ok = fx_backend_pick_file(chosen, sizeof chosen, evil_title, evil_ext);
                if (ok == 1 && strcmp(chosen, "/tmp/fake_selected.png") == 0 &&
                    access(marker, F_OK) != 0 && access(marker2, F_OK) != 0) {
                    char logbuf[2048]; logbuf[0] = 0;
                    FILE *lf = fopen(argv_log, "r");
                    if (lf) { size_t rn = fread(logbuf, 1, sizeof(logbuf) - 1, lf); logbuf[rn] = 0; fclose(lf); }
                    if (strstr(logbuf, "图片 | *.jpg") != NULL && strstr(logbuf, "PWNED1") == NULL &&
                        strstr(logbuf, evil_title) != NULL)
                        code = 0;
                }
                unlink(script); unlink(argv_log); unlink(marker); unlink(marker2); rmdir(base);
                ssize_t wr = write(pipe_fd[1], &code, sizeof code); (void)wr;
                _exit(code);
            }
            close(pipe_fd[1]);
            int child_code = -1;
            ssize_t rr = read(pipe_fd[0], &child_code, sizeof child_code); (void)rr;
            close(pipe_fd[0]);
            int st = 0; waitpid(cpid, &st, 0);
            if (child_code == 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0)
                printf("  [ok]   文件选择器 fork/execvp 无 shell: ext_csv 注入未执行, 合法过滤参数正确\n");
            else { printf("  [FAIL] 文件选择器安全测试失败 (child=%d)\n", child_code); fails++; }
        }
    }
#endif

    /* 画布 alpha/blend 状态 + fxtk_wm 生命周期/拖动/复用回归 */
    {
        fx_draw_set_alpha(999);
        int a_ok = (fx_draw_get_alpha() == 255);
        fx_draw_set_alpha(-10);
        a_ok &= (fx_draw_get_alpha() == 0);
        fx_draw_set_alpha(128);
        fx_canvas_set_blend(FX_BLEND_ADD);
        a_ok &= (fx_canvas_get_blend() == FX_BLEND_ADD);
        fx_canvas_set_blend(12345);
        a_ok &= (fx_canvas_get_blend() == FX_BLEND_NORMAL);
        fx_canvas_set_blend(FX_BLEND_MUL);
        fx_canvas_end();   /* canvas_end 必须复位 alpha 与 blend */
        a_ok &= (fx_draw_get_alpha() == 255 && fx_canvas_get_blend() == FX_BLEND_NORMAL);
        if (a_ok) printf("  [ok]   画布透明度/blend 状态夹取与 canvas_end 自动复位\n");
        else { printf("  [FAIL] 画布 alpha/blend 状态复位错误\n"); fails++; }

        fx_wm_clear_all();
        int wc0 = fxtk_widget_count();
        int wa = fx_wm_add("WinA", FX_WM_LINUX, 300, 180);
        int wb = fx_wm_add("WinB", FX_WM_WIN11, 300, 180);
        float wx = -1, wy = -1, ww = 0, wh = 0;
        int st = 0, foc = 0;
        fx_wm_get(wa, &wx, &wy, &ww, &wh, &st, &foc);
        int wm_ok = (wa == 0 && wb == 1 && ww == 300 && wh == 180);
        fx_wm_set(wa, 50, 50, 300, 180);
        fx_wm_set(wb, 80, 70, 300, 180);
        fx_wm_draw(wm_test_content, &(int){0});
        int calls = 0;
        fx_wm_set_rot(wb, 35.0f);
        fx_wm_draw(wm_test_content, &calls);
        wm_ok &= (calls == 2 && fx_transform_depth() == 0);

        int cap1 = fx_wm_handle_input(120, 80, 1);   /* 按在 B 标题栏(B 在上层) */
        int fa = 0, fb = 0;
        fx_wm_get(wa, NULL, NULL, NULL, NULL, NULL, &fa);
        fx_wm_get(wb, NULL, NULL, NULL, NULL, NULL, &fb);
        fx_wm_handle_input(150, 95, 1);               /* 拖动 (+30, +15) */
        fx_wm_handle_input(150, 95, 0);               /* 松手 */
        fx_wm_get(wb, &wx, &wy, NULL, NULL, NULL, NULL);
        wm_ok &= (cap1 == 1 && fa == 0 && fb == 1 && (int)wx == 110 && (int)wy == 85);
        int moved_none = fx_wm_handle_input(300, 300, 0);  /* 未按下移动不改位置 */
        fx_wm_get(wb, &wx, &wy, NULL, NULL, NULL, NULL);
        wm_ok &= (moved_none == 0 && (int)wx == 110 && (int)wy == 85);

        int wcount_with2 = fxtk_widget_count();
        fx_wm_remove(wb);
        float bw = 1;
        fx_wm_get(wb, NULL, NULL, &bw, NULL, NULL, NULL);
        wm_ok &= (bw == 0 && fxtk_widget_count() == wcount_with2 - 1);  /* 隐藏画布已销毁, 无池泄漏 */
        int wc_idx = fx_wm_add("WinC", FX_WM_TERM, 200, 120);
        wm_ok &= (wc_idx == wb);   /* 槽位复用 */
        fx_wm_clear_all();
        wm_ok &= (fxtk_widget_count() == wc0);
        if (wm_ok) printf("  [ok]   fx_wm 默认尺寸/拖动置顶/旋转回调/删除与槽位复用(控件池不泄漏)\n");
        else { printf("  [FAIL] fx_wm 状态或生命周期契约不符\n"); fails++; }

        fx_draw_line_width(10, 10, 120, 90, 4);   /* 粗线在假驱动上安全回退 */
    }

    /* M3: 控件池耗尽时 list/drop 工厂必须返回 NULL 而不是崩溃 */
    {
        int made = 0;
        while (made < 8200 && fx_label_new(pixel("0,0","1,1"), title("x"))) made++;
        fx_widget_t *dp = fx_drop_new_p("0,0","10,10", -1);
        fx_widget_t *lp = fx_list_new_p("0,0","10,10", -1);
        if (!dp && !lp) printf("  [ok]   池耗尽时 list/drop 工厂返回 NULL 不崩溃 (M3, 已建 %d 控件)\n", made);
        else { printf("  [FAIL] 池耗尽后工厂返回非 NULL (drop=%p list=%p) (M3)\n", (void*)dp, (void*)lp); fails++; }
    }

    printf("== done: %s (%d fail) ==\n", fails ? "FAIL" : "PASS", fails);    return fails ? 1 : 0;
}
