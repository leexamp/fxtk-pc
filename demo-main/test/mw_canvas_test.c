/* test/mw_canvas_test.c — 多真实窗口画布隔离 / 持久画布 LOAD / 空闲跳过 present / 容量与槽位复用 像素回归
 * 需要 X11/GL 环境 (本地用 xvfb-run 运行 make mw-canvas-test, 不进无头 make test)。
 * 像素取自驱动 swapchain pass 内回读(交换前), 不依赖未映射窗口的前缓冲保留策略。
 */
#include "fxtk_win.h"
#include "fxtk_mw.h"
#include "fxtk_sokol.h"
#include "fxtk_backends.h"
#include <stdio.h>
#include <stdlib.h>

extern void fxtk_mw_register(void);
extern void fxtk_sokol_request_shot(void);
extern int  fxtk_sokol_frame_presented(void);

static uint32_t s_snap[4][400 * 300];

static int near8(int a, int b) { int d = a - b; return d < 0 ? -d : d; }

static void snap_at(int slot, int id, int x, int y, int *r, int *g, int *b)
{
    int w = fxtk_win_width(id), h = fxtk_win_height(id);
    uint32_t *dst = s_snap[slot];
    if (!fx_sokol_driver.read_pixels(dst, w, h)) { *r = *g = *b = -1; return; }
    uint32_t c = dst[y * w + x];   /* 0xAARRGGBB */
    *r = (int)((c >> 16) & 0xFFu); *g = (int)((c >> 8) & 0xFFu); *b = (int)(c & 0xFFu);
}

static int color_eq(int r, int g, int b, int er, int eg, int eb, const char *what)
{
    if (r < 0 || near8(r, er) > 15 || near8(g, eg) > 15 || near8(b, eb) > 15) {
        printf("  [FAIL] %s: 读到 (%d,%d,%d), 期望 (%d,%d,%d)\n", what, r, g, b, er, eg, eb);
        return 0;
    }
    return 1;
}

static void fill_win(int id, fx_color_t col, int want_snap_slot, int snap_xy[2], int rgb[3])
{
    fxtk_win_begin(id);
    int w = fxtk_win_width(id), h = fxtk_win_height(id);
    fx_set_color(col);
    fx_fill_rect(0, 0, w - 1, h - 1);
    if (want_snap_slot >= 0) fxtk_sokol_request_shot();
    fxtk_win_end(id);
    if (want_snap_slot >= 0 && rgb) snap_at(want_snap_slot, id, snap_xy[0], snap_xy[1], &rgb[0], &rgb[1], &rgb[2]);
}

