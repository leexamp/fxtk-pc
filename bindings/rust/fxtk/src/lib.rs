//! fxtk 的 Rust 安全封装（对应 C 核心 `fxtk.h` + sokol/OpenGL 单窗口外壳）。
//!
//! - 字符串属性在 C 端拷贝前由 Rust `CString` 保活，`grid` 名称全局钉住，杜绝悬垂指针；
//! - 回调闭包存放在线程本地表内，触发时用 `catch_unwind` 包裹（panic 不会跨 FFI 展开），
//!   删除控件自动移除闭包；支持用 `FnMut(Widget)` 直接写回调；
//! - `fx_attr_t` 布局与控件类型常量通过 C 垫片在测试中校验一致，不手写魔数。

use std::cell::RefCell;
use std::collections::HashMap;
use std::ffi::{c_char, c_int, c_void, CStr, CString};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;
use std::sync::{Mutex, OnceLock};

type RawWidget = c_void;
type RawCb = Option<extern "C" fn(*mut RawWidget, *mut c_void)>;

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

mod ffi {
    use super::{c_char, c_int, c_void, FxAttr, RawCb, RawWidget};

    extern "C" {
        pub fn fxtk_rs_run();
        pub fn fxtk_rs_sizeof_attr() -> c_int;
        pub fn fxtk_rs_alignof_attr() -> c_int;
        pub fn fxtk_rs_text_nobg() -> u32;
        pub fn fxtk_rs_wtype(kind: c_int) -> c_int;

        pub fn pixel(a: *const c_char, b: *const c_char) -> FxAttr;
        pub fn percent(a: *const c_char, b: *const c_char) -> FxAttr;
        #[link_name = "title"] pub fn c_title(s: *const c_char) -> FxAttr;
        #[link_name = "name"] pub fn c_name(s: *const c_char) -> FxAttr;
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
        pub fn image(img: *mut c_void) -> FxAttr;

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
        pub fn fx_touch_press(x: c_int, y: c_int);
        pub fn fx_touch_release(x: c_int, y: c_int);
        pub fn fx_set_design_pixel(w: c_int, h: c_int);
        pub fn fx_set_bg(c: u32);
        pub fn fx_animation(on: c_int);
        pub fn fx_set_aa(level: c_int);
        pub fn fx_screenshot(path: *const c_char) -> c_int;
        pub fn fxtk_sokol_request_shot();

        pub fn fx_canvas_size(cv: *mut RawWidget, w: *mut c_int, h: *mut c_int);
        pub fn fx_canvas_clear(cv: *mut RawWidget, color: u32);
        pub fn fx_set_color(c: u32);
        pub fn fx_fill_rect(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
        pub fn fx_draw_rect(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
        pub fn fx_fill_rect_round(x1: c_int, y1: c_int, x2: c_int, y2: c_int, r: c_int);
        pub fn fx_draw_circle(cx: c_int, cy: c_int, r: c_int);
        pub fn fx_fill_circle(cx: c_int, cy: c_int, r: c_int);
        pub fn fx_draw_line(x1: c_int, y1: c_int, x2: c_int, y2: c_int);
        pub fn fx_fill_rect_gradient(x1: c_int, y1: c_int, x2: c_int, y2: c_int, c1: u32, c2: u32, vertical: c_int);
        pub fn fx_draw_text_c(x: c_int, y: c_int, s: *const c_char, fg: u32, bg: u32);
    }
}

/* ---------- 回调注册表与应用回调槽（线程本地，UI 单线程模型） ---------- */
thread_local! {
    static CB_MAP: RefCell<HashMap<usize, Box<dyn FnMut(Widget)>>> = RefCell::new(HashMap::new());
    static LIST_CB_MAP: RefCell<HashMap<usize, Box<dyn FnMut(Widget, i32)>>> = RefCell::new(HashMap::new());
    static APP_INIT: RefCell<Option<Box<dyn FnMut()>>> = const { RefCell::new(None) };
    static APP_FRAME: RefCell<Option<Box<dyn FnMut()>>> = const { RefCell::new(None) };
    static APP_POST: RefCell<Option<Box<dyn FnMut()>>> = const { RefCell::new(None) };
}
static APP_TITLE: OnceLock<CString> = OnceLock::new();
static APP_SIZE: OnceLock<(i32, i32)> = OnceLock::new();
static GRID_NAMES: OnceLock<Mutex<Vec<usize>>> = OnceLock::new();

extern "C" fn cb_trampoline(w: *mut RawWidget, _ud: *mut c_void) {
    let key = w as usize;
    let mut cb = CB_MAP.with(|m| m.borrow_mut().remove(&key));
    if let Some(mut f) = cb.take() {
        let _ = catch_unwind(AssertUnwindSafe(|| f(Widget(w))));
        CB_MAP.with(|m| {
            let mut mm = m.borrow_mut();
            mm.entry(key).or_insert(f);
        });
    }
}

extern "C" fn list_cb_trampoline(w: *mut RawWidget, ud: *mut c_void) {
    let key = w as usize;
    let idx = ud as usize as i32;
    let mut cb = LIST_CB_MAP.with(|m| m.borrow_mut().remove(&key));
    if let Some(mut f) = cb.take() {
        let _ = catch_unwind(AssertUnwindSafe(|| f(Widget(w), idx)));
        LIST_CB_MAP.with(|m| {
            let mut mm = m.borrow_mut();
            mm.entry(key).or_insert(f);
        });
    }
}

#[no_mangle]
pub extern "C" fn fxtk_app_init() {
    APP_INIT.with(|slot| {
        if let Some(mut f) = slot.borrow_mut().take() {
            let _ = catch_unwind(AssertUnwindSafe(|| f()));
        }
    });
}

#[no_mangle]
pub extern "C" fn fxtk_app_frame() {
    APP_FRAME.with(|slot| {
        let mut opt = slot.borrow_mut().take();
        if let Some(mut f) = opt.take() {
            let _ = catch_unwind(AssertUnwindSafe(|| f()));
            *slot.borrow_mut() = Some(f);
        }
    });
}

#[no_mangle]
pub extern "C" fn fxtk_rs_post_frame() {
    APP_POST.with(|slot| {
        let mut opt = slot.borrow_mut().take();
        if let Some(mut f) = opt.take() {
            let _ = catch_unwind(AssertUnwindSafe(|| f()));
            *slot.borrow_mut() = Some(f);
        }
    });
}

#[no_mangle]
pub extern "C" fn fxtk_rs_title() -> *const c_char {
    APP_TITLE.get().map(|c| c.as_ptr()).unwrap_or(ptr::null())
}

#[no_mangle]
pub extern "C" fn fxtk_rs_size(w: *mut c_int, h: *mut c_int) {
    let (sw, sh) = APP_SIZE.get().copied().unwrap_or((800, 480));
    unsafe {
        if !w.is_null() { *w = sw; }
        if !h.is_null() { *h = sh; }
    }
}

/* ---------- 控件句柄 ---------- */
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Widget(pub *mut RawWidget);

impl Widget {
    pub fn raw(self) -> *mut RawWidget { self.0 }
    pub fn is_valid(self) -> bool { !self.0.is_null() }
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
    pub fn set_rect(self, x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_widget_set_rect(self.0, x1, y1, x2, y2) } }
    pub fn text(self) -> String {
        unsafe {
            let p = ffi::fx_textedit_text(self.0);
            if p.is_null() { String::new() } else { CStr::from_ptr(p).to_string_lossy().into_owned() }
        }
    }
    pub fn raise(self) { unsafe { ffi::fxtk_raise(self.0) } }
    pub fn set_readonly(self, on: bool) { unsafe { ffi::fx_textedit_set_readonly(self.0, on as c_int) } }

    pub fn list_add(self, item: &str) { if let Ok(c) = CString::new(item) { unsafe { ffi::fx_list_add(self.0, c.as_ptr()) } } }
    pub fn drop_add(self, item: &str) { if let Ok(c) = CString::new(item) { unsafe { ffi::fx_drop_add(self.0, c.as_ptr()) } } }
    pub fn list_clear(self) { unsafe { ffi::fx_list_clear(self.0) } }
    pub fn list_sel(self) -> i32 { unsafe { ffi::fx_list_sel(self.0) } }

    pub fn on_click<F: FnMut(Widget) + 'static>(self, f: F) {
        CB_MAP.with(|m| { m.borrow_mut().insert(self.0 as usize, Box::new(f)); });
        unsafe { ffi::fx_set_cb(self.0, Some(cb_trampoline), ptr::null_mut()) };
    }
    pub fn on_select<F: FnMut(Widget, i32) + 'static>(self, f: F) {
        LIST_CB_MAP.with(|m| { m.borrow_mut().insert(self.0 as usize, Box::new(f)); });
        unsafe { ffi::fx_list_set_cb(self.0, Some(list_cb_trampoline)) };
    }
    pub fn on_draw<F: FnMut(Widget) + 'static>(self, f: F) { self.on_click(f) }

    pub fn delete(self) {
        if self.0.is_null() { return; }
        CB_MAP.with(|m| { m.borrow_mut().remove(&(self.0 as usize)); });
        LIST_CB_MAP.with(|m| { m.borrow_mut().remove(&(self.0 as usize)); });
        let mut arr = [unsafe { ffi::fx_wptr(self.0) }, FxAttr::none()];
        unsafe { ffi::fx_delete_impl(arr.as_mut_ptr()) };
    }
}

