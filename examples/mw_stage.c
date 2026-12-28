/* examples/mw_stage.c — 多真实窗口画布演出舞台 (默认开 12 扇原生窗口, 每窗独立画布并行渲染)
 *
 * 展示 v2.5.8 的 MW 强化点:
 *   - 默认 FXTK_MW_MAX=16 (可用 -DFXTK_MW_MAX=N 覆盖), 12 扇窗口同时存在 (>旧上限 8);
 *   - 持久画布与像素缓冲按窗口 id 隔离: 12 扇窗口同为一种尺寸也不会共用/互清画布;
 *   - 每扇窗独立加法发光粒子轨道 + SDF 圆环 + 旋转四边形; 窗口空闲时跳过 SwapBuffers;
 *   - 每帧重排/拖动不会丢内容; 关闭单个窗口只关该窗, 关闭所有窗口退出。
 *
 * 构建/运行:
 *   make -C demo-main mw-stage && ./demo-main/mw_stage
 * 可选环境变量: MW_STAGE_WINS=12 MW_STAGE_QUIT_AFTER=120 (跑 N 帧自动退出, 便于测试)
 *              MW_STAGE_SHOT=/path.png (第 45 帧抓取 0 号窗口内部帧缓冲 PNG)
 */
#include "fxtk.h"
#include "fxtk_win.h"
#include "fxtk_mw.h"
#include "fxtk_backends.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

extern void fxtk_sokol_request_shot(void);

static void draw_win_scene(int id, int k, int frame)
{
    int w = fxtk_win_width(id), h = fxtk_win_height(id);
    if (w < 32 || h < 32) return;
    fxtk_win_begin(id);
    fx_fill_rect_gradient(0, 0, w - 1, h - 1, FX_RGB(10, 12, 24), FX_RGB(18, 26, 48), 1);

    float cx = w * 0.5f, cy = h * 0.5f;
    float t = frame * 0.03f + k * 0.6f;
    fx_canvas_set_blend(FX_BLEND_ADD);
    for (int p = 0; p < 420; p++) {
        float a = t * (0.5f + (p % 7) * 0.08f) + p * 0.17f;
        float r = (float)((p * 13) % (w / 2 - 20)) * 0.85f;
        int x = (int)(cx + cosf(a) * r), y = (int)(cy + sinf(a) * r);
        fx_draw_set_alpha(40 + (p % 60));
        int hue = (k * 53 + p % 40) % 200;
        fx_set_color(FX_RGB(80 + hue / 3, 90 + (hue % 120), 240 - hue / 2));
        fx_fill_circle(x, y, 3 + (p % 5));
    }
    fx_draw_set_alpha(255);
    fx_canvas_set_blend(FX_BLEND_NORMAL);

    for (int r = 1; r <= 3; r++) {
        fx_set_color(FX_RGB(70 + k * 12, 140, 220));
        fx_draw_circle((int)cx, (int)cy, r * (int)(h * 0.11f));
    }
    float ang = t * 0.8f, ca = cosf(ang), sa = sinf(ang);
    fx_canvas_push_affine(ca, sa, -sa, ca, cx, cy);
    fx_set_color(FX_RGB(255, 120 + (k % 5) * 20, 60));
    fx_fill_rect(-24, -12, 24, 12);
    fx_canvas_pop_affine();

    char title[64];
    snprintf(title, sizeof title, "MW Stage #%d  f=%d  %dx%d", k + 1, frame, w, h);
    fx_draw_text_c(12, 8, title, FX_RGB(225, 238, 255), FX_TEXT_NOBG);

    const char *shot = getenv("MW_STAGE_SHOT");
    int shot_now = (k == 0 && shot && frame == 45);
    if (shot_now) fxtk_sokol_request_shot();
    fxtk_win_end(id);
    if (shot_now) fx_screenshot(shot);
}

int main(void)
{
    fxtk_mw_register();
    if (fxtk_win_init() != 0) { fprintf(stderr, "mw_stage: init failed\n"); return 1; }
    int nwin = 12;
    const char *ne = getenv("MW_STAGE_WINS");
    if (ne && atoi(ne) > 0 && atoi(ne) <= FXTK_MW_MAX) nwin = atoi(ne);
    int quit_after = 0;
    const char *qa = getenv("MW_STAGE_QUIT_AFTER");
    if (qa) quit_after = atoi(qa);

    int sw = 1280, sh = 720;
    fxtk_win_screen(&sw, &sh);
    int cols = 4, rows = (nwin + cols - 1) / cols;
    if (nwin > 8) cols = 4;
    int ww = (sw - 120) / cols - 18, hh = (sh - 120) / rows - 22;
    if (ww < 200) ww = 240;
    if (hh < 150) hh = 180;

    int ids[FXTK_MW_MAX];
    for (int k = 0; k < nwin; k++) {
        int cx = (k % cols) * (ww + 22) + 30, cy = (k / cols) * (hh + 26) + 30;
        char t[40];
        snprintf(t, sizeof t, "fxtk MW Stage %d", k + 1);
        ids[k] = fxtk_win_create(ww, hh, cx, cy, t);
    }

    int frame = 0;
    while (!fxtk_win_quit()) {
        fxtk_win_poll();
        for (int k = 0; k < nwin; k++) {
            if (ids[k] >= 0 && fxtk_win_alive(ids[k])) draw_win_scene(ids[k], k, frame);
        }
        frame++;
        if (quit_after > 0 && frame >= quit_after) break;
        fx_sleep_ms(6);
    }
    return 0;
}
