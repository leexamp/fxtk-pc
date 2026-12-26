/**
 * fxtk_internal.h — fxtk 内部共享定义
 */
#ifndef FXTK_INTERNAL_H
#define FXTK_INTERNAL_H

#include "fxtk_image.h"
#include "fxtk_backends.h"   /* fx_dev_px: 标签条几何按 dpi 换算 */

#define FX_TAB_H fx_dev_px(24)   /* 顶部/底部标签条高度 */
#define FX_TAB_SIDE fx_dev_px(88)  /* 左/右侧边栏标签条宽度 (英文标签较长时用) */

/* v2.3.1: 允许 -DFX_MAX_WIDGETS=n 覆盖 (此前源内硬定义, 命令行 -D 会被它覆盖) */
#ifndef FX_MAX_WIDGETS
/* v2.4.3: 控件池上限。4096 是 ESP 视角的取值; 两端已分化 —— PC 上它是能被真实触发的上限
 * (演示压测页会顶满, 之后新控件直接创建失败)。PC 取 8192(单控件 312B ≈ 2.5MB 静态池, 在 .bss 里;
 * 注意 .bss 按需分页, 未触碰的页不计常驻内存 —— 极简应用实测常驻约 7.3MB, 见 docs/internals.md),
 * ESP32 保持 4096; 两端都可用 -DFX_MAX_WIDGETS=N 覆盖。 */
#if !defined(FX_MAX_WIDGETS)
#  if defined(ESP_PLATFORM)
#    define FX_MAX_WIDGETS 4096
#  else
#    define FX_MAX_WIDGETS 8192    /* v2.4.3: 16384 → 8192(省约 2.6MB .bss; 压测页实际只到约 2820, 不影响可达规模与帧率) */
#  endif
#endif
#endif

#define FX_F_VISIBLE  0x01
#define FX_F_PRESSED  0x02
#define FX_F_ANIM     0x04
#define FX_F_BUF      0x08
#define FX_F_NOANIM   0x10   /* v2.4.3: 该控件显式关闭动画(anim(0)), 优先于全局开关 */
/* 0x20 空闲。特别注意: FX_F_READONLY 定义在公共头 fxtk.h ((1<<9)) —— 此处曾重复定义为 0x20,
 * 既与 FX_F_NOANIM 撞位、又与公共头不一致(每次编译喷重定义 warning), v2.4.5 已删除该重复定义。
 * 凡新增内部标志请从 0x20 起取, 并避开公共头已占用的 1<<7/1<<8/1<<9。 */

#define FX_POS_PIXEL   0
#define FX_POS_PERCENT 1
#define FX_POS_GRID    2

/* ============ v2.3 可选控件编译 (减小体积) ============
 * 用 -DFXTK_WIDGET_XXX=0 编译时裁掉对应控件的实现(绘制/创建), 减小二进制体积。
 * 默认全开(1), PC demo 全开行为不变; 主要给 ESP32 等体积受限平台按需裁剪。
 * 关闭的控件仍可创建(枚举不变), 但不会被绘制; 请只在实际用到的平台裁剪。
 * 例外: LIST/DROP 的工厂函数 (fx_list_new_p / fx_drop_new_p / fx_list_sel / fx_list_clear 等)
 * 也在裁剪守卫内, 裁掉后无法创建与操作 (autotrim.sh 已按此语义扫描)。 */
#ifndef FXTK_WIDGET_BUTTON
#define FXTK_WIDGET_BUTTON 1
#endif
#ifndef FXTK_WIDGET_LABEL
#define FXTK_WIDGET_LABEL 1
#endif
#ifndef FXTK_WIDGET_GRID
#define FXTK_WIDGET_GRID 1
#endif
#ifndef FXTK_WIDGET_CANVAS
#define FXTK_WIDGET_CANVAS 1
#endif
#ifndef FXTK_WIDGET_SLIDER
#define FXTK_WIDGET_SLIDER 1
#endif
#ifndef FXTK_WIDGET_PROGRESS
#define FXTK_WIDGET_PROGRESS 1
#endif
#ifndef FXTK_WIDGET_CHECKBOX
#define FXTK_WIDGET_CHECKBOX 1
#endif
#ifndef FXTK_WIDGET_PANEL
#define FXTK_WIDGET_PANEL 1
#endif
#ifndef FXTK_WIDGET_TAB
#define FXTK_WIDGET_TAB 1
#endif
#ifndef FXTK_WIDGET_IMAGE
#define FXTK_WIDGET_IMAGE 1
#endif
#ifndef FXTK_WIDGET_TEXTEDIT
#define FXTK_WIDGET_TEXTEDIT 1
#endif
#ifndef FXTK_WIDGET_LIST
#define FXTK_WIDGET_LIST 1
#endif
#ifndef FXTK_WIDGET_DROP
#define FXTK_WIDGET_DROP 1
#endif

/* 按对齐尺寸从大到小紧凑排布: 消除 64 位指针/4B int 交错造成的对齐空洞。
 * 字段类型、名称、数组容量(title[128]/name[24])与语义全部不变。 */
