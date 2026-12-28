/* examples/stage_show.c — 单窗口画布演出舞台 (加法发光粒子 + SDF 圆环 + 旋转光束 + 实时 HUD 图集文字)
 *
 * 展示 v2.5.8 的 canvas 强化点:
 *   - FX_BLEND_ADD 加法混合 + fx_draw_set_alpha 粒子/光环发光叠加 (SDF 椭圆批合并);
 *   - fx_draw_line_width 不同宽度霓虹光束 (GPU 胶囊线批合并);
 *   - fx_canvas_push_affine 旋转矩形/多边形合批;
 *   - 上百条每帧变化的透明底文字经共享字形图集合并成极少 draw call (不占整串纹理缓存)。
 *
 * 构建/运行 (sokol GPU 后端):
 *   make -C demo-main stage-show && ./demo-main/stage_show
 * 支持环境变量: FXTK_WIN=1920x1080 FXTK_NOVSYNC=1 FXTK_SHOT=out.png FXTK_SHOT_AT=60
 */
#include "fxtk.h"
#include <math.h>
#include <stdio.h>

static int s_frame = 0;
#define STAGE_PARTICLES 2400

static float hash01(unsigned int s)
{
    s ^= s >> 16; s *= 0x7feb352du; s ^= s >> 15; s *= 0x846ca68bu; s ^= s >> 16;
    return (float)(s & 0xFFFFFFu) / 16777216.0f;
}

static void stage_canvas(fx_widget_t *w, void *ud)
{
    (void)ud;
    int cw = 0, ch = 0;
    fx_canvas_size(w, &cw, &ch);
    if (cw < 64 || ch < 64) return;
    float t = (float)s_frame * 0.016f;
    s_frame++;

    fx_fill_rect_gradient(0, 0, cw - 1, ch - 1, FX_RGB(8, 10, 26), FX_RGB(24, 8, 40), 1);

    /* 1) 中心光环轨道: 抗锯齿圆环与椭圆环 (同一 SDF 管线连续合并) */
    fx_canvas_set_blend(FX_BLEND_ADD);
    float cx = cw * 0.5f, cy = ch * 0.46f;
    for (int k = 0; k < 24; k++) {
        int rr = (int)(40 + k * (ch * 0.34f / 24.0f) + sinf(t * 1.4f + k * 0.5f) * 8.0f);
        fx_draw_set_alpha(40 + (k % 4) * 14);
        int hue = (k * 29 + s_frame / 4) % 180;
        fx_set_color(FX_RGB(60 + hue / 2, 110 + (hue % 100), 220 - hue / 3));
        if (k % 3 == 0) fx_draw_ellipse((int)cx, (int)cy, rr + 30, (int)(rr * 0.72f) + 16);
        else            fx_draw_circle((int)cx, (int)cy, rr);
    }

    /* 2) 轨道发光粒子群: 2400 个带透明度的圆点全部进同一 SDF 批次 */
    for (int i = 0; i < STAGE_PARTICLES; i++) {
        float seed = (float)i;
        float ang = t * (0.25f + hash01((unsigned int)i * 3u) * 0.9f) + hash01((unsigned int)i * 7u) * 6.2831f;
        float rad = (float)(hash01((unsigned int)i * 11u) * ch * 0.42f) * (0.85f + 0.15f * sinf(t * 0.9f + seed * 0.01f));
        int px = (int)(cx + cosf(ang) * rad * 1.45f);
        int py = (int)(cy + sinf(ang) * rad * 0.85f);
        fx_draw_set_alpha(35 + (i % 70));
        if (i % 3 == 0)      fx_set_color(FX_RGB(40, 160, 255));
        else if (i % 3 == 1) fx_set_color(FX_RGB(255, 70, 190));
        else                 fx_set_color(FX_RGB(90, 255, 190));
        fx_fill_circle(px, py, 2 + (i % 5));
    }

    /* 3) 正片叠底移动暗带 (轻量舞台光比) + 恢复普通混合画旋转光束与几何 */
    fx_draw_set_alpha(255);
    fx_canvas_set_blend(FX_BLEND_NORMAL);

    fx_canvas_set_blend(FX_BLEND_ADD);
    for (int b = 0; b < 28; b++) {
        float a = (float)b * (6.2831f / 28.0f) + t * 0.35f;
        fx_draw_set_alpha(48);
        fx_set_color(b % 2 ? FX_RGB(40, 110, 255) : FX_RGB(200, 50, 220));
        fx_draw_line_width((int)cx, (int)cy, (int)(cx + cosf(a) * cw), (int)(cy + sinf(a) * ch), 3 + (b % 4));
    }
    for (int i = 0; i < 36; i++) {
        float a = t * 0.6f + i * (6.2831f / 36.0f);
        float x = cx + cosf(a) * (ch * 0.3f), y = cy + sinf(a) * (ch * 0.24f);
        float ra = a * 2.0f + t;
        fx_draw_set_alpha(170);
        fx_canvas_push_affine(cosf(ra), sinf(ra), -sinf(ra), cosf(ra), x, y);
        fx_set_color(i % 2 ? FX_RGB(30, 220, 240) : FX_RGB(255, 110, 60));
        fx_fill_rect(-22, -8, 22, 8);
        fx_canvas_pop_affine();
    }
    fx_draw_set_alpha(255);
    fx_canvas_set_blend(FX_BLEND_NORMAL);

    /* 4) 实时 HUD 数字流: 200 个每帧变化的透明底标签 (走字形图集, 不占用整串纹理缓存) */
    char buf[64];
    fx_draw_text_c(18, 14, "fxtk STAGE  |  SDF glow + ADD blend + glyph-atlas HUD", FX_RGB(225, 240, 255), FX_TEXT_NOBG);
    snprintf(buf, sizeof buf, "FPS %d   particles %d   frame %d", fxtk_fps(), STAGE_PARTICLES, s_frame);
    fx_draw_text_c(18, 36, buf, FX_RGB(120, 235, 190), FX_TEXT_NOBG);
    for (int i = 0; i < 200; i++) {
        int x = 16 + (i % 20) * ((cw - 32) / 20), y = ch - 104 + (i / 20) * 11;
        snprintf(buf, sizeof buf, "%04d.%d", (i * 73 + s_frame * 7) % 10000, (s_frame + i) % 10);
        fxtk_draw_text_size(12, x, y, buf, FX_RGB(150, 205, 235), FX_TEXT_NOBG);
    }
}

void app_init(void)
{
    fx_set_bg(FX_RGB(8, 10, 26));
    fx_canvas_new(percent("0,0", "1,1"), name("stage"), anim(1), color(FX_RGB(8, 10, 26)), call(stage_canvas));
}
