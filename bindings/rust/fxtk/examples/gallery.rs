//! 综合组件页签示例 + 自动化交互 smoke:
//!   cargo run --example gallery
//!   FXTK_GALLERY_SHOT=/tmp/gal cargo run --example gallery
//! 第二个环境变量模式下自动: 点击列表第 2 项触发 on_select -> 断言标签 -> 截页0图 -> 切页1 -> 截页1图 -> quit() 干净退出。

use fxtk::{attr, button, canvas, draw, dropdown, grid_map, image_view, label, list, panel, parent, tab, text_nobg, textedit, AppConfig, FlexAlign, FlexDir, FlexJustify, Image, Svg, TabSide, Widget};

thread_local! {
    static PICKED_LIST: std::cell::RefCell<Option<Widget>> = const { std::cell::RefCell::new(None) };
    static MAIN_TAB: std::cell::RefCell<Option<Widget>> = const { std::cell::RefCell::new(None) };
}

fn main() {
    AppConfig::new()
        .title("fxtk-rs gallery")
        .size(1000, 640)
        .on_init(|| {
            fxtk::set_design_pixel(1000, 640);
            fxtk::set_bg(fxtk::rgb(242, 244, 248));

            let t = tab(vec![attr::pixel("10,10", "990,630"), attr::title("组件与布局,图形与图片"), attr::name("gtab"), attr::sidebar(TabSide::Top), attr::color(fxtk::rgb(224, 226, 232))]);
            MAIN_TAB.with(|s| { *s.borrow_mut() = Some(t); });
            parent(Some(t));

            // ---- 第 0 页: 组件与布局 (局部坐标相对 tab 左上角) ----
            let g = grid_map(vec![attr::pixel("16,40", "560,160"), attr::line(2), attr::row(3), attr::name("gg"), attr::dense()]);
            let _ = g;
            let cells = ["A1", "A2", "A3", "B1", "B2", "B3"];
            for (i, txt) in cells.iter().enumerate() {
                button(vec![
                    attr::grid("gg", (i / 3 + 1) as i32, (i % 3 + 1) as i32, (i / 3 + 1) as i32, (i % 3 + 1) as i32),
                    attr::page(0), attr::title(txt),
                    attr::color(fxtk::rgb(33, 150, 243)),
                ]);
            }

            let lst = list("16,180", "280,450");
            for i in 0..8 { lst.list_add(&format!("Rust 列表行 {}", i + 1)); }
            lst.list_add("尾部行");
            label(vec![attr::pixel("16,460", "360,488"), attr::name("list_info"), attr::page(0), attr::title("尚未选择列表项")]);
            lst.on_select(|_w: Widget, idx: i32| {
                if let Some(l) = fxtk::find("list_info") { l.set_title(&format!("List picked idx={}", idx)); }
            });
            PICKED_LIST.with(|s| { *s.borrow_mut() = Some(lst); });

            let dd = dropdown("300,180", "560,214");
            dd.drop_add("甲选项"); dd.drop_add("乙选项"); dd.drop_add("丙选项");
            dd.on_select(|_w: Widget, idx: i32| {
                if let Some(l) = fxtk::find("drop_info") { l.set_title(&format!("Drop picked idx={}", idx)); }
            });
            label(vec![attr::pixel("300,224", "560,250"), attr::name("drop_info"), attr::page(0), attr::title("下拉未选")]);

            textedit(vec![attr::pixel("300,266", "600,300"), attr::name("g_te"), attr::page(0), attr::title("可编辑文本 hello"), attr::maxlen(40)]);
            let ro_state = std::cell::Cell::new(false);
            button(vec![attr::pixel("300,312", "500,346"), attr::page(0), attr::title("切换输入框只读")]).on_click(move |w: Widget| {
                let nv = !ro_state.get();
                ro_state.set(nv);
                if let Some(te) = fxtk::find("g_te") { te.set_readonly(nv); }
                w.set_title(if nv { "输入框只读: 开" } else { "输入框只读: 关" });
            });

            // ---- 第 1 页: 图形与图片 ----
            let svg = Svg::parse(r##"<svg viewBox="0 0 100 100">
                <rect x="10" y="10" width="80" height="80" rx="8" fill="#2196F3" stroke="#0D47A1"/>
                <circle cx="50" cy="50" r="24" fill="#FFC107"/>
                <polygon points="50,25 65,55 35,55" fill="#E53935"/>
            </svg>"##).expect("inline svg parses");
            canvas(vec![
                attr::pixel("16,40", "420,560"), attr::page(1), attr::anim(true),
                attr::call(move |w: Widget| {
                    let (cw, ch) = draw::size(w);
                    draw::clear(w, fxtk::rgb(28, 30, 38));
                    svg.draw(16, 36, cw - 32, ch - 80);
                    draw::text(14, 10, "SVG 子集实时绘制 (Rust RAII Svg)", fxtk::rgb(230, 235, 245), text_nobg());
                }),
            ]);

            // 程序化图片: 彩色棋盘 + 斜纹
            let im = Image::create(64, 64).unwrap();
            for y in 0..64 {
                for x in 0..64 {
                    let c = if ((x / 8 + y / 8) & 1) == 0 { fxtk::rgb(255, 200 - (y as u8), 40) } else { fxtk::rgb(30, 140, (x * 3) as u8) };
                    im.set_px(x, y, c);
                }
            }
            image_view(&im, vec![attr::pixel("440,46", "536,142"), attr::page(1)]);
            let im2 = im.clone();
            canvas(vec![
                attr::pixel("560,40", "950,200"), attr::page(1), attr::anim(true),
                attr::call(move |w: Widget| {
                    let (cw, ch) = draw::size(w);
                    draw::clear(w, fxtk::rgb(230, 234, 240));
                    draw::image(&im2, 10, 10, cw / 2 - 20, ch - 20);
                    draw::text(cw / 2 + 4, 16, "draw::image", fxtk::rgb(30, 30, 30), text_nobg());
                }),
            ]);

            let fp = panel(vec![attr::pixel("440,220", "950,560"), attr::page(1), attr::color(fxtk::rgb(248, 248, 252))]);
            parent(Some(fp));
            for txt in ["Flex 1", "Flex 2", "Flex 3"] {
                button(vec![attr::pixel("0,0", "120,44"), attr::title(txt), attr::color(fxtk::rgb(76, 175, 80))]);
            }
            parent(Some(t));
            fp.flex_simple(FlexDir::Row, 14, 20, FlexJustify::Start, FlexAlign::Center);
            label(vec![attr::pixel("456,512", "936,548"), attr::page(1), attr::title("本排按钮由 fx_flex_apply_simple 弹性排列")]).raise();

            parent(None);
        })
        .after_frame(|| {
            use std::sync::atomic::{AtomicU32, Ordering};
            static N: AtomicU32 = AtomicU32::new(0);
            if let Ok(base) = std::env::var("FXTK_GALLERY_SHOT") {
                let n = N.fetch_add(1, Ordering::Relaxed);
                let lp = PICKED_LIST.with(|s| s.borrow().unwrap());
                let (x1, y1, x2, _y2) = lp.rect();
                if n == 4 {
                    fxtk::touch_press((x1 + x2) / 2, y1 + 33);
                } else if n == 5 {
                    fxtk::touch_release((x1 + x2) / 2, y1 + 33);
                } else if n == 10 {
                    fxtk::request_screenshot();
                } else if n == 11 {
                    let p0 = format!("{}_p0.png", base);
                    let ok = fxtk::screenshot(&p0);
                    let label_txt = fxtk::find("list_info").map(|w| w.title()).unwrap_or_default();
                    println!("[gallery] p0 screenshot ok={} label='{}'", ok, label_txt);
                    if !ok || !label_txt.contains("idx=1") {
                        eprintln!("gallery page0 check failed (ok={}, label={})", ok, label_txt);
                        std::process::exit(5);
                    }
                    if let Some(t) = MAIN_TAB.with(|s| *s.borrow()) { t.set_value(1); }
                } else if n == 15 {
                    fxtk::request_screenshot();
                } else if n == 16 {
                    let p1 = format!("{}_p1.png", base);
                    let ok = fxtk::screenshot(&p1);
                    println!("[gallery] p1 screenshot ok={}", ok);
                    if ok { fxtk::quit(); } else { std::process::exit(6); }
                }
            }
        })
        .run();
}
