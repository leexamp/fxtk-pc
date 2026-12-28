/* test/canvas_bench.c — GPU(sokol) 立即模式 canvas 压测场景
 * 配合 drivers/main_sokol.c 使用:
 *   CBENCH_SCENE=1 混合粒子(圆填充/圆描边/线/矩形)
 *   CBENCH_SCENE=2 多边形扇 + 仿射旋转矩形
 *   CBENCH_SCENE=3 扇形填充/圆弧描边(仪表群)
 *   CBENCH_SCENE=4 加法混合发光粒子 + 全局透明度(优化后场景; 旧版回退普通混合)
 *   CBENCH_SCENE=5 大量不同文本纹理(>256 不同字符串, 检验纹理槽覆盖 bug)
 */
#include "fxtk.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int s_scene = 1;
static int s_tick = 0;

static float rnd01(unsigned int s)
{
    unsigned int x = s * 1664525u + 1013904223u;
    return (float)((x >> 8) & 0xFFFFu) / 65536.0f;
}

static void draw_cb(fx_widget_t *w, void *ud)
{
    (void)ud;
    int cw = 0, ch = 0;
    fx_canvas_size(w, &cw, &ch);
    fx_canvas_clear(w, FX_RGB(14, 16, 22));
    s_tick++;
    unsigned int base = (unsigned int)s_tick * 977u;

    if (s_scene == 1) {
        for (int i = 0; i < 800; i++) {
            int x = (int)(rnd01((unsigned int)i * 3u + base % 64u) * (cw - 40)) + 20;
            int y = (int)(rnd01((unsigned int)i * 7u + 13u) * (ch - 40)) + 20;
            fx_set_color(FX_RGB(60 + (i * 37) % 180, 80 + (i * 53) % 160, 120));
            fx_fill_circle(x, y, 8 + (i % 10));
            if (i % 2 == 0) {
                fx_set_color(FX_RGB(240, 190, 70));
                fx_draw_circle(x + 5, y - 3, 6 + (i % 12));
            }
            if (i % 4 == 0) {
                fx_set_color(FX_RGB(90, 200, 230));
                fx_draw_line(x, y, x + 20 - (i % 40), y + 15);
            }
        }
    } else if (s_scene == 2) {
        for (int i = 0; i < 500; i++) {
            int cx = 30 + (i * 67) % (cw - 60), cy = 30 + (i * 131) % (ch - 60);
            float r = 10 + (i % 12);
            int16_t pts[12];
            for (int k = 0; k < 6; k++) {
                float a = (float)k * 1.0472f + s_tick * 0.01f;
                pts[k * 2] = (int16_t)(cx + (int)(r * cosf(a)));
                pts[k * 2 + 1] = (int16_t)(cy + (int)(r * sinf(a)));
            }
            fx_set_color(FX_RGB(80 + (i * 11) % 150, 100, 190));
            fx_fill_polygon(pts, 6);
        }
        for (int i = 0; i < 800; i++) {
            float cx = (float)(20 + (i * 53) % (cw - 40)), cy = (float)(20 + (i * 97) % (ch - 40));
            float ang = s_tick * 0.02f + i * 0.1f;
            float ca = cosf(ang), sa = sinf(ang);
            fx_canvas_push_affine(ca, sa, -sa, ca, cx, cy);
            fx_set_color(FX_RGB(200, 90 + (i % 100), 60));
            fx_fill_rect(-8, -6, 8, 6);
            fx_canvas_pop_affine();
        }
    } else if (s_scene == 3) {
        for (int i = 0; i < 250; i++) {
            int cx = 40 + (i * 97) % (cw - 80), cy = 40 + (i * 61) % (ch - 80);
            int a1 = (i * 37 + s_tick) % 360;
            fx_set_color(FX_RGB(40, 90, 140));
            fx_fill_arc(cx, cy, 22, a1, a1 + 90);
            fx_set_color(FX_RGB(120, 220, 180));
            fx_draw_arc(cx, cy, 24, a1, a1 + 240);
        }
    } else if (s_scene == 4) {
#ifdef FX_BLEND_ADD
        fx_canvas_set_blend(FX_BLEND_ADD);
        for (int i = 0; i < 2500; i++) {
            int x = (int)(rnd01((unsigned int)i * 17u + (unsigned int)s_tick) * (cw - 40)) + 20;
            int y = (int)(rnd01((unsigned int)i * 29u + 7u) * (ch - 40)) + 20;
            fx_draw_set_alpha(40 + (i % 60));
            fx_set_color(FX_RGB(30 + (i % 80), 120, 200));
            fx_fill_circle(x, y, 6 + (i % 14));
        }
        fx_draw_set_alpha(255);
        fx_canvas_set_blend(FX_BLEND_NORMAL);
#endif
    } else if (s_scene == 5) {
        char buf[64];
        for (int i = 0; i < 360; i++) {
            int x = 12 + (i % 18) * 70, y = 10 + (i / 18) * 32;
            snprintf(buf, sizeof buf, "T%03d:%02d", i, (s_tick + i) % 97);
            fxtk_draw_text_size(14, x, y, buf, FX_RGB(230, 230, 240), FX_RGB(20, 24, 32));
        }
    } else if (s_scene == 6) {
        char buf[64];
        for (int i = 0; i < 600; i++) {
            int x = 10 + (i % 24) * 50, y = 8 + (i / 24) * 28;
            snprintf(buf, sizeof buf, "%d:%02d", i % 99, (s_tick + i * 3) % 100);
            fx_draw_text_c(x, y, buf, FX_RGB(200 + (i % 50), 220, 255), FX_TEXT_NOBG);
        }
    }
}

void app_init(void)
{
    const char *sc = getenv("CBENCH_SCENE");
    if (sc) s_scene = atoi(sc);
    if (s_scene < 1 || s_scene > 6) s_scene = 1;
    fx_set_bg(FX_RGB(14, 16, 22));
    fx_canvas_new(percent("0,0", "1,1"), name("cv_bench"), anim(1), color(FX_RGB(14, 16, 22)), call(draw_cb));
}
