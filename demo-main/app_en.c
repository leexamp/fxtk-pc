/* v2.4.3: clock_gettime 属 POSIX —— 严格 C99 下必须显式声明特性宏, 否则是隐式声明(-Wall 会警告)。 */
#define _POSIX_C_SOURCE 199309L
#include <time.h>
#include <stdlib.h>
/**
 * app_en.c — English translation of the fxtk comprehensive demo
 * (5 pages: wave / graphics / controls / images / 3D ray marching)
 */
#include "fxtk.h"
#include "fxtk_backends.h"
#include <stdarg.h>
#include "fxtk_image.h"
#include "fxtk_desktop.h"
#include "fxtk_effects.h"
#include "raymarch.h"
#include "gpu_raymarch.h"
/* color picker (Controls page): two RGB groups - Background(btn bg) + Text(btn fg) */
static int s_cr=255,s_cg=90,s_cb=0, s_tr=40,s_tg=40,s_tb=40;
static void cp_apply(void){
    fx_widget_t*b=fx_find("cp_btn");
    if(b){ fx_set_color_w(b,FX_RGB(s_cr,s_cg,s_cb)); fx_set_fgcolor_w(b,FX_RGB(s_tr,s_tg,s_tb)); }
    fx_widget_t*sw=fx_find("cp_sw"); if(sw) fx_set_color_w(sw,FX_RGB(s_cr,s_cg,s_cb));
}
static int cp_num(const char*n){ if(!n||!n[0])return 0; int v=atoi(n); if(v<0)v=0; if(v>255)v=255; return v; }
static void cp_cb(fx_widget_t*w,void*ud){ (void)w;(void)ud;
    s_cr=cp_num(fx_textedit_text(fx_find("cp_br"))); s_cg=cp_num(fx_textedit_text(fx_find("cp_bg"))); s_cb=cp_num(fx_textedit_text(fx_find("cp_bb")));
    s_tr=cp_num(fx_textedit_text(fx_find("cp_tr"))); s_tg=cp_num(fx_textedit_text(fx_find("cp_tg"))); s_tb=cp_num(fx_textedit_text(fx_find("cp_tb")));
    cp_apply(); }
extern void build_desktop_pages(void);
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <time.h>

static int s_clicks[9] = { 0 };
static int s_phase = 0;
static int s_wave_on = 1;
static int s_speed = 30;
static int s_pic = 0;
static fx_image_t *s_pics[3];
/* v2.4 page3 quad-warp editor state */
static void img_info_set(const char *fmt, ...);
static float s_quad_n[8] = { 0.04f, 0.04f, 0.96f, 0.04f, 0.96f, 0.96f, 0.04f, 0.96f };
static float s_quad_scale = 1.0f;
static int   s_quad_drag = -1;
static int   s_quad_show = 1;
static fx_image_t *s_imported = NULL;
static int s_gfx_t = 0, s_spin = 30, s_gfx_mode = 0;
#define TRAIL_N 14
static int s_tx[TRAIL_N], s_ty[TRAIL_N], s_ti = 0;
/* 3D page state */
static fx_image_t *s_rt = NULL;
static int s_oc = 0;
static int s_gpu = 0;                 /* OC: native-resolution ray tracing */
static float s_rt_time = 0;
static int s_rspeed = 30, s_rqual = 50;
static int s_frames = 0;
static long s_fps_t0 = 0;
static const char *s_keys[9] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void on_key(fx_widget_t *w, void *ud) { (void)w;
    int id = (int)(intptr_t)ud;
    s_clicks[id]++;
    char buf[64];
    snprintf(buf, sizeof(buf), "Key %d · total %d presses", id + 1, s_clicks[id]);
    fx_set_title(fx_find("info"), buf);
}
static void on_speed(fx_widget_t *w, void *ud) { (void)ud;
    s_speed = fx_get_value(w);
    fx_set_value(fx_find("speed_bar"), s_speed);
}
static void on_wave(fx_widget_t *w, void *ud) { (void)ud; s_wave_on = fx_get_value(w) != 0; }
static void on_reset(fx_widget_t *w, void *ud) { (void)ud;
    (void)w;
    for (int i = 0; i < 9; i++) s_clicks[i] = 0;
    s_phase = 0;
    fx_set_title(fx_find("info"), "Reset · Try clicking the number keys");
}
static void img_info_set(const char *fmt, ...)
{
    char buf[160];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    fx_set_title(fx_find("img_info"), buf);
}

