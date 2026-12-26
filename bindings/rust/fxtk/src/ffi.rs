//! C ABI 类型与原始 FFI 声明。上层模块一律通过 crate::ffi 调用。

use std::ffi::{c_char, c_int, c_void};

pub type RawWidget = c_void;
pub type RawImage = c_void;
pub type RawSvg = c_void;
pub(crate) type RawCb = Option<extern "C" fn(*mut RawWidget, *mut c_void)>;

#[repr(C)]
#[derive(Clone, Copy)]
pub union FxAttrVal {
    pub rect: [i16; 4],
    pub pct: [i16; 4],
    pub grid: FxGridVal,
    pub s: *const c_char,
    pub cb: *mut c_void,
    pub iv: i16,
    pub color: u32,
    pub w: *mut RawWidget,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct FxGridVal {
    pub name: *const c_char,
    pub r1: i16,
    pub c1: i16,
    pub r2: i16,
    pub c2: i16,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct FxAttr {
    pub tag: u32,
    pub val: FxAttrVal,
}

impl FxAttr {
    pub fn none() -> Self {
        Self { tag: 0, val: FxAttrVal { color: 0 } }
    }
}

extern "C" {
    pub fn fxtk_rs_run();
    pub fn sapp_request_quit();
    pub fn sapp_frame_count() -> u64;

    pub fn fxtk_rs_sizeof_attr() -> c_int;
    pub fn fxtk_rs_alignof_attr() -> c_int;
    pub fn fxtk_rs_text_nobg() -> u32;
    pub fn fxtk_rs_wtype(kind: c_int) -> c_int;
    pub fn fxtk_rs_attr_tag(which: c_int) -> u32;
    pub fn fxtk_rs_widget_alive(w: *const RawWidget) -> c_int;
    pub fn fxtk_rs_subtree_count(w: *mut RawWidget) -> c_int;
    pub fn fxtk_rs_subtree_fill(w: *mut RawWidget, out: *mut *mut RawWidget) -> c_int;
    pub fn fxtk_rs_image_get_px(im: *const RawImage, x: c_int, y: c_int, out: *mut u32) -> c_int;
    pub fn fxtk_rs_image_size(im: *const RawImage, w: *mut c_int, h: *mut c_int);

    pub fn pixel(a: *const c_char, b: *const c_char) -> FxAttr;
    pub fn percent(a: *const c_char, b: *const c_char) -> FxAttr;
    #[link_name = "title"]
    pub fn c_title(s: *const c_char) -> FxAttr;
    #[link_name = "name"]
    pub fn c_name(s: *const c_char) -> FxAttr;
    pub fn color(c: u32) -> FxAttr;
    pub fn fgcolor(c: u32) -> FxAttr;
    pub fn value(n: c_int) -> FxAttr;
    pub fn page(n: c_int) -> FxAttr;
    pub fn line(n: c_int) -> FxAttr;
    pub fn row(n: c_int) -> FxAttr;
    pub fn anim(n: c_int) -> FxAttr;
    pub fn border(n: c_int) -> FxAttr;
    pub fn radius(n: c_int) -> FxAttr;
    pub fn sidebar(n: c_int) -> FxAttr;
    pub fn dense() -> FxAttr;
    pub fn maxlen(n: c_int) -> FxAttr;
    pub fn grid5(name: *const c_char, r1: c_int, c1: c_int, r2: c_int, c2: c_int) -> FxAttr;
    pub fn image(img: *mut RawImage) -> FxAttr;

    pub fn fx_widget_new_impl(kind: c_int, attrs: *mut FxAttr) -> *mut RawWidget;
    pub fn fx_widget_type(w: *const RawWidget) -> c_int;
    pub fn fx_set_title(w: *mut RawWidget, s: *const c_char);
    pub fn fx_widget_title(w: *const RawWidget) -> *const c_char;
    pub fn fx_set_value(w: *mut RawWidget, v: c_int);
    pub fn fx_get_value(w: *const RawWidget) -> c_int;
    pub fn fx_set_color_w(w: *mut RawWidget, c: u32);
    pub fn fx_set_fgcolor(w: *mut RawWidget, c: u32);
    pub fn fx_set_visible(w: *mut RawWidget, vis: c_int);
    pub fn fx_set_cb(w: *mut RawWidget, cb: RawCb, ud: *mut c_void);
    pub fn fx_widget_rect(w: *const RawWidget, x1: *mut c_int, y1: *mut c_int, x2: *mut c_int, y2: *mut c_int);
    pub fn fx_widget_set_rect(w: *mut RawWidget, x1: c_int, y1: c_int, x2: c_int, y2: c_int);
    pub fn fx_textedit_text(w: *mut RawWidget) -> *const c_char;
    pub fn fx_textedit_set_readonly(w: *mut RawWidget, ro: c_int);
    pub fn fx_list_new(r1: *const c_char, r2: *const c_char) -> *mut RawWidget;
    pub fn fx_list_add(w: *mut RawWidget, t: *const c_char);
    pub fn fx_drop_new(r1: *const c_char, r2: *const c_char) -> *mut RawWidget;
    pub fn fx_drop_add(w: *mut RawWidget, t: *const c_char);
    pub fn fx_list_clear(w: *mut RawWidget);
    pub fn fx_list_sel(w: *mut RawWidget) -> c_int;
    pub fn fx_list_set_cb(w: *mut RawWidget, cb: RawCb);
    pub fn fx_wptr(w: *mut RawWidget) -> FxAttr;
    pub fn fx_delete_impl(attrs: *mut FxAttr);
    pub fn fx_find(name: *const c_char) -> *mut RawWidget;
    pub fn fx_parent(p: *mut RawWidget);
    pub fn fxtk_raise(w: *mut RawWidget);
    pub fn fxtk_lower(w: *mut RawWidget);
    pub fn fx_set_focus(w: *mut RawWidget);
    pub fn fx_get_focus() -> *mut RawWidget;
    pub fn fx_touch_state(x: *mut c_int, y: *mut c_int, pressed: *mut c_int);
    pub fn fx_touch_press(x: c_int, y: c_int);
    pub fn fx_touch_release(x: c_int, y: c_int);
    pub fn fx_pressed() -> *mut RawWidget;
    pub fn fx_set_image(w: *mut RawWidget, im: *mut RawImage);
    pub fn fx_flex_apply_simple(container: *mut RawWidget, dir: c_int, gap: c_int, pad: c_int, justify: c_int, align: c_int);

    pub fn fx_set_design_pixel(w: c_int, h: c_int);
    pub fn fx_get_design_pixel(w: *mut c_int, h: *mut c_int);
    pub fn fx_set_bg(c: u32);
    pub fn fx_animation(on: c_int);
    pub fn fx_set_aa(level: c_int);
    pub fn fx_screenshot(path: *const c_char) -> c_int;
    pub fn fxtk_sokol_request_shot();

    pub fn fx_image_load(path: *const c_char) -> *mut RawImage;
    pub fn fx_image_create(w: c_int, h: c_int) -> *mut RawImage;
    pub fn fx_image_free(im: *mut RawImage);
    pub fn fx_image_set_px(im: *mut RawImage, x: c_int, y: c_int, c: u32);

    pub fn fx_svg_parse(text: *const c_char) -> *mut RawSvg;
    pub fn fx_svg_load(path: *const c_char) -> *mut RawSvg;
    pub fn fx_svg_free(s: *mut RawSvg);
    pub fn fx_svg_draw(s: *const RawSvg, x: c_int, y: c_int, w: c_int, h: c_int);
    pub fn fx_svg_skipped(s: *const RawSvg) -> c_int;

    pub fn fx_canvas_size(cv: *mut RawWidget, w: *mut c_int, h: *mut c_int);
    pub fn fx_canvas_clear(cv: *mut RawWidget, color: u32);
    pub fn fx_set_color(c: u32);
    pub fn fx_fill_rect(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
    pub fn fx_draw_rect(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
    pub fn fx_fill_rect_round(x1: c_int, y1: c_int, x2: c_int, y2: c_int, r: c_int);
    pub fn fx_draw_rect_round(x1: c_int, y1: c_int, x2: c_int, y2: c_int, r: c_int);
    pub fn fx_draw_circle(cx: c_int, cy: c_int, r: c_int);
    pub fn fx_fill_circle(cx: c_int, cy: c_int, r: c_int);
    pub fn fx_draw_ellipse(cx: c_int, cy: c_int, rx: c_int, ry: c_int);
    pub fn fx_fill_ellipse(cx: c_int, cy: c_int, rx: c_int, ry: c_int);
    pub fn fx_draw_line(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
    pub fn fx_draw_triangle(x1: c_int, y1: c_int, x2: c_int, y2: c_int, x3: c_int, y3: c_int);
    pub fn fx_fill_triangle(x1: c_int, y1: c_int, x2: c_int, y2: c_int, x3: c_int, y3: c_int);
    pub fn fx_draw_arc(cx: c_int, cy: c_int, r: c_int, a1: c_int, a2: c_int);
    pub fn fx_fill_arc(cx: c_int, cy: c_int, r: c_int, a1: c_int, a2: c_int);
    pub fn fx_draw_polygon(pts: *const i16, n: c_int);
    pub fn fx_fill_polygon(pts: *const i16, n: c_int);
    pub fn fx_fill_rect_gradient(x1: c_int, y1: c_int, x2: c_int, y2: c_int, c1: u32, c2: u32, vertical: c_int);
    pub fn fx_draw_text_c(x: c_int, y: c_int, s: *const c_char, fg: u32, bg: u32);
    pub fn fxtk_draw_text_size(size: c_int, x: c_int, y: c_int, s: *const c_char, fg: u32, bg: u32);
    pub fn fx_text_width(s: *const c_char) -> c_int;
    pub fn fxtk_text_width_size(size: c_int, s: *const c_char) -> c_int;
    pub fn fx_draw_image(im: *mut RawImage, x: c_int, y: c_int, dw: c_int, dh: c_int);
    pub fn fx_draw_image_ex(im: *mut RawImage, x: c_int, y: c_int, dw: c_int, dh: c_int, dark: c_int);
    pub fn fx_canvas_push_affine(a: f32, b: f32, c: f32, d: f32, e: f32, f: f32);
    pub fn fx_canvas_pop_affine();
    pub fn fx_set_clip(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
    pub fn fx_reset_clip();

    pub fn fx_win_available() -> c_int;
    pub fn fx_win_set_borderless(on: c_int) -> c_int;
    pub fn fx_win_get_borderless() -> c_int;
    pub fn fx_win_set_always_on_top(on: c_int) -> c_int;
    pub fn fx_win_get_always_on_top() -> c_int;
    pub fn fx_win_get_decorated() -> c_int;
    pub fn fx_win_move(x: c_int, y: c_int) -> c_int;
    pub fn fx_win_get_pos(x: *mut c_int, y: *mut c_int) -> c_int;
    pub fn fx_win_center() -> c_int;
    pub fn fx_win_drag_begin();
    pub fn fx_set_window_title(s: *const c_char);
}
