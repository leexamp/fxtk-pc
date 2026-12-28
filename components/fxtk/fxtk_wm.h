/**
 * fxtk_wm.h — 画布内多窗口管理器 (自绘窗口外观, 按 z 序直接合成到当前画布)
 *
 * 每扇窗的边框/标题栏/焦点高亮直接画在当前画布上, 内容通过 fx_canvas_begin 以该窗内容区
 * 为局部原点与裁剪直接绘制(无离屏纹理复制, 任意缩放都保持文字/线条清晰), 支持重叠/z 序/
 * 透明度混合图元、槽位删除复用、标题栏拖动与点击置顶、内容仿射旋转。
 *
 * 用法 (在一张铺满舞台的画布回调里):
 *   int a = fx_wm_add("fxtk", FX_WM_LINUX, 640, 360);
 *   fx_wm_set(a, x, y, w, h);
 *   ...画背景...
 *   fx_wm_draw(draw_content, ud);              // 按 z 序绘制窗口外框与内容
 *   int tx, ty, pr; fx_touch_state(&tx, &ty, &pr);
 *   fx_wm_handle_input(tx, ty, pr);            // 可选: 拖动标题栏/点击聚焦置顶(下一帧生效移动)
 */
#ifndef FXTK_WM_H
#define FXTK_WM_H
#include "fxtk.h"

#define FX_WM_LINUX 0
#define FX_WM_WIN11 1
#define FX_WM_TERM  2
#define FX_WM_PLAIN 3

typedef void (*fx_wm_content_fn)(int idx, int cw, int ch, void *ud);

int   fx_wm_add(const char *title, int style, int cw, int ch);
void  fx_wm_set(int idx, float x, float y, float w, float h);
void  fx_wm_set_style(int idx, int st);
void  fx_wm_set_title(int idx, const char *title);
void  fx_wm_set_z(int idx, int z);
void  fx_wm_set_focus(int idx, int focus);
void  fx_wm_set_visible(int idx, int vis);
void  fx_wm_set_rot(int idx, float deg);
void  fx_wm_set_ui(float k);
void  fx_wm_prepare(fx_wm_content_fn content, void *ud);   /* 兼容保留(空操作) */
void  fx_wm_draw(fx_wm_content_fn content, void *ud);      /* 画所有窗口: 边框/标题栏/内容 */
void  fx_wm_remove(int idx);      /* 删除一扇窗口(销毁其隐藏基准画布, 释放槽位供 add 复用) */
void  fx_wm_clear_all(void);      /* 清空全部 WM 窗口并重置槽位计数 */
int   fx_wm_handle_input(int x, int y, int pressed); /* 点击聚焦置顶/标题栏拖动; 返回 1 表示输入落在某窗口上并被捕获 */
int   fx_wm_count(void);
void  fx_wm_get(int idx, float *x, float *y, float *w, float *h, int *style, int *focus);
int   fx_wm_title_h(int style);
#endif