static void quad_corner_px(int cw, int ch, int i, float *ox, float *oy)
{
    *ox = (0.5f + (s_quad_n[i * 2] - 0.5f) * s_quad_scale) * (float)cw;
    *oy = (0.5f + (s_quad_n[i * 2 + 1] - 0.5f) * s_quad_scale) * (float)ch;
}

static void on_imgq(fx_widget_t *w, void *ud)
{
    (void)ud;
    int cw, ch; fx_canvas_size(w, &cw, &ch);
    fx_canvas_clear(w, FX_RGB(245, 245, 245));
    fx_image_t *img = s_imported ? s_imported : s_pics[s_pic];
    if (!img) return;
    int x1, y1, x2, y2; fx_widget_rect(w, &x1, &y1, &x2, &y2);
    int mx, my, mp; fx_touch_state(&mx, &my, &mp);
    int lx = mx - x1, ly = my - y1;
    if (mp && s_quad_drag < 0) {
        for (int i = 0; i < 4; i++) {
            float hx, hy; quad_corner_px(cw, ch, i, &hx, &hy);
            if (lx >= (int)hx - 10 && lx <= (int)hx + 10 && ly >= (int)hy - 10 && ly <= (int)hy + 10) { s_quad_drag = i; break; }
        }
    }
    if (!mp) s_quad_drag = -1;
    if (s_quad_drag >= 0) {
        float nx = (float)lx / (float)cw, ny = (float)ly / (float)ch;
        float sc = s_quad_scale > 0.01f ? s_quad_scale : 1.0f;
        s_quad_n[s_quad_drag * 2]     = 0.5f + (nx - 0.5f) / sc;
        s_quad_n[s_quad_drag * 2 + 1] = 0.5f + (ny - 0.5f) / sc;
    }
    float q[8];
    for (int i = 0; i < 4; i++) quad_corner_px(cw, ch, i, &q[i * 2], &q[i * 2 + 1]);
    fx_draw_image_quad(img, q);
    fx_draw_text_c(8, ch - 20, "Drag corners to warp", FX_RGB(90, 90, 90), FX_RGB(245, 245, 245));
    if (s_quad_show) {
        fx_set_color(FX_RGB(200, 60, 60));
        for (int i = 0; i < 4; i++) {
            int j = (i + 1) & 3;
            fx_draw_line((int)q[i*2], (int)q[i*2+1], (int)q[j*2], (int)q[j*2+1]);
        }
        for (int i = 0; i < 4; i++) {
            int hx = (int)q[i*2], hy = (int)q[i*2+1];
            int near_h = (abs(lx - hx) <= 14 && abs(ly - hy) <= 14);
            fx_set_color(s_quad_drag == i || near_h ? FX_RGB(255, 160, 0) : FX_RGB(255, 255, 255));
            fx_fill_rect(hx - 7, hy - 7, hx + 7, hy + 7);
            fx_set_color(FX_RGB(160, 40, 40));
            fx_draw_rect(hx - 8, hy - 8, hx + 8, hy + 8);
            fx_draw_rect(hx - 7, hy - 7, hx + 7, hy + 7);
        }
    }
}

