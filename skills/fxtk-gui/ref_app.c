/* ref_app.c — fxtk skill 基础参考程序 (ground truth, 由 verify.sh 以 -Wall -Wextra 验证 0 告警)
 *
 * 覆盖: label / button / checkbox / slider / progress / textedit(含 readonly) /
 *      动画 canvas 绘制与文字 / fx_find / fx_set_title / fx_get_value / fx_canvas_size。
 * 外壳是 fxtk_app.h: 不要写 main(), 实现 fxtk_app_init() 即可。
 */
#include "fxtk.h"          /* 核心控件 + 立即模式绘图 + 属性宏 */
#include "fxtk_desktop.h"  /* fx_textedit_new, maxlen, fx_set_fgcolor */
#include "fxtk_app.h"      /* 应用外壳: 提供 main(), 负责字体/屏幕尺寸/驱动初始化 */
#include <stdio.h>

static fx_widget_t *s_status = 0;
static fx_widget_t *s_edit   = 0;
static int s_count = 0;

static void on_click(fx_widget_t *w, void *ud)
{
    (void)w; (void)ud;
    char buf[64];
    snprintf(buf, sizeof buf, "clicked %d", ++s_count);
    if (s_status) fx_set_title(s_status, buf);   /* 标签文字更新会自动标脏重绘 */
}

static void on_check(fx_widget_t *w, void *ud)
{
    (void)ud;
    int on = fx_get_value(w);
    if (s_edit) fx_textedit_set_readonly(s_edit, on);
    if (s_status) fx_set_title(s_status, on ? "textbox locked" : "textbox editable");
}

static void on_slide(fx_widget_t *w, void *ud)
{
    (void)ud;
    char buf[64];
    snprintf(buf, sizeof buf, "slider = %d", fx_get_value(w));
    if (s_status) fx_set_title(s_status, buf);
}

/* 画布回调: 坐标是画布本地坐标, (0,0) 为画布左上角, 用 fx_canvas_size 取宽高 */
static void on_draw(fx_widget_t *w, void *ud)
{
    (void)ud;
    int cw = 0, ch = 0;
    fx_canvas_size(w, &cw, &ch);
    fx_canvas_clear(w, FX_RGB(250, 250, 252));

    fx_set_color(FX_RGB(33, 150, 243));
    fx_fill_circle(cw / 2, ch / 2, ch / 4);
    fx_fill_rect(8, 34, cw / 3, ch / 3);

    fx_set_color(FX_RGB(244, 67, 54));
    fx_draw_rect(1, 1, cw - 2, ch - 2);
    fx_draw_line(0, ch - 1, cw - 1, 34);

    fx_fill_rect_gradient(8, ch - 40, cw - 9, ch - 9, FX_YELLOW, FX_RED, 1);

    fx_draw_text_c(8, 8, "fxtk canvas", FX_RGB(30, 30, 30), FX_TEXT_NOBG);
}

void fxtk_app_init(void)
{
    fx_set_bg(FX_RGB(245, 245, 247));

    fx_label_new(pixel("12,10", "300,34"), name("ttl"), title("fxtk reference app"));
    s_status = fx_label_new(pixel("12,36", "300,58"), title("ready"));

    fx_button_new(pixel("12,66", "150,100"), name("go"), title("Click"), call(on_click));
    fx_checkbox_new(pixel("158,66", "300,100"), name("lock"), title("Read-only"), call(on_check));

    fx_slider_new(pixel("12,108", "300,124"), name("sld"), value(60), call(on_slide));
    fx_progress_new(pixel("12,132", "300,146"), name("prg"), value(40));

    s_edit = fx_textedit_new(pixel("12,154", "300,186"), name("edit"),
                             title("Editable text"), maxlen(20));

    fx_canvas_new(pixel("308,10", "468,262"), name("cv"), anim(1), call(on_draw));
}

const char *fxtk_app_title(void) { return "fxtk reference app"; }