pub fn find(name: &str) -> Option<Widget> {
    let c = CString::new(name).ok()?;
    let p = unsafe { ffi::fx_find(c.as_ptr()) };
    if p.is_null() { None } else { Some(Widget(p)) }
}

pub fn touch_press(x: i32, y: i32) { unsafe { ffi::fx_touch_press(x, y) } }
pub fn touch_release(x: i32, y: i32) { unsafe { ffi::fx_touch_release(x, y) } }
pub fn parent(p: Option<Widget>) { unsafe { ffi::fx_parent(p.map(|w| w.0).unwrap_or(ptr::null_mut())) } }
pub fn set_design_pixel(w: i32, h: i32) { unsafe { ffi::fx_set_design_pixel(w, h) } }
pub fn set_bg(c: u32) { unsafe { ffi::fx_set_bg(c) } }
pub fn set_animation(on: bool) { unsafe { ffi::fx_animation(on as c_int) } }
pub fn set_aa(level: i32) { unsafe { ffi::fx_set_aa(level) } }
pub fn c_attr_layout() -> (usize, usize) { (unsafe { ffi::fxtk_rs_sizeof_attr() } as usize, unsafe { ffi::fxtk_rs_alignof_attr() } as usize) }
pub fn text_nobg() -> u32 { unsafe { ffi::fxtk_rs_text_nobg() } }
pub fn rgb(r: u8, g: u8, b: u8) -> u32 { ((r as u32) << 16) | ((g as u32) << 8) | (b as u32) }
/// 预约下一帧由 sokol 渲染管线抓取画面 (与随后的 screenshot 配合两步使用)。
pub fn request_screenshot() { unsafe { ffi::fxtk_sokol_request_shot() } }

