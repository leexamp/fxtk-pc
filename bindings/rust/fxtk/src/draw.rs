//! 画布回调内的立即模式绘图封装 (局部坐标, (0,0) 为画布左上角)。

use std::ffi::CString;

use crate::ffi;
use crate::image::Image;
use crate::svg::Svg;
use crate::widget::Widget;

pub fn size(w: Widget) -> (i32, i32) {
    let (mut cw, mut ch) = (0, 0);
    unsafe { ffi::fx_canvas_size(w.0, &mut cw, &mut ch) };
    (cw, ch)
}
pub fn clear(w: Widget, c: u32) { unsafe { ffi::fx_canvas_clear(w.0, c) } }
pub fn set_color(c: u32) { unsafe { ffi::fx_set_color(c) } }

pub fn draw_rect(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_draw_rect(x1, y1, x2, y2) } }
pub fn fill_rect(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_fill_rect(x1, y1, x2, y2) } }
pub fn draw_rect_round(x1: i32, y1: i32, x2: i32, y2: i32, r: i32) { unsafe { ffi::fx_draw_rect_round(x1, y1, x2, y2, r) } }
pub fn fill_rect_round(x1: i32, y1: i32, x2: i32, y2: i32, r: i32) { unsafe { ffi::fx_fill_rect_round(x1, y1, x2, y2, r) } }

pub fn draw_circle(cx: i32, cy: i32, r: i32) { unsafe { ffi::fx_draw_circle(cx, cy, r) } }
pub fn fill_circle(cx: i32, cy: i32, r: i32) { unsafe { ffi::fx_fill_circle(cx, cy, r) } }
pub fn draw_ellipse(cx: i32, cy: i32, rx: i32, ry: i32) { unsafe { ffi::fx_draw_ellipse(cx, cy, rx, ry) } }
pub fn fill_ellipse(cx: i32, cy: i32, rx: i32, ry: i32) { unsafe { ffi::fx_fill_ellipse(cx, cy, rx, ry) } }
pub fn draw_line(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_draw_line(x1, y1, x2, y2) } }
pub fn draw_triangle(x1: i32, y1: i32, x2: i32, y2: i32, x3: i32, y3: i32) { unsafe { ffi::fx_draw_triangle(x1, y1, x2, y2, x3, y3) } }
pub fn fill_triangle(x1: i32, y1: i32, x2: i32, y2: i32, x3: i32, y3: i32) { unsafe { ffi::fx_fill_triangle(x1, y1, x2, y2, x3, y3) } }
pub fn draw_arc(cx: i32, cy: i32, r: i32, a1: i32, a2: i32) { unsafe { ffi::fx_draw_arc(cx, cy, r, a1, a2) } }
pub fn fill_arc(cx: i32, cy: i32, r: i32, a1: i32, a2: i32) { unsafe { ffi::fx_fill_arc(cx, cy, r, a1, a2) } }

fn flat_pts(pts: &[(i16, i16)]) -> Vec<i16> {
    let mut v = Vec::with_capacity(pts.len() * 2);
    for &(x, y) in pts { v.push(x); v.push(y); }
    v
}

pub fn draw_polygon(pts: &[(i16, i16)]) {
    if pts.len() < 2 { return; }
    let v = flat_pts(pts);
    unsafe { ffi::fx_draw_polygon(v.as_ptr(), pts.len() as i32) }
}

pub fn fill_polygon(pts: &[(i16, i16)]) {
    if pts.len() < 3 { return; }
    let v = flat_pts(pts);
    unsafe { ffi::fx_fill_polygon(v.as_ptr(), pts.len() as i32) }
}

pub fn gradient_v(x1: i32, y1: i32, x2: i32, y2: i32, c1: u32, c2: u32) {
    unsafe { ffi::fx_fill_rect_gradient(x1, y1, x2, y2, c1, c2, 1) }
}

/// 渐变填充: vertical=true 上下渐变, false 左右渐变。
pub fn gradient(x1: i32, y1: i32, x2: i32, y2: i32, c1: u32, c2: u32, vertical: bool) {
    unsafe { ffi::fx_fill_rect_gradient(x1, y1, x2, y2, c1, c2, vertical as i32) }
}

pub fn text(x: i32, y: i32, s: &str, fg: u32, bg: u32) {
    if let Ok(c) = CString::new(s) { unsafe { ffi::fx_draw_text_c(x, y, c.as_ptr(), fg, bg) } }
}

pub fn text_size(size_px: i32, x: i32, y: i32, s: &str, fg: u32, bg: u32) {
    if let Ok(c) = CString::new(s) { unsafe { ffi::fxtk_draw_text_size(size_px, x, y, c.as_ptr(), fg, bg) } }
}

pub fn text_width(s: &str) -> i32 {
    CString::new(s).map(|c| unsafe { ffi::fx_text_width(c.as_ptr()) }).unwrap_or(0)
}

pub fn text_width_size(size_px: i32, s: &str) -> i32 {
    CString::new(s).map(|c| unsafe { ffi::fxtk_text_width_size(size_px, c.as_ptr()) }).unwrap_or(0)
}

pub fn image(im: &Image, x: i32, y: i32, dw: i32, dh: i32) {
    unsafe { ffi::fx_draw_image(im.as_ptr(), x, y, dw, dh) }
}

pub fn image_ex(im: &Image, x: i32, y: i32, dw: i32, dh: i32, dark: bool) {
    unsafe { ffi::fx_draw_image_ex(im.as_ptr(), x, y, dw, dh, dark as i32) }
}

pub fn svg(s: &Svg, x: i32, y: i32, w: i32, h: i32) { s.draw(x, y, w, h) }

pub fn push_affine(a: f32, b: f32, c: f32, d: f32, e: f32, f: f32) {
    unsafe { ffi::fx_canvas_push_affine(a, b, c, d, e, f) }
}
pub fn pop_affine() { unsafe { ffi::fx_canvas_pop_affine() } }
pub fn set_clip(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_set_clip(x1, y1, x2, y2) } }
pub fn reset_clip() { unsafe { ffi::fx_reset_clip() } }