int main(void)
{
    int ok = 1;
    fxtk_mw_register();
    if (fxtk_win_init() != 0) { printf("MW canvas: init failed\n"); return 1; }

    int wa = fxtk_win_create(320, 240, 30, 30, "MW_A_Red");
    int wb = fxtk_win_create(320, 240, 380, 30, "MW_B_Blue");   /* 与 A 完全同尺寸: 旧版会共用持久画布 */
    int wc = fxtk_win_create(400, 260, 730, 30, "MW_C_Green");
    int ex[7];
    for (int k = 0; k < 7; k++) ex[k] = fxtk_win_create(120, 80, 30 + k * 135, 420, "MW_Extra");
    if (wa < 0 || wb < 0 || wc < 0) { printf("MW canvas: create failed\n"); return 1; }
    int all_alive = 1;
    for (int k = 0; k < 7; k++) if (ex[k] < 0 || !fxtk_win_alive(ex[k])) all_alive = 0;
    if (all_alive) printf("  [ok]   同时存活 10 扇真实窗口 (>旧上限 8, 默认 FXTK_MW_MAX=%d)\n", FXTK_MW_MAX);
    else { printf("  [FAIL] 第 9/10 扇窗口创建失败 (上限仍卡在 8?)\n"); ok = 0; }

    fxtk_win_show(wa, 1); fxtk_win_show(wb, 1); fxtk_win_show(wc, 1);

    const fx_color_t RED = FX_RGB(210, 40, 40), BLUE = FX_RGB(40, 70, 220), GRN = FX_RGB(40, 180, 90);
    const fx_color_t YEL = FX_RGB(240, 210, 30), CYAN = FX_RGB(30, 200, 210);
    int xy_a[2] = {160, 120}, xy_c[2] = {200, 130};
    int r[3] = {0}, g[3] = {0}, b[3] = {0};

    for (int f = 0; f < 12; f++) {
        fxtk_win_poll();
        fill_win(wa, RED, f == 11 ? 0 : -1, xy_a, r);
        fill_win(wb, BLUE, f == 11 ? 1 : -1, xy_a, g);
        fill_win(wc, GRN, f == 11 ? 2 : -1, xy_c, b);
        for (int k = 0; k < 7; k++) fill_win(ex[k], FX_RGB(180, 180, 60), -1, xy_a, NULL);
        fx_sleep_ms(8);
    }
    int c1 = color_eq(r[0], r[1], r[2], 210, 40, 40, "同尺寸窗口 A 显示自身红色");
    int c2 = color_eq(g[0], g[1], g[2], 40, 70, 220, "同尺寸窗口 B 显示自身蓝色(未与 A 共用画布)");
    int c3 = color_eq(b[0], b[1], b[2], 40, 180, 90, "窗口 C 显示自身绿色");
    if (c1 && c2 && c3) printf("  [ok]   同尺寸/不同尺寸窗口像素互不串扰\n");
    ok &= c1 && c2 && c3;

    /* 先画一次黄带, 随后每帧只在 A 画一个小红点(局部更新), 同时画 B 的整屏蓝色:
     * 跨窗切换不得清掉 A 持久画布里的黄带。 */
    for (int f = 0; f < 4; f++) {
        fxtk_win_poll();
        fxtk_win_begin(wa);
        fx_set_color(RED); fx_fill_rect(0, 0, 319, 239);
        fx_set_color(YEL); fx_fill_rect(20, 100, 290, 150);
        fxtk_win_end(wa);
        fill_win(wb, BLUE, -1, xy_a, NULL);
    }
    int wa_pix[2][3] = {{0}};
    for (int f = 0; f < 12; f++) {
        fxtk_win_poll();
        fxtk_win_begin(wa);
        fx_set_color(RED); fx_fill_rect(2, 2, 8, 8);
        if (f == 11) fxtk_sokol_request_shot();
        fxtk_win_end(wa);
        if (f == 11) {
            int w = fxtk_win_width(wa), h = fxtk_win_height(wa);
            fx_sokol_driver.read_pixels(s_snap[0], w, h);
            int coords[2][2] = {{100, 125}, {60, 60}};
            for (int k = 0; k < 2; k++) {
                uint32_t c = s_snap[0][coords[k][1] * w + coords[k][0]];
                wa_pix[k][0] = (int)((c >> 16) & 0xFFu); wa_pix[k][1] = (int)((c >> 8) & 0xFFu); wa_pix[k][2] = (int)(c & 0xFFu);
            }
        }
        fill_win(wb, BLUE, f == 11 ? 1 : -1, xy_a, g);
        fx_sleep_ms(4);
    }
    int yel_ok = color_eq(wa_pix[0][0], wa_pix[0][1], wa_pix[0][2], 240, 210, 30, "A 局部重绘 12 帧后黄带仍在");
    int red_ok = color_eq(wa_pix[1][0], wa_pix[1][1], wa_pix[1][2], 210, 40, 40, "A 非更新区背景保持红色");
    int b_ok = color_eq(g[0], g[1], g[2], 40, 70, 220, "B 仍保持蓝色");
    if (yel_ok && red_ok && b_ok) printf("  [ok]   跨窗切换后持久画布 LOAD 保留局部重绘内容 (无互相清屏)\n");
    ok &= yel_ok && red_ok && b_ok;

    /* A 空闲帧(什么都不画): 驱动应跳过 swapchain 提交与 SwapBuffers, 画面保持 */
    fxtk_win_poll();
    fxtk_win_begin(wa);
    fxtk_win_end(wa);
    int idle_presented = fxtk_sokol_frame_presented();
    fxtk_win_begin(wb);
    fx_set_color(BLUE); fx_fill_rect(0, 0, 10, 10);
    fxtk_win_end(wb);
    int active_presented = fxtk_sokol_frame_presented();
    /* 再画一帧 A 只带截图请求会触发命令? 截图请求本身无命令 → 用当前 read_pixels 需要 ready 帧,
     * 用一帧 A 局部重绘再检查黄带仍在即可。 */
    fxtk_win_begin(wa);
    fx_set_color(RED); fx_fill_rect(2, 2, 4, 4);
    fxtk_sokol_request_shot();
    fxtk_win_end(wa);
    int rr, gg, bb;
    snap_at(0, wa, 100, 125, &rr, &gg, &bb);
    int still_yel = color_eq(rr, gg, bb, 240, 210, 30, "空闲帧后 A 画面不变");
    if (idle_presented == 0 && active_presented == 1 && still_yel) {
        printf("  [ok]   空闲窗口跳过 present (idle=%d, 活跃窗=%d)\n", idle_presented, active_presented);
    } else {
        printf("  [FAIL] 空闲窗口 present 行为不符 (idle=%d, active=%d)\n", idle_presented, active_presented);
        ok = 0;
    }

    /* 销毁 B 并在同槽复用创建同尺寸青色窗口: 不得残留旧蓝色画布内容 */
    fxtk_win_destroy(wb);
    for (int i = 0; i < 6; i++) fxtk_win_poll();
    int wb2 = fxtk_win_create(320, 240, 380, 30, "MW_B2_Cyan");
    fxtk_win_show(wb2, 1);
    if (wb2 != wb) { printf("  [FAIL] 槽位未复用 wb=%d wb2=%d\n", wb, wb2); ok = 0; }
    for (int f = 0; f < 10; f++) {
        fxtk_win_poll();
        fill_win(wb2, CYAN, f == 9 ? 1 : -1, xy_a, g);
        fill_win(wa, RED, -1, xy_a, NULL);
        fx_sleep_ms(5);
    }
    int c_ok = color_eq(g[0], g[1], g[2], 30, 200, 210, "复用槽位的新窗口只显示青色");
    if (c_ok) printf("  [ok]   窗口销毁释放持久画布且槽位复用无旧窗残留\n"); else ok = 0;

    fxtk_win_destroy(wb2);
    fxtk_win_destroy(wc);
    for (int k = 0; k < 7; k++) if (ex[k] >= 0 && fxtk_win_alive(ex[k])) fxtk_win_destroy(ex[k]);
    fxtk_win_destroy(wa);
    for (int i = 0; i < 5; i++) fxtk_win_poll();

    printf("MW canvas isolation: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