/// 保存最近一次 request_screenshot 抓到的帧; 若未预约则返回 false。
pub fn screenshot(path: &str) -> bool {
    CString::new(path).map(|c| unsafe { ffi::fx_screenshot(c.as_ptr()) != 0 }).unwrap_or(false)
}

/* ---------- 属性构造 ---------- */
pub struct Attr {
    raw: FxAttr,
    _keep: Option<CString>,
    cb: Option<Box<dyn FnMut(Widget)>>,
}

fn simple_raw(raw: FxAttr) -> Attr { Attr { raw, _keep: None, cb: None } }
fn cstr_attr(raw_fn: impl FnOnce(*const c_char) -> FxAttr, s: &str) -> Attr {
    let c = CString::new(s).expect("fxtk string contains interior NUL byte");
    let raw = raw_fn(c.as_ptr());
    Attr { raw, _keep: Some(c), cb: None }
}

pub mod attr {
    use super::*;
    pub fn pixel(x1y1: &str, x2y2: &str) -> Attr {
        let a = CString::new(x1y1).expect("NUL in pixel");
        let b = CString::new(x2y2).expect("NUL in pixel");
        simple_raw(unsafe { ffi::pixel(a.as_ptr(), b.as_ptr()) })
    }
    pub fn percent(x1y1: &str, x2y2: &str) -> Attr {
        let a = CString::new(x1y1).expect("NUL in percent");
        let b = CString::new(x2y2).expect("NUL in percent");
        simple_raw(unsafe { ffi::percent(a.as_ptr(), b.as_ptr()) })
    }
    pub fn title(s: &str) -> Attr { cstr_attr(|p| unsafe { ffi::c_title(p) }, s) }
    pub fn text(s: &str) -> Attr { title(s) }
    pub fn name(s: &str) -> Attr { cstr_attr(|p| unsafe { ffi::c_name(p) }, s) }
    pub fn color(c: u32) -> Attr { simple_raw(unsafe { ffi::color(c) }) }
    pub fn fgcolor(c: u32) -> Attr { simple_raw(unsafe { ffi::fgcolor(c) }) }
    pub fn value(n: i32) -> Attr { simple_raw(unsafe { ffi::value(n) }) }
    pub fn page(n: i32) -> Attr { simple_raw(unsafe { ffi::page(n) }) }
    pub fn line(n: i32) -> Attr { simple_raw(unsafe { ffi::line(n) }) }
    pub fn row(n: i32) -> Attr { simple_raw(unsafe { ffi::row(n) }) }
    pub fn anim(on: bool) -> Attr { simple_raw(unsafe { ffi::anim(on as c_int) }) }
    pub fn border(n: i32) -> Attr { simple_raw(unsafe { ffi::border(n) }) }
    pub fn radius(n: i32) -> Attr { simple_raw(unsafe { ffi::radius(n) }) }
    pub fn dense() -> Attr { simple_raw(unsafe { ffi::dense() }) }
    pub fn maxlen(n: i32) -> Attr { simple_raw(unsafe { ffi::maxlen(n) }) }
    pub fn sidebar(side: i32) -> Attr { simple_raw(unsafe { ffi::sidebar(side) }) }
    pub fn tab_left() -> Attr { sidebar(1) }
    pub fn tab_top() -> Attr { sidebar(0) }
    pub fn image_raw(img: *mut c_void) -> Attr { simple_raw(unsafe { ffi::image(img) }) }
    pub fn grid(name: &str, r1: i32, c1: i32, r2: i32, c2: i32) -> Attr {
        let c = CString::new(name).expect("NUL in grid name");
        let raw = unsafe { ffi::grid5(c.as_ptr(), r1, c1, r2, c2) };
        // C 控件按指针保存 gname, 字符串必须比控件活得更久 -> 钉入全局列表(有界于网格数)
        let ptr = c.into_raw() as usize;
        GRID_NAMES.get_or_init(|| Mutex::new(Vec::new())).lock().unwrap().push(ptr);
        Attr { raw, _keep: None, cb: None }
    }
    pub fn call<F: FnMut(Widget) + 'static>(f: F) -> Attr {
        Attr { raw: FxAttr::none(), _keep: None, cb: Some(Box::new(f)) }
    }
}

