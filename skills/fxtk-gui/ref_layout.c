/* ref_layout.c — fxtk skill 进阶布局参考 (grid / tab / list / drop / image / 安全删除)
 *
 * 与 ref_app.c 一样由 verify.sh 编译验证, 并用 build_standalone.sh 实际链接。
 * 演示规则:
 *   - fx_set_design_pixel 指定 960x600 设计稿, 与 fxtk_app_size 窗口尺寸一致;
 *   - grid("g", r1, c1, r2, c2) 行列号 1 起且闭区间, 网格 line(行数) / row(列数);
 *   - tab 子控件靠 page(n) 归属页签页, 且必须用 fx_parent(tab) 挂为子件;
 *   - 删除控件不在自己的点击回调里直接删, 置标志位在 fxtk_app_frame() 里删并清空指针。
 */
#include "fxtk.h"
#include "fxtk_desktop.h"
#include "fxtk_image.h"
#include "fxtk_app.h"
#include <stdint.h>
#include <stdio.h>

static fx_widget_t *s_list = 0;
static fx_widget_t *s_drop = 0;
static fx_widget_t *s_del_me = 0;
static fx_widget_t *s_info = 0;
static fx_image_t *s_icon = 0;
static int s_pending_del = 0;

static void on_item(fx_widget_t *w, void *ud)
{
    /* 列表/下拉选择回调: ud 是 (void*)(intptr_t)行号, 选中项也可用 fx_list_sel(w) 读 */
    int idx = (int)(intptr_t)ud;
    (void)w;
    char buf[80];
    snprintf(buf, sizeof buf, "selected index %d (sel=%d)", idx, fx_list_sel(s_drop));
    if (s_info) fx_set_title(s_info, buf);
}

static void on_del_clicked(fx_widget_t *w, void *ud)
{
    (void)w; (void)ud;
    s_pending_del = 1;   /* 回调里只置标志, 不在遍历栈里删控件 */
}

void fxtk_app_init(void)
{
    fx_set_design_pixel(960, 600);   /* 合法范围 16..8192 */
    fx_set_bg(FX_RGB(242, 244, 248));

    /* 顶部标题与待删除按钮 (PIXEL 是编译期参数个数检查的类型化宏) */
    s_info = fx_label_new(PIXEL(20, 14, 600, 46), title("pick a row below"));
    s_del_me = fx_button_new(PIXEL(640, 14, 790, 50), title("Delete me safely"), call(on_del_clicked));

    /* 命名网格: line(行数)=3, row(列数)=3 —— 网格的行/列数参数名见 docs/syntax.md */
    fx_grid_map(PIXEL(20, 64, 600, 200), line(3), row(3), name("grid1"));
    const char *cells[3][3] = {{"A1", "A2", "A3"}, {"B1", "B2", "B3"}, {"C1", "C2", "C3"}};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            fx_button_new(grid("grid1", r + 1, c + 1, r + 1, c + 1), title(cells[r][c]));
        }
    }

    /* 列表与下拉: 坐标参数是字符串 ("x1,y1","x2,y2"), 不是 pixel() 属性 */
    s_list = fx_list_new("20,216", "280,470");
    for (int i = 0; i < 12; i++) {
        char b[32];
        snprintf(b, sizeof b, "List row %d", i + 1);
        fx_list_add(s_list, b);   /* fx_list_add 内部复制字符串, 栈缓冲安全 */
    }
    fx_list_set_cb(s_list, on_item);

    s_drop = fx_drop_new("300,216", "560,246");
    for (int i = 0; i < 6; i++) {
        char b[32];
        snprintf(b, sizeof b, "Option %d", i + 1);
        fx_drop_add(s_drop, b);
    }
    fx_list_set_cb(s_drop, on_item);   /* 下拉选择回调同样走 fx_list_set_cb */

    /* 图片控件: 程序化生成图标, 不依赖外部文件; 删除图片控件本身不会 free 你的 fx_image_t */
    s_icon = fx_image_create(48, 48);
    if (s_icon) {
        for (int y = 0; y < s_icon->h; y++)
            for (int x = 0; x < s_icon->w; x++)
                fx_image_set_px(s_icon, x, y, ((x / 8 + y / 8) & 1) ? FX_RGB(33, 150, 243) : FX_WHITE);
        fx_image_new(PIXEL(805, 70, 853, 118), image(s_icon));
    }

    /* 页签容器: title 用英文逗号分隔页名; 子件 fx_parent(tab) 后写 page(0)/page(1) */
    fx_widget_t *tab = fx_tab_new(PIXEL(640, 216, 940, 470), title("Page0,Page1"), name("tabs"));
    fx_parent(tab);
    /* 注意: 子控件的 pixel 坐标是【相对父控件左上角】的偏移, 不是窗口绝对坐标!
     * tab 左上角是 (640,216), 正文放在局部 (10,44)-(280,76) 即屏幕 (650,260)-(920,292)。 */
    fx_label_new(pixel("10,44", "280,76"), page(0), title("Content of page 0"));
    fx_label_new(pixel("10,44", "280,76"), page(1), title("Content of page 1"));
    fx_parent(NULL);   /* 用完恢复父级, 避免后续控件全挂进 tab */
}

void fxtk_app_frame(void)
{
    if (s_pending_del && s_del_me) {
        fx_delete(fx_wptr(s_del_me));   /* fx_wptr 把控件指针包装成删除宏要的属性 */
        s_del_me = 0;                   /* 删除后原指针立即失效, 必须置空 */
        s_pending_del = 0;
        if (s_info) fx_set_title(s_info, "button deleted");
    }
}

const char *fxtk_app_title(void) { return "fxtk layout reference"; }
void fxtk_app_size(int *w, int *h) { *w = 960; *h = 600; }
