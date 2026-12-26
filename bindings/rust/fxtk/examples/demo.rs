//! fxtk Rust 绑定示例:
//!   cargo run --example demo
//! 无人值守点击+截图验证:
//!   FXTK_RUST_SHOT=/tmp/rust_demo.png cargo run --example demo

use fxtk::{attr, button, canvas, checkbox, draw, dropdown, label, panel, progress, slider, text_nobg, AppConfig, Widget};

fn next_phase() -> f32 {
    thread_local! { static P: std::cell::Cell<f32> = const { std::cell::Cell::new(0.0) }; }
    P.with(|c| { let v = c.get() + 0.04; c.set(v); v })
}

fn main() {
    AppConfig::new()
        .title("fxtk Rust demo")
        .size(800, 480)
        .on_init(|| {
            fxtk::set_design_pixel(800, 480);
            fxtk::set_bg(fxtk::rgb(242, 244, 248));

            label(vec![
                attr::pixel("24,20", "500,56"),
                attr::title("fxtk · Rust 安全绑定示例"),
                attr::fgcolor(fxtk::rgb(30, 30, 40)),
            ]);
            label(vec![
                attr::pixel("24,64", "400,96"),
                attr::name("info"),
                attr::title("点击按钮或拖动滑条试试"),
            ]);

            let counter = std::cell::Cell::new(0);
            button(vec![
                attr::pixel("24,112", "220,160"),
                attr::name("inc"),
                attr::title("点我 +1"),
                attr::color(fxtk::rgb(33, 150, 243)),
                attr::call(move |w: Widget| {
                    counter.set(counter.get() + 1);
                    w.set_title(&format!("点了 {} 次", counter.get()));
                    if let Some(t) = fxtk::find("info") {
                        t.set_title(&format!("已点击 {} 次", counter.get()));
                    }
                }),
            ]);

            slider(vec![
                attr::pixel("24,180", "380,200"),
                attr::name("vol"),
                attr::value(45),
                attr::call(|w: Widget| {
                    if let Some(p) = fxtk::find("prog") { p.set_value(w.value()); }
                    if let Some(t) = fxtk::find("vol_lbl") { t.set_title(&format!("滑条值 = {}", w.value())); }
                }),
            ]);
            label(vec![attr::pixel("24,206", "260,230"), attr::name("vol_lbl"), attr::title("滑条值 = 45")]);
            progress(vec![attr::pixel("24,236", "380,256"), attr::name("prog"), attr::value(45)]);

            checkbox(vec![
                attr::pixel("24,272", "220,300"),
                attr::title("勾选开关"),
                attr::value(1),
                attr::call(|w: Widget| {
                    if let Some(t) = fxtk::find("info") { t.set_title(&format!("复选框状态 = {}", w.value())); }
                }),
            ]);

            panel(vec![attr::pixel("24,320", "390,456"), attr::color(fxtk::rgb(250, 250, 252)), attr::border(1)]);
            label(vec![attr::pixel("36,332", "370,358"), attr::title("下拉选择 (Rust 安全包装)")]).raise();
            let dd = dropdown("36,366", "300,396");
            dd.drop_add("Rust 选项 A");
            dd.drop_add("Rust 选项 B");
            dd.drop_add("Rust 选项 C");
            dd.raise();
            dd.on_select(|w: Widget, idx: i32| {
                if let Some(t) = fxtk::find("vol_lbl") {
                    t.set_title(&format!("下拉选中 idx={} (sel={})", idx, w.list_sel()));
                }
            });

            canvas(vec![
                attr::pixel("420,64", "776,280"),
                attr::anim(true),
                attr::call(move |w: Widget| {
                    let (cw, ch) = draw::size(w);
                    draw::clear(w, fxtk::rgb(24, 28, 38));
                    draw::set_color(fxtk::rgb(33, 150, 243));
                    let p = next_phase();
                    let cx = cw / 2 + ((p * 1.3).sin() * 60.0) as i32;
                    draw::fill_circle(cx, ch / 2, 28);
                    draw::set_color(fxtk::rgb(255, 180, 40));
                    draw::circle(cx, ch / 2, 30);
                    draw::gradient_v(16, ch - 44, cw - 16, ch - 14, fxtk::rgb(244, 67, 54), fxtk::rgb(255, 200, 0));
                    draw::text(12, 10, "Rust canvas 实时绘制", fxtk::rgb(230, 235, 245), text_nobg());
                }),
            ]);
        })
        .after_frame(|| {
            use std::sync::atomic::{AtomicU32, Ordering};
            static N: AtomicU32 = AtomicU32::new(0);
            if let Ok(path) = std::env::var("FXTK_RUST_SHOT") {
                let n = N.fetch_add(1, Ordering::Relaxed);
                if n == 5 {
                    fxtk::touch_press(120, 136);
                } else if n == 6 {
                    fxtk::touch_release(120, 136);
                } else if n == 12 {
                    fxtk::request_screenshot();
                } else if n >= 13 {
                    let ok = fxtk::screenshot(&path);
                    println!("[rust-demo] screenshot {} -> ok={}", path, ok);
                    std::process::exit(if ok { 0 } else { 3 });
                }
            }
        })
        .run();
}
