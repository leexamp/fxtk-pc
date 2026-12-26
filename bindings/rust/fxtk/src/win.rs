//! 桌面窗口管理封装 (`fxtk_window.c` 的 `fx_win_*` + 窗口标题)。

use std::ffi::CString;

use crate::ffi;

pub fn available() -> bool { unsafe { ffi::fx_win_available() != 0 } }
pub fn set_borderless(on: bool) -> bool { unsafe { ffi::fx_win_set_borderless(on as i32) != 0 } }
pub fn borderless() -> bool { unsafe { ffi::fx_win_get_borderless() != 0 } }
pub fn set_always_on_top(on: bool) -> bool { unsafe { ffi::fx_win_set_always_on_top(on as i32) != 0 } }
pub fn always_on_top() -> bool { unsafe { ffi::fx_win_get_always_on_top() != 0 } }
/// 回查实际是否有系统标题栏装饰: Some(true) 有装饰 / Some(false) 无装饰 / None 无法回查。
pub fn decorated() -> Option<bool> {
    let v = unsafe { ffi::fx_win_get_decorated() };
    if v < 0 { None } else { Some(v != 0) }
}
pub fn move_to(x: i32, y: i32) -> bool { unsafe { ffi::fx_win_move(x, y) != 0 } }
pub fn pos() -> Option<(i32, i32)> {
    let (mut x, mut y) = (0, 0);
    let ok = unsafe { ffi::fx_win_get_pos(&mut x, &mut y) };
    if ok != 0 { Some((x, y)) } else { None }
}
pub fn center() -> bool { unsafe { ffi::fx_win_center() != 0 } }
pub fn drag_begin() { unsafe { ffi::fx_win_drag_begin() } }
pub fn set_title(title: &str) {
    if let Ok(c) = CString::new(title) { unsafe { ffi::fx_set_window_title(c.as_ptr()) } }
}