static void on_img_load(fx_widget_t *w, void *ud)
{
    (void)w; (void)ud;
    char path[512];
    /* 无头/CI 与脚本化验证: FXTK_IMPORT=<路径> 直接导入, 不走系统对话框
     * (Linux 上对话框依赖 zenity/kdialog, 服务器与 CI 里通常没有)。 */
    const char *env_import = getenv("FXTK_IMPORT");
    if (env_import && env_import[0]) snprintf(path, sizeof(path), "%s", env_import);
    else if (!fx_backend_pick_file(path, (int)sizeof(path), "Select image", "png,jpg,jpeg,bmp,gif,tga")) {
        img_info_set("cancelled / dialog unavailable");
        return;
    }
    fx_image_t *img = fx_image_load(path);
    if (!img) { img_info_set("decode failed: %s", fx_path_basename(path)); return; }
    if (s_imported) fx_image_free(s_imported);
    s_imported = img;
    s_quad_scale = 1.0f;
    img_info_set("imported %s (%dx%d)", fx_path_basename(path), img->w, img->h);
}

static void on_img_reset(fx_widget_t *w, void *ud)
{
    (void)w; (void)ud;
    static const float def[8] = { 0.04f, 0.04f, 0.96f, 0.04f, 0.96f, 0.96f, 0.04f, 0.96f };
    memcpy(s_quad_n, def, sizeof(def));
    s_quad_scale = 1.0f;
    s_quad_show = 1;
    img_info_set("quad reset");
}

static void on_img(fx_widget_t *w, void *ud) {
    (void)w; (void)ud;
    s_pic = (s_pic + 1) % 3;
    if (s_imported) { fx_image_free(s_imported); s_imported = NULL; }
    static const float def[8] = { 0.04f, 0.04f, 0.96f, 0.04f, 0.96f, 0.96f, 0.04f, 0.96f };
    memcpy(s_quad_n, def, sizeof(def));
    img_info_set("built-in pattern %d / 3", s_pic + 1);
}
static void on_zoom(fx_widget_t *w, void *ud) {
    (void)ud;
    s_quad_scale = 0.4f + (float)fx_get_value(w) / 100.0f * 1.6f;
}
static void on_spin(fx_widget_t *w, void *ud) { (void)ud; s_spin = fx_get_value(w); }
static void on_mode(fx_widget_t *w, void *ud) { (void)ud;
    (void)w;
    s_gfx_mode = (s_gfx_mode + 1) % 3;
    const char *m[3] = { "Mode: All", "Mode: Texture", "Mode: Vector" };
    fx_set_title(fx_find("gfx_info"), m[s_gfx_mode]);
}

static void on_canvas(fx_widget_t *w, void *ud) {
    (void)ud;
    int x1, y1, x2, y2;
    fx_widget_rect(w, &x1, &y1, &x2, &y2);
    int cw = x2 - x1 + 1, ch = y2 - y1 + 1;
    fx_set_color(0x080808); fx_fill_rect(0, 0, cw - 1, ch - 1);
    fx_set_color(0x101410);
    for (int x = 0; x < cw; x += 16) fx_draw_vline(x, 0, ch - 1);
    for (int y = 0; y < ch; y += 16) fx_draw_hline(0, cw - 1, y);
    if (s_wave_on) {
        int amp = ch / 2 - 8, prev_y = ch / 2;
        static const float PI2_32 = 3.14159265f / 32.0f;
        fx_set_color(FX_YELLOW);
        for (int x = 0; x < cw; x++) {
            float t = (float)(x + s_phase) * PI2_32;
            int y = ch / 2 + (int)(amp * sinf(t) * 0.7f + amp * 0.3f * sinf(t / 3.0f));
            fx_draw_line(x > 0 ? x - 1 : 0, prev_y, x, y);   /* x=0 时别用 -1: 会越出画布左边界 1px */
            prev_y = y;
        }
        fx_set_color(FX_RED);
        fx_fill_circle(cw / 2, ch / 2 + (int)(amp * sinf((float)(cw / 2 + s_phase) * PI2_32) * 0.7f), 6);
    }
    s_phase += s_speed;
    s_phase %= 4096;
}

