//! fxtk 的 Rust 安全封装（对应 C 核心 `fxtk.h` + sokol/OpenGL 单窗口外壳）。
//!
//! 模块划分:
//! - [`attr`] — 属性构造（`pixel`/`percent`、类型化 `pixel_xy`/`pct_xy`、五参数 `grid`、闭包 `call` 等）
//! - [`widget`] — 类型化 `WidgetKind`、`Widget` 句柄、全部控件构造函数、`find`/`parent`/`focus`/`touch_state`
//! - [`image`] — 引用计数 + 挂载追踪的图片句柄 `Image`（控件活着时图片不会被提前释放）
//! - [`svg`] — 独占 RAII 的 `Svg` 句柄（drop 自动 `fx_svg_free`）
//! - [`draw`] — 画布回调内的完整立即模式绘图封装
//! - [`win`] — 桌面窗口管理封装（`fx_win_*`）

use std::cell::RefCell;
use std::ffi::{c_int, CString};
use std::sync::OnceLock;

mod cb;
mod ffi;
pub mod attr;
pub mod draw;
pub mod image;
pub mod svg;
pub mod widget;
pub mod win;

pub use attr::TabSide;
pub use ffi::{FxAttr, FxAttrVal, FxGridVal};
pub use image::Image;
pub use svg::Svg;
pub use widget::{
    button, canvas, checkbox, dropdown, find, focus, grid_map, image_view, label, list, new_widget,
    panel, parent, pressed, progress, scroll_view, slider, tab, textedit, touch_state, FlexAlign,
    FlexDir, FlexJustify, Widget, WidgetKind,
};

/* ---------- 应用级入口与全局状态 ---------- */
thread_local! {
    static APP_INIT: RefCell<Option<Box<dyn FnMut()>>> = const { RefCell::new(None) };
    static APP_FRAME: RefCell<Option<Box<dyn FnMut()>>> = const { RefCell::new(None) };
    static APP_POST: RefCell<Option<Box<dyn FnMut()>>> = const { RefCell::new(None) };
}
static APP_TITLE: OnceLock<CString> = OnceLock::new();
static APP_SIZE: OnceLock<(i32, i32)> = OnceLock::new();

#[no_mangle]
pub extern "C" fn fxtk_app_init() {
    APP_INIT.with(|slot| {
        if let Some(mut f) = slot.borrow_mut().take() {
            let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(&mut f));
        }
    });
}

#[no_mangle]
pub extern "C" fn fxtk_app_frame() {
    APP_FRAME.with(|slot| {
        let mut opt = slot.borrow_mut().take();
        if let Some(mut f) = opt.take() {
            let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(&mut f));
            *slot.borrow_mut() = Some(f);
        }
    });
}

#[no_mangle]
pub extern "C" fn fxtk_rs_post_frame() {
    APP_POST.with(|slot| {
        let mut opt = slot.borrow_mut().take();
        if let Some(mut f) = opt.take() {
            let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(&mut f));
            *slot.borrow_mut() = Some(f);
        }
    });
}

#[no_mangle]
pub extern "C" fn fxtk_rs_title() -> *const std::ffi::c_char {
    APP_TITLE.get().map(|c| c.as_ptr()).unwrap_or(std::ptr::null())
}

#[no_mangle]
/// # Safety
/// 仅供 C 外壳传入可写的 `int*` 指针调用；Rust 代码请使用 [`design_pixel`]。
pub unsafe extern "C" fn fxtk_rs_size(w: *mut c_int, h: *mut c_int) {
    let (sw, sh) = APP_SIZE.get().copied().unwrap_or((800, 480));
    unsafe {
        if !w.is_null() { *w = sw; }
        if !h.is_null() { *h = sh; }
    }
}

