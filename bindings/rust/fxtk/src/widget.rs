//! 控件句柄 `Widget`、类型化 `WidgetKind`、控件构造函数与删除子树清理。

use std::ffi::{c_int, CStr, CString};
use std::ptr;

use crate::attr::Attr;
use crate::cb;
use crate::ffi::{self, FxAttr, RawWidget};
use crate::image::{self, Image, ImageInner};
use std::rc::Rc;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum WidgetKind {
    Button = 0,
    Label = 1,
    Grid = 2,
    Canvas = 3,
    Slider = 4,
    Progress = 5,
    Checkbox = 6,
    Panel = 7,
    Tab = 8,
    Image = 9,
    TextEdit = 10,
    Scroll = 11,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum FlexDir { Row = 0, Col = 1 }

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum FlexJustify {
    Start = 0,
    Center = 1,
    End = 2,
    SpaceBetween = 3,
    SpaceAround = 4,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum FlexAlign {
    Start = 0,
    Center = 1,
    End = 2,
    Stretch = 3,
}

/// 控件句柄 (Copy, 不拥有所有权)。句柄指向的控件被删除后不应再使用;
/// `delete()` 会在删除前把整棵子树的回调闭包与图片挂载引用全部清掉。
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Widget(pub(crate) *mut RawWidget);

fn subtree_keys(w: *mut RawWidget) -> Vec<usize> {
    if w.is_null() { return Vec::new(); }
    let n = unsafe { ffi::fxtk_rs_subtree_count(w) };
    let mut out = Vec::new();
    if n > 0 {
        let mut buf = vec![ptr::null_mut::<RawWidget>(); n as usize];
        let m = unsafe { ffi::fxtk_rs_subtree_fill(w, buf.as_mut_ptr()) };
        let m = m.max(0).min(n) as usize;
        out.extend(buf[..m].iter().map(|p| *p as usize));
    }
    out.push(w as usize);
    out.sort_unstable();
    out.dedup();
    out
}

impl Widget {
    pub fn new(kind: WidgetKind, attrs: Vec<Attr>) -> Self { new_widget(kind, attrs) }

    pub fn raw(self) -> *mut RawWidget { self.0 }
    pub fn is_valid(self) -> bool { !self.0.is_null() }
    pub fn is_alive(self) -> bool { cb::widget_is_alive(self.0) }
    pub fn wtype(self) -> i32 { unsafe { ffi::fx_widget_type(self.0) } }

    pub fn set_title(self, s: &str) {
        if let Ok(c) = CString::new(s) { unsafe { ffi::fx_set_title(self.0, c.as_ptr()) } }
    }
    pub fn title(self) -> String {
        unsafe {
            let p = ffi::fx_widget_title(self.0);
            if p.is_null() { String::new() } else { CStr::from_ptr(p).to_string_lossy().into_owned() }
        }
    }
    pub fn set_value(self, v: i32) { unsafe { ffi::fx_set_value(self.0, v) } }
    pub fn value(self) -> i32 { unsafe { ffi::fx_get_value(self.0) } }
    pub fn set_color(self, c: u32) { unsafe { ffi::fx_set_color_w(self.0, c) } }
    pub fn set_fgcolor(self, c: u32) { unsafe { ffi::fx_set_fgcolor(self.0, c) } }
    pub fn set_visible(self, on: bool) { unsafe { ffi::fx_set_visible(self.0, on as c_int) } }
    pub fn rect(self) -> (i32, i32, i32, i32) {
        let (mut x1, mut y1, mut x2, mut y2) = (0, 0, 0, 0);
        unsafe { ffi::fx_widget_rect(self.0, &mut x1, &mut y1, &mut x2, &mut y2) };
        (x1, y1, x2, y2)
    }
    pub fn set_rect(self, x1: i32, y1: i32, x2: i32, y2: i32) {
        unsafe { ffi::fx_widget_set_rect(self.0, x1, y1, x2, y2) }
    }
    pub fn text(self) -> String {
        unsafe {
            let p = ffi::fx_textedit_text(self.0);
            if p.is_null() { String::new() } else { CStr::from_ptr(p).to_string_lossy().into_owned() }
        }
    }
    pub fn set_readonly(self, on: bool) { unsafe { ffi::fx_textedit_set_readonly(self.0, on as c_int) } }
    pub fn set_focus(self) { unsafe { ffi::fx_set_focus(self.0) } }

    pub fn raise(self) { unsafe { ffi::fxtk_raise(self.0) } }
    pub fn lower(self) { unsafe { ffi::fxtk_lower(self.0) } }

    pub fn list_add(self, item: &str) { if let Ok(c) = CString::new(item) { unsafe { ffi::fx_list_add(self.0, c.as_ptr()) } } }
    pub fn drop_add(self, item: &str) { if let Ok(c) = CString::new(item) { unsafe { ffi::fx_drop_add(self.0, c.as_ptr()) } } }
    pub fn list_clear(self) { unsafe { ffi::fx_list_clear(self.0) } }
    pub fn list_sel(self) -> i32 { unsafe { ffi::fx_list_sel(self.0) } }

    /// 换图并自动更新图片挂载生命周期引用 (旧图若不再被其它地方引用会随之释放)。
    pub fn set_image(self, img: &Image) {
        image::attach(self.0, &img.inner);
        unsafe { ffi::fx_set_image(self.0, img.as_ptr()) };
    }

    pub fn on_click<F: FnMut(Widget) + 'static>(self, f: F) { cb::bind_click(self, Box::new(f)); }
    pub fn on_select<F: FnMut(Widget, i32) + 'static>(self, f: F) { cb::bind_select(self, Box::new(f)); }
    pub fn on_draw<F: FnMut(Widget) + 'static>(self, f: F) { self.on_click(f) }

    pub fn flex_simple(self, dir: FlexDir, gap: i32, pad: i32, justify: FlexJustify, align: FlexAlign) {
        unsafe {
            ffi::fx_flex_apply_simple(self.0, dir as c_int, gap, pad, justify as c_int, align as c_int)
        }
    }

    pub fn delete(self) {
        if self.0.is_null() { return; }
        let keys = subtree_keys(self.0);
        cb::remove_widget_ptrs(&keys);
        image::remove_attachments(&keys);
        let mut arr: [FxAttr; 2] = [unsafe { ffi::fx_wptr(self.0) }, FxAttr::none()];
        unsafe { ffi::fx_delete_impl(arr.as_mut_ptr()) };
    }

    pub(crate) fn attach_inner_image(self, inner: &Rc<ImageInner>) {
        image::attach(self.0, inner);
    }
}

pub fn new_widget(kind: WidgetKind, attrs: Vec<Attr>) -> Widget {
    let wtype = unsafe { ffi::fxtk_rs_wtype(kind as c_int) };
    let mut c_attrs: Vec<FxAttr> = Vec::with_capacity(attrs.len() + 1);
    let mut keep_alive: Vec<CString> = Vec::new();
    let mut last_cb: Option<Box<dyn FnMut(Widget)>> = None;
    let mut last_img: Option<Rc<ImageInner>> = None;
    for a in attrs {
        let Attr { raw, mut keep, cb: attr_cb, img } = a;
        keep_alive.append(&mut keep);
        match attr_cb {
            Some(f) => last_cb = Some(f),
            None => c_attrs.push(raw),
        }
        if let Some(im) = img { last_img = Some(im); }
    }
    c_attrs.push(FxAttr::none());
    let w = Widget(unsafe { ffi::fx_widget_new_impl(wtype, c_attrs.as_mut_ptr()) });
    drop(keep_alive); // C 已将 title/name 拷入控件内部数组后才释放
    if w.is_valid() {
        if let Some(im) = last_img { w.attach_inner_image(&im); }
        if let Some(cb) = last_cb { cb::bind_click(w, cb); }
    }
    w
}

pub fn button(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Button, attrs) }
pub fn label(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Label, attrs) }
pub fn grid_map(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Grid, attrs) }
pub fn canvas(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Canvas, attrs) }
pub fn slider(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Slider, attrs) }
pub fn progress(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Progress, attrs) }
pub fn checkbox(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Checkbox, attrs) }
pub fn panel(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Panel, attrs) }
pub fn tab(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Tab, attrs) }
pub fn textedit(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::TextEdit, attrs) }
pub fn scroll_view(attrs: Vec<Attr>) -> Widget { new_widget(WidgetKind::Scroll, attrs) }