static void on_pt(fx_widget_t *w, void *ud);
static void on_pt_slider(fx_widget_t *w, void *ud);
/* Static hexagon vertices (unit R) table, avoids recomputing cosf/sinf each frame; R=40, y compressed 0.85 */
static const int16_t HEX_PTS[12] = {
     40,    0,   20,   29,  -20,   29,
    -40,    0,  -20,  -29,   20,  -29,
};
static void on_gfx(fx_widget_t *w, void *ud) { (void)ud;
    int x1, y1, x2, y2;
    fx_widget_rect(w, &x1, &y1, &x2, &y2);
    int cw = x2 - x1 + 1, ch = y2 - y1 + 1;
    float ks = cw / 440.0f;                 /* (new) graphics scale proportionally with the canvas */
    if (ks < 0.5f) ks = 0.5f;
    int ang = s_gfx_t % 360;
    fx_set_color(0x000083); fx_fill_rect(0, 0, cw - 1, ch - 1);
    if (s_gfx_mode != 2 && s_pics[0]) {
        fx_draw_image_rot(s_pics[0], cw / 4, ch / 2, ang, (int)(90 * ks));
        fx_draw_image_rot(s_pics[2], cw * 3 / 4, ch / 2, -ang, (int)(70 * ks));
    }
    if (s_gfx_mode != 1) {
        int16_t hex[12];
        for (int k = 0; k < 12; k++) hex[k] = (int16_t)(HEX_PTS[k] * ks);
        fx_set_color(FX_MAGENTA);
        fx_fill_polygon_rot(hex, 6, cw / 2, ch / 2, ang);
        int T = (int)(26 * ks);
        int16_t tri[6] = { 0, (int16_t)-T, (int16_t)(T * 0.85), (int16_t)(T / 2),
                           (int16_t)(-T * 0.85), (int16_t)(T / 2) };
        fx_set_color(FX_YELLOW);
        fx_fill_polygon_rot(tri, 3, cw / 2, ch / 2, -ang * 2);
        int bx = cw / 2 + (int)((cw / 2 - 50 * ks) * sinf(s_gfx_t * 0.021f));
        int by = ch / 2 + (int)((ch / 2 - 40 * ks) * cosf(s_gfx_t * 0.034f));
        fx_set_color(0x838183);
        for (int k = 0; k < TRAIL_N; k++) {
            int idx = (s_ti - 1 - k + TRAIL_N * 4) % TRAIL_N;
            int r = (int)((5 - k / 3) * ks);
            if (r > 0) fx_fill_circle(s_tx[idx], s_ty[idx], r);
        }
        s_tx[s_ti] = bx; s_ty[s_ti] = by;
        s_ti = (s_ti + 1) % TRAIL_N;
        fx_set_color(FX_WHITE); fx_draw_circle(bx, by, (int)(8 * ks));
        fx_set_color(FX_RED);   fx_fill_circle(bx, by, (int)(6 * ks));
    }
    fx_set_color(FX_CYAN);
    fx_fill_rect_round(cw - (int)(70 * ks), (int)(8 * ks), cw - (int)(10 * ks), (int)(44 * ks), (int)(8 * ks));
    fx_set_color(FX_WHITE);
    fx_draw_arc(cw - (int)(40 * ks), ch - (int)(40 * ks), (int)(24 * ks), 0, 270);
    s_gfx_t += 1 + s_spin / 10;
}

