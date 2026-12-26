/* dirty_test.c — 局部重绘 vs 整帧重绘逐像素一致性自检 (无头, 内存帧缓冲假驱动)
 *
 * 覆盖:
 *   1. 普通移动/改值/显隐触发的 fx_repaint_rect (包含短路 + 重叠合并路径);
 *   2. 单帧散布 >FX_DIRTY_MAX 个互不相交脏矩形触发的槽满合并路径;
 *   3. 面板使用与窗口不同的底色 (redraw_region 背景擦除正确性)。
 */
#include "fxtk.h"
#include "fxtk_desktop.h"
#include "fxtk_backends.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TW 320
#define TH 240
#define NFRAMES 120

static uint32_t s_fb[TW * TH];
static int s_gx0, s_gy0, s_gx1, s_gy1;
static int s_touch_p = 0, s_touch_x = 10, s_touch_y = 10;

static int drv_init(void) { return 0; }
static void drv_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{ s_gx0 = (int)x0; s_gy0 = (int)y0; s_gx1 = (int)x1; s_gy1 = (int)y1; }
static void drv_push_pixels(const uint32_t *px, uint32_t n)
{
    if (!px) return;
    int w = s_gx1 - s_gx0 + 1;
    if (w <= 0 || s_gx0 < 0 || s_gx0 >= TW) w = 1;
    for (uint32_t i = 0; i < n; i++) {
        int x = s_gx0 + (int)(i % (uint32_t)w);
        int y = s_gy0 + (int)(i / (uint32_t)w);
        if (x >= 0 && x < TW && y >= 0 && y < TH) s_fb[y * TW + x] = px[i];
    }
}
static void drv_fill_rect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint32_t c)
{
    int ax0 = (int)x0, ay0 = (int)y0, ax1 = (int)x1, ay1 = (int)y1;
    if (ax0 > ax1 || ay0 > ay1) return;
    if (ax0 < 0) ax0 = 0;
    if (ay0 < 0) ay0 = 0;
    if (ax1 >= TW) ax1 = TW - 1;
    if (ay1 >= TH) ay1 = TH - 1;
    for (int y = ay0; y <= ay1; y++) {
        uint32_t *row = &s_fb[y * TW + ax0];
        for (int x = ax0; x <= ax1; x++) row[x - ax0] = c;
    }
}
static int drv_touch_read(int *x, int *y, int *p) { *x = s_touch_x; *y = s_touch_y; *p = s_touch_p; return 1; }

static fx_driver_t s_drv = {
    .width = TW, .height = TH, .init = drv_init,
    .set_window = drv_set_window, .push_pixels = drv_push_pixels,
    .fill_rect = drv_fill_rect, .touch_read = drv_touch_read,
};

void fx_draw_text(int x, int y, const char *s) {(void)x;(void)y;(void)s;}
void fx_draw_text_c(int x, int y, const char *s, fx_color_t fg, fx_color_t bg) {(void)x;(void)y;(void)s;(void)fg;(void)bg;}
void fx_draw_text_c_n(int x, int y, const char *s, int n, fx_color_t fg, fx_color_t bg) {(void)x;(void)y;(void)s;(void)n;(void)fg;(void)bg;}
int  fx_text_width(const char *s) {(void)s; return 0;}
int  fx_text_width_n(const char *s, int n) {(void)s;(void)n; return 0;}
void fxtk_draw_text_size(int size, int x, int y, const char *t, fx_color_t fg, fx_color_t bg) {(void)size;(void)x;(void)y;(void)t;(void)fg;(void)bg;}
int  fxtk_text_width_size(int size, const char *t) {(void)size;(void)t; return 0;}
void *fxtk_font_size(int size) {(void)size; return NULL;}
int  fxtk_font_height(int size) {(void)size; return 0;}
void fxtk_font_set_size(int size) {(void)size;}
int  fxtk_fps(void) { return 60; }
int  fxtk_shift_down(void) { return 0; }
int  fxtk_right_click(int *x, int *y) {(void)x;(void)y; return 0;}
int  fxtk_ui_scale(void) { return 100; }