pub fn rgb(r: u8, g: u8, b: u8) -> u32 { ((r as u32) << 16) | ((g as u32) << 8) | (b as u32) }
pub fn text_nobg() -> u32 { unsafe { ffi::fxtk_rs_text_nobg() } }
pub fn c_attr_layout() -> (usize, usize) {
    (unsafe { ffi::fxtk_rs_sizeof_attr() } as usize, unsafe { ffi::fxtk_rs_alignof_attr() } as usize)
}
pub fn set_design_pixel(w: i32, h: i32) { unsafe { ffi::fx_set_design_pixel(w, h) } }
pub fn design_pixel() -> (i32, i32) {
    let (mut w, mut h) = (0, 0);
    unsafe { ffi::fx_get_design_pixel(&mut w, &mut h) };
    (w, h)
}
pub fn set_bg(c: u32) { unsafe { ffi::fx_set_bg(c) } }
pub fn set_animation(on: bool) { unsafe { ffi::fx_animation(on as c_int) } }
pub fn set_aa(level: i32) { unsafe { ffi::fx_set_aa(level) } }
pub fn request_screenshot() { unsafe { ffi::fxtk_sokol_request_shot() } }
pub fn screenshot(path: &str) -> bool {
    CString::new(path).map(|c| unsafe { ffi::fx_screenshot(c.as_ptr()) != 0 }).unwrap_or(false)
}
pub fn quit() { unsafe { ffi::sapp_request_quit() } }
pub fn frame_count() -> u64 { unsafe { ffi::sapp_frame_count() } }
pub fn touch_press(x: i32, y: i32) { unsafe { ffi::fx_touch_press(x, y) } }
pub fn touch_release(x: i32, y: i32) { unsafe { ffi::fx_touch_release(x, y) } }

/// 应用配置 builder。每个进程一次窗口应用调用 `run()` 进入主循环。
pub struct AppConfig {
    title: String,
    width: i32,
    height: i32,
    init: Option<Box<dyn FnMut()>>,
    frame: Option<Box<dyn FnMut()>>,
    post: Option<Box<dyn FnMut()>>,
}

impl Default for AppConfig {
    fn default() -> Self {
        Self { title: "fxtk-rs".into(), width: 800, height: 480, init: None, frame: None, post: None }
    }
}

impl AppConfig {
    pub fn new() -> Self { Self::default() }
    pub fn title(mut self, t: &str) -> Self { self.title = t.to_string(); self }
    pub fn size(mut self, w: i32, h: i32) -> Self { self.width = w; self.height = h; self }
    pub fn on_init<F: FnMut() + 'static>(mut self, f: F) -> Self { self.init = Some(Box::new(f)); self }
    /// 每帧 `fx_poll()` 之后、渲染提交之前的回调 (适合做 UI 状态修改)。
    pub fn on_frame<F: FnMut() + 'static>(mut self, f: F) -> Self { self.frame = Some(Box::new(f)); self }
    /// 每帧渲染提交之后的回调 (适合做截图回读或异步收尾)。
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
    use std::cell::Cell;
    use std::ffi::{c_char, CStr};
    use std::rc::Rc;
    use std::sync::Mutex;

    extern "C" {
        fn fxtk_rs_grid_name(w: *const ffi::RawWidget) -> *const c_char;
    }

