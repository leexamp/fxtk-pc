//! 图片句柄与所有权管理。
//!
//! 生命周期设计:
//! `Image` 内部用 `Rc<ImageInner>` 引用计数, 最后一个引用释放时才调用 `fx_image_free`。
//! 当图片通过 `attr::image(&img)` 或 `Widget::set_image` 挂到控件上时, 框架在 `ATTACH` 表里
//! 为该控件保存一个 `Rc` 引用 —— 因此即使用户先 drop 掉自己的 `Image` 句柄, 只要控件还活着图片就不会释放;
//! 删除控件时(含整棵子树删除)移除对应 `ATTACH` 项, 所有引用归零才安全释放 C 像素缓冲。
//! 这就避免了"提前 free 图片导致控件渲染读到悬垂指针"的经典 C 坑。

use std::cell::RefCell;
use std::collections::HashMap;
use std::ffi::CString;
use std::rc::Rc;

use crate::ffi::{self, RawImage, RawWidget};

pub(crate) struct ImageInner {
    pub ptr: *mut RawImage,
}

impl Drop for ImageInner {
    fn drop(&mut self) {
        if !self.ptr.is_null() {
            unsafe { ffi::fx_image_free(self.ptr) };
        }
    }
}

thread_local! {
    static ATTACH: RefCell<HashMap<usize, Rc<ImageInner>>> = RefCell::new(HashMap::new());
}

pub(crate) fn attach(widget_ptr: *mut RawWidget, inner: &Rc<ImageInner>) {
    if widget_ptr.is_null() { return; }
    ATTACH.with(|m| { m.borrow_mut().insert(widget_ptr as usize, Rc::clone(inner)); });
}

pub(crate) fn remove_attachments(widget_keys: &[usize]) {
    ATTACH.with(|m| {
        let mut mm = m.borrow_mut();
        for k in widget_keys { mm.remove(k); }
    });
}

#[cfg(test)]
pub(crate) fn attached_to(widget_ptr: *mut RawWidget) -> bool {
    ATTACH.with(|m| m.borrow().contains_key(&(widget_ptr as usize)))
}

/// 图片资源句柄。可 Clone (共享同一底层像素), 自动引用计数释放。
#[derive(Clone)]
pub struct Image {
    pub(crate) inner: Rc<ImageInner>,
}

impl Image {
    /// 创建 w×h 空白图片; 尺寸非正或超限返回 None。
    pub fn create(w: i32, h: i32) -> Option<Self> {
        let p = unsafe { ffi::fx_image_create(w, h) };
        if p.is_null() { None } else { Some(Self { inner: Rc::new(ImageInner { ptr: p }) }) }
    }

    /// 从文件解码 PNG/JPEG/BMP/GIF/TGA/PNM 图片 (框架内置 stb 解码器)。
    pub fn from_file(path: &str) -> Option<Self> {
        let c = CString::new(path).ok()?;
        let p = unsafe { ffi::fx_image_load(c.as_ptr()) };
        if p.is_null() { None } else { Some(Self { inner: Rc::new(ImageInner { ptr: p }) }) }
    }

    pub fn width(&self) -> i32 {
        let mut w = 0;
        unsafe { ffi::fxtk_rs_image_size(self.inner.ptr, &mut w, std::ptr::null_mut()) };
        w
    }

    pub fn height(&self) -> i32 {
        let mut h = 0;
        unsafe { ffi::fxtk_rs_image_size(self.inner.ptr, std::ptr::null_mut(), &mut h) };
        h
    }

    pub fn set_px(&self, x: i32, y: i32, c: u32) {
        unsafe { ffi::fx_image_set_px(self.inner.ptr, x, y, c) }
    }

    pub fn get_px(&self, x: i32, y: i32) -> Option<u32> {
        let mut v = 0u32;
        let ok = unsafe { ffi::fxtk_rs_image_get_px(self.inner.ptr, x, y, &mut v) };
        if ok != 0 { Some(v) } else { None }
    }

    /// 用于高级互操作: 返回原始 C `fx_image_t*` 指针 (底层生命周期仍由 Rust `Image` 引用计数管理)。
    pub fn as_ptr(&self) -> *mut RawImage { self.inner.ptr }
}