pub fn button(attrs: Vec<Attr>) -> Widget { new_widget(0, attrs) }
pub fn label(attrs: Vec<Attr>) -> Widget { new_widget(1, attrs) }
pub fn grid_map(attrs: Vec<Attr>) -> Widget { new_widget(2, attrs) }
pub fn canvas(attrs: Vec<Attr>) -> Widget { new_widget(3, attrs) }
pub fn slider(attrs: Vec<Attr>) -> Widget { new_widget(4, attrs) }
pub fn progress(attrs: Vec<Attr>) -> Widget { new_widget(5, attrs) }
pub fn checkbox(attrs: Vec<Attr>) -> Widget { new_widget(6, attrs) }
pub fn panel(attrs: Vec<Attr>) -> Widget { new_widget(7, attrs) }
pub fn tab(attrs: Vec<Attr>) -> Widget { new_widget(8, attrs) }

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

pub fn new_widget(kind: i32, attrs: Vec<Attr>) -> Widget {
    let wtype = unsafe { ffi::fxtk_rs_wtype(kind) };
    let mut c_attrs: Vec<FxAttr> = Vec::with_capacity(attrs.len() + 1);
    let mut keep_alive: Vec<CString> = Vec::new();
    let mut last_cb: Option<Box<dyn FnMut(Widget)>> = None;
    for mut a in attrs {
        if let Some(c) = a._keep.take() { keep_alive.push(c); }
        if let Some(cb) = a.cb.take() { last_cb = Some(cb); }
        else { c_attrs.push(a.raw); }
    }
    c_attrs.push(FxAttr::none());
    let w = Widget(unsafe { ffi::fx_widget_new_impl(wtype, c_attrs.as_mut_ptr()) });
    drop(keep_alive);   /* C 的 title/name 已拷入控件内部数组后才释放临时字符串 */
    if !w.0.is_null() {
        if let Some(cb) = last_cb { w.on_click_box(cb); }
    }
    w
}

