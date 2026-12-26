//! 属性构造器。属性应用顺序从左到右, 同名后者覆盖前者 (与 C 端 `fx_widget_new_impl` 一致)。

use std::ffi::CString;
use std::rc::Rc;
use std::sync::{Mutex, OnceLock};

use crate::ffi::{self, FxAttr};
use crate::image::{Image, ImageInner};
use crate::widget::Widget;

pub struct Attr {
    pub(crate) raw: FxAttr,
    pub(crate) keep: Vec<CString>,
    pub(crate) cb: Option<Box<dyn FnMut(Widget)>>,
    pub(crate) img: Option<Rc<ImageInner>>,
}

fn simple(raw: FxAttr) -> Attr {
    Attr { raw, keep: Vec::new(), cb: None, img: None }
}

fn cstr_attr(f: impl FnOnce(*const std::ffi::c_char) -> FxAttr, s: &str) -> Attr {
    let c = CString::new(s).expect("fxtk attribute string contains interior NUL");
    let raw = f(c.as_ptr());
    Attr { raw, keep: vec![c], cb: None, img: None }
}

fn i16c(v: i32) -> i16 { v.clamp(-32768, 32767) as i16 }

fn pct_q(mut v: f32) -> i16 {
    if v.is_nan() { v = 0.0; }
    v = v.clamp(-1.0, 1.0);
    (v * 1000.0) as i16
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum TabSide {
    Top = 0,
    Left = 1,
    Right = 2,
    Bottom = 3,
}

/// `grid` 名称在 C 控件里按裸指针长期保存, 必须把 CString 钉住到比控件生命周期更长。
fn pin_cstr(c: CString) -> *const std::ffi::c_char {
    static PINS: OnceLock<Mutex<Vec<usize>>> = OnceLock::new();
    let ptr = c.into_raw();
    PINS.get_or_init(|| Mutex::new(Vec::new())).lock().unwrap().push(ptr as usize);
    ptr as *const std::ffi::c_char
}

pub fn pixel(x1y1: &str, x2y2: &str) -> Attr {
    let a = CString::new(x1y1).expect("NUL in pixel");
    let b = CString::new(x2y2).expect("NUL in pixel");
    simple(unsafe { ffi::pixel(a.as_ptr(), b.as_ptr()) })
}

/// 类型化整数坐标: 不需要写字符串, 越界自动夹到 int16 设计坐标域。
pub fn pixel_xy(x1: i32, y1: i32, x2: i32, y2: i32) -> Attr {
    let tag = unsafe { ffi::fxtk_rs_attr_tag(0) };
    simple(FxAttr { tag, val: ffi::FxAttrVal { rect: [i16c(x1), i16c(y1), i16c(x2), i16c(y2)] } })
}

pub fn percent(x1y1: &str, x2y2: &str) -> Attr {
    let a = CString::new(x1y1).expect("NUL in percent");
    let b = CString::new(x2y2).expect("NUL in percent");
    simple(unsafe { ffi::percent(a.as_ptr(), b.as_ptr()) })
}

/// 类型化比例坐标: 参数为 0.0–1.0 浮点比例 (相对父矩形)。
pub fn pct_xy(x1: f32, y1: f32, x2: f32, y2: f32) -> Attr {
    let tag = unsafe { ffi::fxtk_rs_attr_tag(1) };
    simple(FxAttr { tag, val: ffi::FxAttrVal { pct: [pct_q(x1), pct_q(y1), pct_q(x2), pct_q(y2)] } })
}

/// 五参数网格切片 (1-based 闭区间行列号)。不支持 C 的单参数 `grid("g")` 形式(0 下标会退化)。
pub fn grid(name: &str, r1: i32, c1: i32, r2: i32, c2: i32) -> Attr {
    let c = CString::new(name).expect("NUL in grid name");
    let ptr = pin_cstr(c);
    // 用钉住后的稳定指针调 C grid5, 使 union 里的指针与全局持有的是同一份缓冲
    simple(unsafe { ffi::grid5(ptr, r1, c1, r2, c2) })
}

pub fn title(s: &str) -> Attr { cstr_attr(|p| unsafe { ffi::c_title(p) }, s) }
pub fn text(s: &str) -> Attr { title(s) }
pub fn name(s: &str) -> Attr { cstr_attr(|p| unsafe { ffi::c_name(p) }, s) }
pub fn color(c: u32) -> Attr { simple(unsafe { ffi::color(c) }) }
pub fn fgcolor(c: u32) -> Attr { simple(unsafe { ffi::fgcolor(c) }) }
pub fn value(n: i32) -> Attr { simple(unsafe { ffi::value(n) }) }
pub fn page(n: i32) -> Attr { simple(unsafe { ffi::page(n) }) }
pub fn line(n: i32) -> Attr { simple(unsafe { ffi::line(n) }) }
pub fn row(n: i32) -> Attr { simple(unsafe { ffi::row(n) }) }
pub fn anim(on: bool) -> Attr { simple(unsafe { ffi::anim(on as i32) }) }
pub fn border(n: i32) -> Attr { simple(unsafe { ffi::border(n) }) }
pub fn radius(n: i32) -> Attr { simple(unsafe { ffi::radius(n) }) }
pub fn dense() -> Attr { simple(unsafe { ffi::dense() }) }
pub fn maxlen(n: i32) -> Attr { simple(unsafe { ffi::maxlen(n) }) }
pub fn sidebar(side: TabSide) -> Attr { simple(unsafe { ffi::sidebar(side as i32) }) }

pub fn image(img: &Image) -> Attr {
    let raw = unsafe { ffi::image(img.as_ptr()) };
    Attr { raw, keep: Vec::new(), cb: None, img: Some(Rc::clone(&img.inner)) }
}

pub fn call<F: FnMut(Widget) + 'static>(f: F) -> Attr {
    Attr { raw: FxAttr::none(), keep: Vec::new(), cb: Some(Box::new(f)), img: None }
}