static fx_widget_t *s_b[24];
static fx_widget_t *s_panels[3];
static int s_nb = 0;

static void build_scene(void)
{
    fx_init(&s_drv);
    fx_set_bg(FX_RGB(30, 34, 44));
    fx_animation(0);
    fx_set_autorepaint(0);
    s_panels[0] = fx_panel_new(pixel("8,8","160,120"), color(FX_RGB(210, 190, 170)), border(1));
    s_panels[1] = fx_panel_new(pixel("170,40","310,200"), color(FX_RGB(150, 180, 210)), border(1));
    s_panels[2] = fx_panel_new(pixel("40,150","250,230"), color(FX_RGB(180, 210, 160)), border(1));
    (void)s_panels;
    s_nb = 0;
    for (int i = 0; i < 16; i++) {
        int x = 16 + (i % 4) * 70, y = 20 + (i / 4) * 48;
        fx_color_t c = (i % 3 == 0) ? FX_RGB(33,150,243) : ((i % 3 == 1) ? FX_RGB(76,175,80) : FX_RGB(240,100,60));
        s_b[s_nb] = fx_button_new(pixel("0,0","0,0"), title("B"), color(c), value(i * 6));
        fx_widget_set_rect(s_b[s_nb], x, y, x + 42, y + 22);
        s_nb++;
    }
}

static void step_scene(int f, int force_full)
{
    for (int i = 0; i < s_nb; i++) {
        int x = 12 + ((i * 53 + f * (i % 5 + 2)) % 255);
        int y = 12 + ((i * 37 + f * (i % 3 + 1)) % 205);
        fx_widget_set_rect(s_b[i], x, y, x + 42, y + 22);
        if (f % 4 == 0) fx_set_value(s_b[i], (f * 7 + i * 11) % 100);
    }
    if (f == 40) fx_set_visible(s_b[3], 0);
    if (f == 80) fx_set_visible(s_b[3], 1);
    if (f % 6 == 0) fx_set_color_w(s_panels[f % 3], FX_RGB(180 + (f % 40), 150, 160));
    /* 强制触发超过 8 个分散脏区的合并分支 */
    for (int k = 0; k < 12; k++) {
        int rx = ((k * 73 + f * 19) % (TW - 30)) & ~1;
        int ry = ((k * 41 + f * 13) % (TH - 24)) & ~1;
        fx_repaint_rect(rx, ry, rx + 9, ry + 7);
    }
    if (force_full) fx_repaint();
    fx_poll();
}

int main(void)
{
    static uint32_t ref[NFRAMES][TW * TH];
    static uint32_t got[NFRAMES][TW * TH];

    build_scene();
    memset(s_fb, 0xAA, sizeof(s_fb));
    for (int f = 0; f < NFRAMES; f++) {
        step_scene(f, 1);
        memcpy(ref[f], s_fb, sizeof(s_fb));
    }

    build_scene();
    memset(s_fb, 0x55, sizeof(s_fb));
    for (int f = 0; f < NFRAMES; f++) {
        step_scene(f, 0);
        memcpy(got[f], s_fb, sizeof(s_fb));
    }

    int bad_frames = 0, first_bad = -1;
    long total_diff_px = 0;
    for (int f = 0; f < NFRAMES; f++) {
        int diff = 0;
        for (int i = 0; i < TW * TH; i++) if (ref[f][i] != got[f][i]) diff++;
        if (diff) { bad_frames++; if (first_bad < 0) first_bad = f; total_diff_px += diff; }
    }
    if (!bad_frames) {
        printf("[PASS] 局部重绘(含移动/改色/显隐/脏区溢出合并) %d 帧与整帧重绘逐像素一致\n", NFRAMES);
        return 0;
    }
    printf("[FAIL] %d/%d 帧与整帧重绘不一致 (首帧 f=%d, 累计差异像素 %ld)\n",
           bad_frames, NFRAMES, first_bad, total_diff_px);
    return 1;
}