impl Widget {
    #[cfg(test)]
    fn set_cb_panic_test(self) {
        self.on_click(|_| panic!("intentional panic inside callback must be caught"));
        cb_trampoline(self.0, std::ptr::null_mut());
        self.on_click(|_| {});
        cb_trampoline(self.0, std::ptr::null_mut());
    }
    fn on_click_box(self, cb: Box<dyn FnMut(Widget)>) {
        CB_MAP.with(|m| { m.borrow_mut().insert(self.0 as usize, cb); });
        unsafe { ffi::fx_set_cb(self.0, Some(cb_trampoline), ptr::null_mut()) };
    }
}

/* ---------- 画布立即模式绘图 ---------- */
pub mod draw {
    use super::*;
    pub fn size(w: Widget) -> (i32, i32) {
        let (mut cw, mut ch) = (0, 0);
        unsafe { ffi::fx_canvas_size(w.0, &mut cw, &mut ch) };
        (cw, ch)
    }
    pub fn clear(w: Widget, c: u32) { unsafe { ffi::fx_canvas_clear(w.0, c) } }
    pub fn set_color(c: u32) { unsafe { ffi::fx_set_color(c) } }
    pub fn fill_rect(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_fill_rect(x1, y1, x2, y2) } }
    pub fn draw_rect(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_draw_rect(x1, y1, x2, y2) } }
    pub fn fill_rect_round(x1: i32, y1: i32, x2: i32, y2: i32, r: i32) { unsafe { ffi::fx_fill_rect_round(x1, y1, x2, y2, r) } }
    pub fn circle(cx: i32, cy: i32, r: i32) { unsafe { ffi::fx_draw_circle(cx, cy, r) } }
    pub fn fill_circle(cx: i32, cy: i32, r: i32) { unsafe { ffi::fx_fill_circle(cx, cy, r) } }
    pub fn line(x1: i32, y1: i32, x2: i32, y2: i32) { unsafe { ffi::fx_draw_line(x1, y1, x2, y2) } }
    pub fn gradient_v(x1: i32, y1: i32, x2: i32, y2: i32, c1: u32, c2: u32) {
        unsafe { ffi::fx_fill_rect_gradient(x1, y1, x2, y2, c1, c2, 1) }
    }
    pub fn text(x: i32, y: i32, s: &str, fg: u32, bg: u32) {
        if let Ok(c) = CString::new(s) { unsafe { ffi::fx_draw_text_c(x, y, c.as_ptr(), fg, bg) } }
    }
}

