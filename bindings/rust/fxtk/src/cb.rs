//! 回调闭包注册表与 FFI trampoline。
//!
//! 安全要点:
//! - 每个注册项带单调递增 gen 代号; trampoline 先把条目移出再执行闭包, 避免 RefCell 重入借用冲突;
//! - 闭包执行期间若调用了 `w.on_click(new_f)` 或 `w.delete()`, 回填时不会覆盖新闭包也不会复活旧闭包
//!   (用 map 是否已有新条目 + C 侧 `fxtk_rs_widget_alive` 判活双重检查);
//! - C 侧外部直接删控件绕过了 Rust 清理时, 下次触发会因判活失败而清掉残留条目且不调用旧闭包;
//! - 闭包 panic 由 `catch_unwind` 截住, 不跨 FFI 边界展开, 且闭包本身仍保留可继续触发。

use std::cell::RefCell;
use std::collections::HashMap;
use std::ffi::c_void;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;
use std::sync::atomic::{AtomicU64, Ordering};

use crate::ffi::{self, RawWidget};
use crate::widget::Widget;

type ClickBox = Box<dyn FnMut(Widget)>;
type SelectBox = Box<dyn FnMut(Widget, i32)>;

thread_local! {
    static CLICKS: RefCell<HashMap<usize, (u64, ClickBox)>> = RefCell::new(HashMap::new());
    static SELECTS: RefCell<HashMap<usize, (u64, SelectBox)>> = RefCell::new(HashMap::new());
}
static NEXT_GEN: AtomicU64 = AtomicU64::new(1);

fn next_gen() -> u64 { NEXT_GEN.fetch_add(1, Ordering::Relaxed) }

pub(crate) fn widget_is_alive(p: *mut RawWidget) -> bool {
    !p.is_null() && unsafe { ffi::fxtk_rs_widget_alive(p) != 0 }
}

pub(crate) fn bind_click(w: Widget, f: ClickBox) {
    if !w.is_valid() { return; }
    let key = w.0 as usize;
    CLICKS.with(|m| { m.borrow_mut().insert(key, (next_gen(), f)); });
    unsafe { ffi::fx_set_cb(w.0, Some(click_tramp), ptr::null_mut()) };
}

pub(crate) fn bind_select(w: Widget, f: SelectBox) {
    if !w.is_valid() { return; }
    let key = w.0 as usize;
    SELECTS.with(|m| { m.borrow_mut().insert(key, (next_gen(), f)); });
    unsafe { ffi::fx_list_set_cb(w.0, Some(select_tramp)) };
}

pub(crate) fn remove_widget_ptrs(ptrs: &[usize]) {
    CLICKS.with(|m| {
        let mut mm = m.borrow_mut();
        for k in ptrs { mm.remove(k); }
    });
    SELECTS.with(|m| {
        let mut mm = m.borrow_mut();
        for k in ptrs { mm.remove(k); }
    });
}

pub(crate) extern "C" fn click_tramp(w: *mut RawWidget, _ud: *mut c_void) {
    let key = w as usize;
    if !widget_is_alive(w) {
        remove_widget_ptrs(&[key]);
        return;
    }
    let removed = CLICKS.with(|m| m.borrow_mut().remove(&key));
    if let Some((_g, mut f)) = removed {
        let _ = catch_unwind(AssertUnwindSafe(|| f(Widget(w))));
        if widget_is_alive(w) {
            CLICKS.with(|m| { m.borrow_mut().entry(key).or_insert((next_gen(), f)); });
        }
    }
}

pub(crate) extern "C" fn select_tramp(w: *mut RawWidget, ud: *mut c_void) {
    let key = w as usize;
    let idx = ud as isize as i32;
    if !widget_is_alive(w) {
        remove_widget_ptrs(&[key]);
        return;
    }
    let removed = SELECTS.with(|m| m.borrow_mut().remove(&key));
    if let Some((_g, mut f)) = removed {
        let _ = catch_unwind(AssertUnwindSafe(|| f(Widget(w), idx)));
        if widget_is_alive(w) {
            SELECTS.with(|m| { m.borrow_mut().entry(key).or_insert((next_gen(), f)); });
        }
    }
}

#[cfg(test)]
pub(crate) fn has_click_entry(p: *mut RawWidget) -> bool {
    CLICKS.with(|m| m.borrow().contains_key(&(p as usize)))
}

#[cfg(test)]
pub(crate) fn has_select_entry(p: *mut RawWidget) -> bool {
    SELECTS.with(|m| m.borrow().contains_key(&(p as usize)))
}
