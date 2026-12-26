//! SVG 子集的 RAII 封装 (`fx_svg_parse` / `fx_svg_load` / `fx_svg_draw` / `fx_svg_free`)。
//! `Svg` 是独占所有权 (不可 Clone), 离开作用域自动 `fx_svg_free`, 无需手动管理。

use std::ffi::CString;

use crate::ffi::{self, RawSvg};

pub struct Svg {
    ptr: *mut RawSvg,
}

impl Drop for Svg {
    fn drop(&mut self) {
        if !self.ptr.is_null() { unsafe { ffi::fx_svg_free(self.ptr) } }
    }
}

impl Svg {
    /// 解析内存中的 SVG 文本子集; 空指针或分配失败返回 None (非法元素会被跳过并计数)。
    pub fn parse(text: &str) -> Option<Self> {
        let c = CString::new(text).ok()?;
        let p = unsafe { ffi::fx_svg_parse(c.as_ptr()) };
        if p.is_null() { None } else { Some(Self { ptr: p }) }
    }

    /// 从文件加载 SVG; 文件不存在或解析失败返回 None。
    pub fn from_file(path: &str) -> Option<Self> {
        let c = CString::new(path).ok()?;
        let p = unsafe { ffi::fx_svg_load(c.as_ptr()) };
        if p.is_null() { None } else { Some(Self { ptr: p }) }
    }

    /// 在画布回调中绘制 (自动等比缩放并居中到给定矩形)。
    pub fn draw(&self, x: i32, y: i32, w: i32, h: i32) {
        unsafe { ffi::fx_svg_draw(self.ptr, x, y, w, h) }
    }

    /// 被跳过的未支持元素/指令数量。
    pub fn skipped(&self) -> i32 {
        unsafe { ffi::fx_svg_skipped(self.ptr) }
    }
}