/* ---------- 应用入口与配置 ---------- */
pub struct AppConfig {
    title: String,
    width: i32,
    height: i32,
    init: Option<Box<dyn FnMut()>>,
    frame: Option<Box<dyn FnMut()>>,
    post: Option<Box<dyn FnMut()>>,
}

impl Default for AppConfig {
    fn default() -> Self { Self { title: "fxtk-rs".into(), width: 800, height: 480, init: None, frame: None, post: None } }
}

impl AppConfig {
    pub fn new() -> Self { Self::default() }
    pub fn title(mut self, t: &str) -> Self { self.title = t.to_string(); self }
    pub fn size(mut self, w: i32, h: i32) -> Self { self.width = w; self.height = h; self }
    pub fn on_init<F: FnMut() + 'static>(mut self, f: F) -> Self { self.init = Some(Box::new(f)); self }
    pub fn on_frame<F: FnMut() + 'static>(mut self, f: F) -> Self { self.frame = Some(Box::new(f)); self }

    pub fn after_frame<F: FnMut() + 'static>(mut self, f: F) -> Self { self.post = Some(Box::new(f)); self }

    pub fn run(mut self) {
        if let Ok(c) = CString::new(self.title) { let _ = APP_TITLE.set(c); }
        let _ = APP_SIZE.set((self.width, self.height));
        APP_INIT.with(|s| { *s.borrow_mut() = self.init.take(); });
        APP_FRAME.with(|s| { *s.borrow_mut() = self.frame.take(); });
        APP_POST.with(|s| { *s.borrow_mut() = self.post.take(); });
        unsafe { ffi::fxtk_rs_run() }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn attr_layout_matches_c() {
        assert_eq!(c_attr_layout().0, std::mem::size_of::<FxAttr>());
        assert_eq!(c_attr_layout().1, std::mem::align_of::<FxAttr>() as usize);
        assert_eq!(std::mem::size_of::<FxAttrVal>(), 16);
    }

    #[test]
    fn widget_types_distinct_from_c() {
        let vals: Vec<i32> = (0..12).map(|k| unsafe { ffi::fxtk_rs_wtype(k) }).collect();
        for v in &vals { assert!(*v > 0, "widget type must be non-zero"); }
        let mut dedup = vals.clone();
        dedup.sort(); dedup.dedup();
        assert_eq!(dedup.len(), vals.len(), "widget type codes must be distinct");
    }

    #[test]
    fn headless_widget_title_roundtrip() {
        let w = button(vec![
            attr::pixel("10,10", "100,40"),
            attr::name("rs_btn_test"),
            attr::title("Rust 初始标题"),
        ]);
        assert!(w.is_valid());
        assert_eq!(w.title(), "Rust 初始标题");
        w.set_title("改后的标题");
        assert_eq!(w.title(), "改后的标题");
        assert!(find("rs_btn_test").is_some());
        w.delete();
        assert!(find("rs_btn_test").is_none());
    }

    #[test]
    fn callback_registration_removed_on_delete() {
        let w = label(vec![attr::pixel("0,0", "50,20"), attr::title("x")]);
        let counter = std::rc::Rc::new(std::cell::RefCell::new(0));
        let c2 = counter.clone();
        w.on_click(move |_| { *c2.borrow_mut() += 1; });
        cb_trampoline(w.0, std::ptr::null_mut());
        cb_trampoline(w.0, std::ptr::null_mut());
        assert_eq!(*counter.borrow(), 2, "trampoline must invoke registered closure");
        w.set_cb_panic_test();
        assert_eq!(*counter.borrow(), 2);
        w.delete();
        assert!(!CB_MAP.with(|m| m.borrow().contains_key(&(w.0 as usize))));
    }
}