/* ---------- 3D page: ray marching ---------- */
static void on_rspeed(fx_widget_t *w, void *ud) { (void)ud; s_rspeed = fx_get_value(w); }
static void on_rqual(fx_widget_t *w, void *ud) { (void)ud; s_rqual = fx_get_value(w); }
static void on_oc(fx_widget_t *w, void *ud) { (void)ud;
    s_oc = !s_oc;
    fx_set_title(w, s_oc ? "OC: ON" : "OC: OFF");
}
static void on_gpu(fx_widget_t *w, void *ud) { (void)ud;
    s_gpu = !s_gpu;
    fx_set_title(w, s_gpu ? "GPU: ON" : "GPU: OFF");
}
static void on_3d(fx_widget_t *w, void *ud) {
    (void)ud;
    int x1, y1, x2, y2;
    fx_widget_rect(w, &x1, &y1, &x2, &y2);
    int cw = x2 - x1 + 1, ch = y2 - y1 + 1;
    int rw = s_oc ? cw : (cw > 640 ? 640 : cw);
    int rh = s_oc ? ch : (ch > 360 ? 360 : ch);
    if (rw < 16) rw = 16;
    if (rh < 16) rh = 16;
    if (!s_rt || s_rt->w != rw || s_rt->h != rh) {
        if (s_rt) fx_image_free(s_rt);
        s_rt = fx_image_create(rw, rh);
        if (!s_rt) return;
    }
    if (s_gpu && gpu_raymarch_ok()) {
        gpu_raymarch_render(s_rt->px, rw, rh, s_rt_time);
    } else {
        raymarch_render(s_rt->px, rw, rh, s_rt_time, 24 + s_rqual);
    }
    fx_set_color(FX_BLACK); fx_fill_rect(0, 0, cw - 1, ch - 1);
    fx_draw_image(s_rt, 0, 0, cw, ch);
    s_rt_time += 0.016f * (0.3f + s_rspeed * 0.06f);

    /* FPS stats (refresh every 500ms) */
    s_frames++;
    long now = now_ms();
    if (!s_fps_t0) s_fps_t0 = now;
    if (now - s_fps_t0 >= 500) {
        char buf[64];
        snprintf(buf, sizeof(buf), "FPS: %d (%dx%d) [%s]",
                 (int)(s_frames * 1000L / (now - s_fps_t0)), rw, rh,
                 (s_gpu && gpu_raymarch_ok()) ? gpu_raymarch_renderer() : "CPU");
        fx_set_title(fx_find("fps_lbl"), buf);
        s_frames = 0; s_fps_t0 = now;
    }
}

static fx_image_t *make_pic(int kind) {
    fx_image_t *im = fx_image_create(120, 90);
    if (!im) return NULL;
    for (int y = 0; y < 90; y++)
        for (int x = 0; x < 120; x++) {
            fx_color_t c;
            if (kind == 0)      c = FX_RGB(x * 255 / 119, y * 255 / 89, 140);
            else if (kind == 1) c = ((x / 10 + y / 10) & 1) ? FX_RGB(45, 45, 52) : FX_RGB(240, 240, 240);
            else { int dx = x - 60, dy = y - 45; c = (dx * dx + dy * dy < 900) ? FX_RGB(244, 67, 54) : FX_RGB(33, 150, 243); }
            fx_image_set_px(im, x, y, c);
        }
    return im;
}