    // C 控件池是全局单线程结构: 所有碰池的测试共享同一把互斥锁串行执行 (兼容 cargo 默认多线程测试)。
    static TEST_LOCK: Mutex<()> = Mutex::new(());
    fn lock_pool() -> std::sync::MutexGuard<'static, ()> {
        TEST_LOCK.lock().unwrap_or_else(|e| e.into_inner())
    }

    #[test]
    fn attr_abi_and_typed_coords_match_c() {
        assert_eq!(c_attr_layout().0, std::mem::size_of::<FxAttr>());
        assert_eq!(c_attr_layout().1, std::mem::align_of::<FxAttr>());
        assert_eq!(std::mem::size_of::<FxAttrVal>(), 16);

        let a1 = attr::pixel("10,20", "110,60");
        let a2 = attr::pixel_xy(10, 20, 110, 60);
        assert_eq!(a1.raw.tag, a2.raw.tag);
        assert_eq!(unsafe { a1.raw.val.rect }, unsafe { a2.raw.val.rect });

        let p1 = attr::percent("0.1234,0.2", "0.25,0.9");
        let p2 = attr::pct_xy(0.1234, 0.2, 0.25, 0.9);
        assert_eq!(p1.raw.tag, p2.raw.tag);
        assert_eq!(unsafe { p1.raw.val.pct }, unsafe { p2.raw.val.pct });
        assert_eq!(unsafe { attr::pct_xy(-5.0, 0.0, 5.0, 1.0).raw.val.pct }, [-1000, 0, 1000, 1000]);
    }

    #[test]
    fn all_widget_constructors_work_headless() {
        let _g = lock_pool();
        let img = Image::create(16, 16).unwrap();
        let ws = vec![
            button(vec![attr::pixel_xy(1, 1, 50, 30), attr::title("B")]),
            label(vec![attr::title("L")]),
            textedit(vec![attr::title("初始文本"), attr::maxlen(32)]),
            slider(vec![attr::value(30)]),
            checkbox(vec![attr::value(1)]),
            progress(vec![attr::value(40)]),
            canvas(vec![attr::anim(false)]),
            panel(vec![]),
            tab(vec![attr::title("A,B")]),
            scroll_view(vec![]),
            image_view(&img, vec![]),
            list("1,1", "100,100"),
            dropdown("1,1", "100,24"),
        ];
        for w in &ws {
            assert!(w.is_valid() && w.is_alive(), "widget must be created alive");
        }
        assert_eq!(ws[2].text(), "初始文本", "textedit initial text comes from title()");
        for w in ws { w.delete(); }
    }

    #[test]
    fn temporary_strings_and_grid_names_survive_scope() {
        let _g = lock_pool();
        let attrs = {
            let dyn_title = format!("动态标题 {}", 42);
            let dyn_name = format!("dyn_btn_{}", 7);
            let dyn_grid = format!("grid_{}", 3);
            vec![attr::pixel_xy(0, 0, 40, 20), attr::title(dyn_title.as_str()), attr::name(dyn_name.as_str()), attr::grid(&dyn_grid, 1, 1, 1, 1)]
        };
        let w = button(attrs);
        assert_eq!(w.title(), "动态标题 42", "title must survive source String drop");
        unsafe {
            let gp = fxtk_rs_grid_name(w.0);
            assert!(!gp.is_null());
            assert_eq!(CStr::from_ptr(gp).to_string_lossy(), "grid_3", "grid name must be pinned");
        }
        w.delete();
    }

    #[test]
    fn click_trampoline_reentrant_replace_and_panic_safe() {
        let _g = lock_pool();
        let w = button(vec![]);
        let a_calls = Rc::new(Cell::new(0));
        let b_calls = Rc::new(Cell::new(0));
        let ac = Rc::clone(&a_calls);
        let bc = Rc::clone(&b_calls);
        w.on_click(move |target| {
            ac.set(ac.get() + 1);
            if ac.get() == 1 {
                let bc_inner = Rc::clone(&bc);
                target.on_click(move |_| { bc_inner.set(bc_inner.get() + 1); });
            }
        });
        cb::click_tramp(w.0, std::ptr::null_mut());
        cb::click_tramp(w.0, std::ptr::null_mut());
        assert_eq!(a_calls.get(), 1, "replaced callback must not overwrite the new closure");
        assert_eq!(b_calls.get(), 1);

        let p_calls = Rc::new(Cell::new(0));
        let pc = Rc::clone(&p_calls);
        w.on_click(move |_| {
            let n = pc.get() + 1;
            pc.set(n);
            if n == 1 { panic!("intentional panic inside Rust callback for FFI boundary test"); }
        });
        cb::click_tramp(w.0, std::ptr::null_mut()); // panic 被截住, 测试线程不退出
        assert!(cb::has_click_entry(w.0), "closure must stay registered after panic");
        cb::click_tramp(w.0, std::ptr::null_mut()); // 还能继续触发第二次
        assert_eq!(p_calls.get(), 2);
        w.delete();
        assert!(!cb::has_click_entry(w.0));
    }

    #[test]
    fn list_select_trampoline_delivers_index() {
        let _g = lock_pool();
        let lst = list("10,10", "100,100");
        lst.list_add("甲");
        lst.list_add("乙");
        let seen = Rc::new(RefCell::new(Vec::new()));
        let s2 = Rc::clone(&seen);
        lst.on_select(move |_w, idx| { s2.borrow_mut().push(idx); });
        cb::select_tramp(lst.0, std::ptr::null_mut());
        cb::select_tramp(lst.0, 2usize as *mut std::ffi::c_void);
        assert_eq!(&*seen.borrow(), &[0, 2]);
        lst.delete();
        assert!(!cb::has_select_entry(lst.0));
    }

    #[test]
    fn subtree_delete_cleans_descendants_and_keeps_shared_image_alive() {
        let _g = lock_pool();
        let img = Image::create(8, 8).unwrap();
        img.set_px(2, 3, 0x123456);
        let keep_handle = img.clone();

        let parent_p = panel(vec![]);
        parent(Some(parent_p));
        let child_b = button(vec![attr::title("child")]);
        child_b.on_click(|_| {});
        let child_img = image_view(&img, vec![]);
        parent(None);

        assert!(cb::has_click_entry(child_b.0));
        assert!(image::attached_to(child_img.0));

        parent_p.delete();
        assert!(!child_b.is_alive() && !child_img.is_alive(), "subtree widgets deleted");
        assert!(!cb::has_click_entry(child_b.0), "child closure removed with subtree delete");
        assert!(!image::attached_to(child_img.0), "child attachment removed");

        // 用户仍持有克隆句柄: 像素未被释放, 可以正常读写
        assert_eq!(keep_handle.get_px(2, 3), Some(0x123456));
        keep_handle.set_px(2, 3, 0xABCDEF);
        assert_eq!(keep_handle.get_px(2, 3), Some(0xABCDEF));
        drop(keep_handle);
        drop(img);
    }

    #[test]
    fn stale_callback_guard_blocks_external_c_delete() {
        let _g = lock_pool();
        let w = button(vec![]);
        let hits = Rc::new(Cell::new(0));
        let h2 = Rc::clone(&hits);
        w.on_click(move |_| { h2.set(h2.get() + 1); });

        // 绕过 Rust 直接调 C 删除 (模拟外部 C 路径删除), 注册表里暂时还留着闭包
        let mut arr = [unsafe { ffi::fx_wptr(w.0) }, FxAttr::none()];
        unsafe { ffi::fx_delete_impl(arr.as_mut_ptr()) };
        assert!(cb::has_click_entry(w.0), "precondition: stale entry exists before guard runs");

        cb::click_tramp(w.0, std::ptr::null_mut());
        assert_eq!(hits.get(), 0, "closure of dead widget must never fire");
        assert!(!cb::has_click_entry(w.0), "stale entry must be purged");

        // 触发池槽复用后: 其它新按钮绝不受影响
        let b1 = button(vec![]);
        let b2 = button(vec![]);
        cb::click_tramp(b1.0, std::ptr::null_mut());
        cb::click_tramp(b2.0, std::ptr::null_mut());
        assert_eq!(hits.get(), 0);
        b1.delete(); b2.delete();
    }

    #[test]
    fn image_pixel_clone_and_bounds() {
        let _g = lock_pool();
        let im = Image::create(8, 8).unwrap();
        im.set_px(3, 4, 0xAABBCC);
        assert_eq!(im.get_px(3, 4), Some(0xAABBCC));
        assert_eq!(im.get_px(-1, 0), None);
        assert_eq!(im.get_px(99, 99), None);
        assert_eq!((im.width(), im.height()), (8, 8));
        let c = im.clone();
        c.set_px(3, 4, 0x010203);
        assert_eq!(im.get_px(3, 4), Some(0x010203), "cloned handle shares underlying pixels");
        assert!(Image::create(0, 10).is_none());
    }

    #[test]
    fn svg_raii_parse_and_drop() {
        let _g = lock_pool();
        let s = Svg::parse("<svg viewBox=\"0 0 10 10\"><rect x=\"0\" y=\"0\" width=\"5\" height=\"5\"/><unsupported_el/></svg>").unwrap();
        assert!(s.skipped() >= 1, "unknown SVG element must be counted in skipped()");
        s.draw(0, 0, 40, 40);
        assert!(Svg::parse("bad\0svg").is_none());
    }

    #[test]
    fn flex_row_nonoverlap_and_parent_delete() {
        let _g = lock_pool();
        let cont = panel(vec![]);
        parent(Some(cont));
        let a = button(vec![]);
        let b = button(vec![]);
        let c = button(vec![]);
        parent(None);
        for w in [a, b, c] { w.set_rect(0, 0, 49, 19); }
        cont.flex_simple(FlexDir::Row, 10, 4, FlexJustify::Start, FlexAlign::Start);
        let mut rs = vec![a.rect(), b.rect(), c.rect()];
        rs.sort_by_key(|r| r.0);
        for pair in rs.windows(2) {
            assert!(pair[1].0 - pair[0].2 >= 10, "flex items must keep requested gap without overlap: {:?}", rs);
            assert_eq!(pair[0].2 - pair[0].0 + 1, 50, "flex item base width preserved");
        }
        cont.delete();
        assert!(!a.is_alive() && !b.is_alive() && !c.is_alive());
    }

    #[test]
    fn find_rect_and_focus_helpers() {
        let _g = lock_pool();
        let b = button(vec![attr::name("rs_named_x"), attr::title("t")]);
        b.set_rect(11, 12, 60, 42);
        assert_eq!(b.rect(), (11, 12, 60, 42));
        assert_eq!(find("rs_named_x"), Some(b));
        b.delete();
        assert_eq!(find("rs_named_x"), None);
    }
}