pub fn image_view(img: &Image, mut attrs: Vec<Attr>) -> Widget {
    let mut all = Vec::with_capacity(attrs.len() + 1);
    all.push(crate::attr::image(img));
    all.append(&mut attrs);
    new_widget(WidgetKind::Image, all)
}

pub fn list(r1: &str, r2: &str) -> Widget {
    let a = CString::new(r1).unwrap();
    let b = CString::new(r2).unwrap();
    Widget(unsafe { ffi::fx_list_new(a.as_ptr(), b.as_ptr()) })
}

pub fn dropdown(r1: &str, r2: &str) -> Widget {
    let a = CString::new(r1).unwrap();
    let b = CString::new(r2).unwrap();
    Widget(unsafe { ffi::fx_drop_new(a.as_ptr(), b.as_ptr()) })
}

pub fn find(name: &str) -> Option<Widget> {
    let c = CString::new(name).ok()?;
    let p = unsafe { ffi::fx_find(c.as_ptr()) };
    if p.is_null() { None } else { Some(Widget(p)) }
}

pub fn parent(p: Option<Widget>) { unsafe { ffi::fx_parent(p.map(|w| w.0).unwrap_or(ptr::null_mut())) } }
pub fn focus() -> Option<Widget> {
    let p = unsafe { ffi::fx_get_focus() };
    if p.is_null() { None } else { Some(Widget(p)) }
}
pub fn pressed() -> Option<Widget> {
    let p = unsafe { ffi::fx_pressed() };
    if p.is_null() { None } else { Some(Widget(p)) }
}
pub fn touch_state() -> (i32, i32, bool) {
    let (mut x, mut y, mut pr) = (0, 0, 0);
    unsafe { ffi::fx_touch_state(&mut x, &mut y, &mut pr) };
    (x, y, pr != 0)
}