static void build_ui(void) {
    fx_label_new(percent("0.02,0.01", "0.98,0.09"), title("fxtk Demo · Tabs"), fgcolor(FX_RGB(51, 51, 51)));
    fx_tab_new(pixel("10,26", "470,266"), title("Wave,Graphics,Controls,Images,3D,Input,Paint,KeyMouse,Stress,Scroll,Components,Particles"), name("tab"), color(FX_RGB(224, 224, 224)), sidebar(FX_TAB_LEFT));
    fx_parent(fx_find("tab"));

    fx_canvas_new(pixel("93,32", "438,188"), name("wave_cv"), page(0), anim(1), color(FX_RGB(30, 30, 30)), call(on_canvas));
    fx_label_new(pixel("93,194", "132,212"), page(0), title("Speed"), fgcolor(FX_RGB(51, 51, 51)));
    fx_slider_new(name("wv_s1"), pixel("135,194", "318,212"), name("speed"), page(0), value(s_speed), color(FX_RGB(76, 175, 80)), call(on_speed));
    fx_progress_new(name("wv_prog"), pixel("325,196", "438,210"), name("speed_bar"), page(0), value(s_speed));
    fx_checkbox_new(pixel("93,218", "206,240"), name("wv_chk"), title("Wave toggle"), name("wave"), page(0), value(1), fgcolor(FX_RGB(51, 51, 51)), call(on_wave));

    fx_canvas_new(pixel("93,32", "438,196"), name("gfx_cv"), page(1), anim(1), color(FX_RGB(30, 30, 30)), call(on_gfx));
    fx_parent(fx_find("gfx_cv"));   /* C2: canvas as container */
    fx_button_new(pixel("104,40", "159,64"), page(1), title("Inline"), color(FX_RGB(255,152,0)), call(on_mode));
    fx_parent(fx_find("tab"));      /* restore */
    fx_button_new(pixel("93,202", "174,236"), name("sh_btn"), page(1), title("Switch Mode"), color(FX_RGB(33, 150, 243)), call(on_mode));
    fx_slider_new(pixel("183,208", "325,222"), name("spin"), page(1), value(s_spin), color(FX_RGB(244, 67, 54)), call(on_spin));
    fx_label_new(pixel("332,204", "438,236"), name("gfx_info"), page(1), title("Mode: All"), fgcolor(FX_RGB(51, 51, 51)));

    fx_grid_map(pixel("93,54", "266,214"), line(3), row(3), name("keys"), page(2), dense());
    for (int i = 0; i < 9; i++) {
        fx_widget_t *b = fx_button_new(grid("keys", i / 3 + 1, i % 3 + 1, i / 3 + 1, i % 3 + 1),
                                       title(s_keys[i]), color(FX_RGB(33, 150, 243)), page(2));
        fx_set_cb(b, on_key, (void *)(intptr_t)i);
    }
    /* color picker (right): clean layout */
    fx_label_new(pixel("280,36","459,50"), page(2), title("Color picker"), fgcolor(FX_RGB(51,51,51)));
    fx_label_new(pixel("280,56","322,70"), page(2), title("Bg"), fgcolor(FX_RGB(120,120,120)));
    fx_textedit_new(pixel("280,72","340,90"), name("cp_br"), page(2), title("255"), call(cp_cb));
    fx_textedit_new(pixel("344,72","404,90"), name("cp_bg"), page(2), title("90"), call(cp_cb));
    fx_textedit_new(pixel("408,72","459,90"), name("cp_bb"), page(2), title("0"), call(cp_cb));
    fx_label_new(pixel("280,96","322,110"), page(2), title("Text"), fgcolor(FX_RGB(120,120,120)));
    fx_textedit_new(pixel("280,112","340,130"), name("cp_tr"), page(2), title("40"), call(cp_cb));
    fx_textedit_new(pixel("344,112","404,130"), name("cp_tg"), page(2), title("40"), call(cp_cb));
    fx_textedit_new(pixel("408,112","459,130"), name("cp_tb"), page(2), title("40"), call(cp_cb));
    fx_button_new(pixel("280,142","459,164"), page(2), title("Sample button"), name("cp_btn"), color(FX_RGB(255,90,0)), call(cp_cb));
    fx_label_new(pixel("280,172","459,192"), page(2), name("cp_sw"), title("Color"), fgcolor(FX_WHITE), color(FX_RGB(255,90,0)));
    fx_button_new(pixel("280,200","360,220"), page(2), title("Reset"), color(FX_RGB(244, 67, 54)), call(on_reset));
    fx_label_new(pixel("280,224","459,236"), page(2), name("info"), title("Click a number key"), fgcolor(FX_RGB(51, 51, 51)));
fx_label_new(pixel("318,152", "438,220"), name("info"), page(2), title("Click a number key"), fgcolor(FX_RGB(51, 51, 51)));

    /* page3 (v2.4): image + quad-warp editor */
    fx_canvas_new(pixel("93,32", "309,220"), name("imgq"), page(3), anim(1), color(FX_RGB(245, 245, 245)), call(on_imgq));
    fx_button_new(pixel("318,36", "438,58"), name("img_load"), page(3), title("Import image..."), color(FX_RGB(33, 150, 243)), call(on_img_load));
    fx_button_new(pixel("318,64", "374,86"), name("img_next"), page(3), title("Next"), call(on_img));
    fx_button_new(pixel("380,64", "438,86"), name("img_reset"), page(3), title("Reset"), color(FX_RGB(244, 67, 54)), call(on_img_reset));
    fx_label_new(pixel("318,40", "438,58"), page(3), title("Zoom (try dragging)"), fgcolor(FX_RGB(51, 51, 51)));
    fx_label_new(pixel("318,92", "438,110"), page(3), title("Zoom (about center)"), fgcolor(FX_RGB(51, 51, 51)));
    fx_slider_new(pixel("318,112", "438,132"), name("zoom"), page(3), value(30), color(FX_RGB(33, 150, 243)), call(on_zoom));
    fx_label_new(pixel("318,142", "438,238"), name("img_info"), page(3), title("Drag the 4 corners"), fgcolor(FX_RGB(51, 51, 51)));

    /* Page 5: 3D ray marching */
    fx_canvas_new(pixel("93,32", "438,196"), name("rt_cv"), page(4), anim(1), color(FX_BLACK), call(on_3d));
    fx_canvas_set_buf(fx_find("rt_cv"), 0);   /* 3D direct draw, no blank on zoom */
    fx_canvas_new(pixel("93,32", "438,196"), name("pt_cv"), page(11), anim(1), color(FX_BLACK), call(on_pt));
    fx_slider_new(pixel("93,204", "325,220"), page(11), call(on_pt_slider));
    fx_label_new(pixel("329,204", "438,220"), page(11), title("Drag to adjust particle count (×200)"), fgcolor(FX_RGB(51, 51, 51)));
    fx_button_new(pixel("93,202", "147,236"), page(4), title("OC: OFF"), color(FX_RGB(244, 67, 54)), call(on_oc));
    fx_button_new(pixel("153,202", "208,236"), page(4), title("GPU: OFF"), color(FX_RGB(76, 175, 80)), call(on_gpu));
    fx_slider_new(pixel("214,204", "285,218"), name("rspeed"), page(4), value(s_rspeed), color(FX_RGB(33, 150, 243)), call(on_rspeed));
    fx_slider_new(pixel("214,220", "285,234"), name("rqual"), page(4), value(s_rqual), color(FX_RGB(76, 175, 80)), call(on_rqual));
    fx_label_new(pixel("291,202", "438,236"), name("fps_lbl"), page(4), title("FPS: --"), fgcolor(FX_RGB(51, 51, 51)));

    build_desktop_pages();
    fx_parent(NULL);
}