struct fx_widget {
    /* 8B 指针域 (10 个 = 80B, 连续零填充) */
    fx_widget_t *parent, *child, *sibling;
    fx_widget_t *grid_ref;
    const char *gname;   /* 指向静态字符串(如字面量), 供 fx_layout 晚绑定重解析 */
    char *text_buf;             /* TEXTEDIT 动态文本 */
    fx_cb_t cb;
    void *ud;
    fx_image_t *img;            /* 图片资源 (FX_W_IMAGE) */
    uint32_t *offbuf;           /* 离屏画布缓冲 (Canvas) */
    /* 4B 标量域 */
    fx_color_t bg, fg;
    int text_cap, caret, anchor, text_max;
    /* 2B 标量域 */
    uint16_t flags;
    int16_t x1, y1, x2, y2;
    int16_t ox1, oy1, ox2, oy2;
    int16_t px1, py1, px2, py2;
    int16_t gr1, gc1, gr2, gc2;
    int16_t scroll_y, content_h;  /* 滚动偏移 / 内容总高 */
    int16_t value, page, lines, rows;
    uint16_t offw, offh;        /* 离屏缓冲尺寸 */
    /* 1B 标量与字符数组域 */
    uint8_t type, pos_mode;
    uint8_t border, radius;
    uint8_t tab_side;   /* 标签页侧边栏方位: FX_TAB_TOP/LEFT/RIGHT/BOTTOM */
    char name[24];
    char title[128];
};

extern fx_widget_t s_root;

void fxtk_draw_all(void);
fx_widget_t *fxtk_alloc(void);
void fxtk_free(fx_widget_t *w);
void fxtk_link(fx_widget_t *parent, fx_widget_t *child);
void fxtk_extra_forget(const fx_widget_t *w);   /* v2.3.1: 控件删除时清 extra(list/drop)按指针索引的槽位 */
void fxtk_extra_reset(void);                    /* v2.3.1: fx_init 时清 extra 静态池与 s_pop 缓存 */
void fxtk_draw_canvases(void);
void fxtk_off_begin(fx_widget_t *cv);
void fxtk_off_end(fx_widget_t *cv);

void fxtk_draw_set_driver(const fx_driver_t *drv);
const fx_driver_t *fxtk_draw_get_driver(void);
void fxtk_draw_flush_all(void);

#if FXTK_WIDGET_BUTTON
void fxtk_draw_button(fx_widget_t *w);
#endif
#if FXTK_WIDGET_LABEL
void fxtk_draw_label(fx_widget_t *w);
#endif
#if FXTK_WIDGET_GRID
void fxtk_draw_grid(fx_widget_t *w);
#endif
#if FXTK_WIDGET_CANVAS
void fxtk_draw_canvas(fx_widget_t *w);
#endif
#if FXTK_WIDGET_SLIDER
void fxtk_draw_slider(fx_widget_t *w);
#endif
#if FXTK_WIDGET_PROGRESS
void fxtk_draw_progress(fx_widget_t *w);
#endif
#if FXTK_WIDGET_CHECKBOX
void fxtk_draw_checkbox(fx_widget_t *w);
#endif
#if FXTK_WIDGET_PANEL
void fxtk_draw_panel(fx_widget_t *w);
#endif
#if FXTK_WIDGET_TAB
void fxtk_draw_tab(fx_widget_t *w);
#endif
#if FXTK_WIDGET_IMAGE
void fxtk_draw_image(fx_widget_t *w);
#endif

#endif

/* v2.4.3: 该控件是否应播放动画(全局开 且 未用 anim(0) 显式关闭) */
int fx_widget_anim_ok(fx_widget_t *w);
void fxtk_anim_reset(void);   /* v2.4.4: 复位四张动画槽表(fx_init 时调用) */
void fxtk_anim_forget(fx_widget_t *w);  /* v2.5.1: 控件销毁时清它占的动画槽 */

/* v2.5.5: 统一滚动引擎(widgets/extra 也调用; 实现见 fxtk.c)
 * fxtk_scroll_step: 推进一帧并返回像素偏移(content_h<0 表示自动/沿用旧值)
 * fxtk_scrollbar_draw_local: 在画布回调的局部坐标(0,0)-(cw-1,ch-1)里画同一套滚动条 */
int  fxtk_scroll_step(fx_widget_t *w, int content_h, int view_h);
void fxtk_scrollbar_draw_local(int cw, int ch, int off, int content_h);
int  fxtk_canvas_active(void);                      /* 正在画布回调里(局部坐标) */
fx_widget_t *fxtk_scroll_widget_at(int x, int y);   /* 光标下可滚动控件(触摸用, 内容超出才算) */
int  fxtk_scroll_content_of(fx_widget_t *w);        /* 统一内容高(含滚动容器自动推导) */
int  fxtk_scroll_view_of(fx_widget_t *w);           /* 统一视口高 */
void fxtk_put_px_alpha(int x, int y, uint32_t c, int a);  /* v2.5.1(H3): 离屏 alpha 混合写像素 */