/* Fixed-pixel region: workspace stretches, controls keep true pixels (applies at width >= 640) */
/* v1.0: fixed-pixel Chrome deferred to v1.1 (needs true-pixel anchors from the layout system), callback left empty */
static void on_fix(fx_widget_t *w, void *ud)
{
    (void)w; (void)ud;
}

/* ================= Page 11: particle performance (GPU tens of thousands of primitives) ================= */
#define PT_MAX 2000000
typedef struct { float x,y,vx,vy; uint8_t c; } pt_t;
static pt_t s_pt[PT_MAX];
static int s_pt_init = 0; static int s_pt_n = 6000;
static fx_image_t *s_ptimg=NULL; static int s_ptimg_w=0, s_ptimg_h=0;
static double s_pt_last = 0; static float s_pt_fps = 0;
static double pt_now(void){ struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec*1000.0+ts.tv_nsec/1e6; }
static void on_pt_slider(fx_widget_t *w, void *ud){ (void)ud; int v=fx_get_value(w); s_pt_n=v*20000; if(s_pt_n<100)s_pt_n=100; if(s_pt_n>PT_MAX)s_pt_n=PT_MAX; }
static void on_pt(fx_widget_t *w, void *ud){
    (void)ud; int x1,y1,x2,y2; fx_widget_rect(w,&x1,&y1,&x2,&y2);
    int cw=x2-x1+1, ch=y2-y1+1;
    if(!s_pt_init){ srand(12345);
        for(int i=0;i<PT_MAX;i++){ s_pt[i].x=(float)(rand()%cw); s_pt[i].y=(float)(rand()%ch);
            float a=(float)(rand()%360)*0.01745f, sp=0.5f+(float)(rand()%100)/100.0f;
            s_pt[i].vx=cosf(a)*sp; s_pt[i].vy=sinf(a)*sp; s_pt[i].c=(uint8_t)(rand()%6); }
        s_pt_init=1; s_pt_last=pt_now(); }
    int hw=cw/2, hh=ch/2; if(hw<1)hw=1; if(hh<1)hh=1;
    if(!s_ptimg || s_ptimg_w!=hw || s_ptimg_h!=hh){ s_ptimg=fx_image_create(hw,hh); s_ptimg_w=hw; s_ptimg_h=hh; }
    if(!s_ptimg) return;
    double now=pt_now(); double dt=now-s_pt_last; s_pt_last=now; if(dt<0.1)dt=0.1; if(dt>50)dt=50;
    s_pt_fps=s_pt_fps*0.9f+(float)(1000.0/dt)*0.1f;
    uint32_t *px = s_ptimg->px;
    memset(px, 0, (size_t)hw*hh*sizeof(uint32_t));
    static const uint32_t cols[6]={FX_RED,FX_GREEN,FX_BLUE,FX_YELLOW,FX_CYAN,FX_MAGENTA};
    for(int i=0;i<s_pt_n;i++){ pt_t*p=&s_pt[i];
        p->x+=p->vx*(float)dt*0.06f; p->y+=p->vy*(float)dt*0.06f;
        if(p->x<0)p->x+=(float)cw;
        if(p->x>=cw)p->x-=(float)cw;
        if(p->y<0)p->y+=(float)ch;
        if(p->y>=ch)p->y-=(float)ch;
        int X=(int)p->x>>1, Y=(int)p->y>>1;
        if(X>=0&&X<hw&&Y>=0&&Y<hh) px[Y*hw+X]=cols[p->c]; }
    fx_draw_image(s_ptimg, 0, 0, cw, ch);   /* GPU 2x blit upscale */
    char buf[64]; snprintf(buf,sizeof(buf),"FPS:%.0f  N:%d  GPU-blit",s_pt_fps,s_pt_n);
    fx_draw_text_c(4,4,buf,FX_GREEN,FX_BLACK);
}
void app_init(void) {
    /* 动画默认关, 需要时 fx_animation(1) */
    printf("[I] demo: fxtk demo start (3D Raymarch)\n");
    fxtk_set_fps_debug(0);   /* 3D/particle pages already show FPS; don't overlay a global FPS badge on the scrolling canvas */
    gpu_raymarch_start();   /* kick off the GPU channel background thread once */
    for (int i = 0; i < 3; i++) s_pics[i] = make_pic(i);
    if (s_pics[1]) fx_image_grayscale(s_pics[1]);
    if (s_pics[2]) fx_image_tint(s_pics[2], FX_RGB(0, 200, 255), 90);
    fx_set_bg(FX_WINDOW_BG);
    /* keyboard/mouse page already monitors coordinates; don't overlay high-frequency touch debug text, to avoid polluting the scroll page's frame/text cache */
    fx_set_touch_debug(0);
    {   /* 标题统一取 FXTK_VERSION, 不再手写版本号 (此前写着 v2.2 已过时) */
        static char _title[64];
        snprintf(_title, sizeof(_title), "fxtk v%s · demo (%s)", FXTK_VERSION,
                 fx_backend_name());
        fx_set_window_title(_title);
    }
    build_ui();
    fx_canvas_new(pixel("88,271", "88,271"), name("fixer"), anim(1),
                  color(FX_RGB(240,240,240)), call(on_fix));
}
