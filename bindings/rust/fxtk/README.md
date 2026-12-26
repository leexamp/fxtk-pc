# fxtk Rust 绑定 (`bindings/rust/fxtk`)

`fxtk` C 框架的安全 Rust 封装，**零 crates.io 依赖**（`build.rs` 只用标准库调用系统 `cc` 和 `ar`），离线即可构建。
C 侧 `main()` 由 `build.rs` 的 `SOKOL_NO_ENTRY` 关闭，程序入口完全来自 Rust `main()`。

## 快速上手

```rust
use fxtk::{attr, button, label, AppConfig};

fn main() {
    AppConfig::new()
        .title("My Rust App")
        .size(800, 480)
        .on_init(|| {
            label(vec![attr::pixel("16,12", "300,36"), attr::title("你好 Rust")]);
            button(vec![
                attr::pixel("16,52", "160,92"),
                attr::title("点我"),
                attr::call(|w| w.set_title("已点击")),
            ]);
        })
        .run();
}
```

构建与运行（本仓库内，默认自动找到仓库根；外部目录可设 `FXTK_ROOT=/path/to/fxtk-pc`）：

```bash
export PATH="$HOME/.cargo/bin:$PATH"
cd bindings/rust/fxtk
cargo test                     # 无头单元测试（布局/FFI 布局/标题/回调生命周期）
cargo run --example demo       # 打开窗口运行示例
```

Linux 依赖：`cc`（gcc/clang）、`ar`、`libx11-dev`、`libxcursor-dev`、`libxi-dev`、`libgl1-mesa-dev`。
Windows/macOS 说明：当前 `build.rs` 链接参数针对 **Linux (X11 + OpenGL)** 实测配置；sokol 中保留了 macOS Metal/Cocoa 与 Windows 平台代码，后续可按平台扩展链接参数。

## 测试钩子（截图与模拟点击）

sokol 后端的 `read_pixels` 采用两阶段抓取：先在渲染 pass 前调用 `fxtk::request_screenshot()`，下一帧渲染后调用 `fxtk::screenshot(path)`。可放在 `AppConfig::after_frame`（渲染后回调）里配合帧计数使用；`fxtk::touch_press` / `fxtk::touch_release` 可模拟点击验证控件闭包。示例 `examples/demo.rs` 支持环境变量 `FXTK_RUST_SHOT=/path.png`，会自动点击一次按钮后截图并退出（已在 Xvfb 下验证按钮文字变为"点了 1 次"）。

## 安全保证

- 属性字符串（`title`/`name`）由 `Attr` 内的 `CString` 持有至 `fx_widget_new_impl` 拷贝完成才释放；`grid` 名称按 C 语义钉入全局持有列表，不会悬垂。
- 回调闭包存入线程本地表，触发时先临时移出再 `catch_unwind` 调用（允许闭包内重入修改控件回调且 panic 不跨 FFI 边界），`Widget::delete()` 自动移除闭包。
- `Widget` 是不拥有所有权的句柄包装；被删除后的句柄不要再使用，用 `find(name)` 重新查找或持有有效引用。
- `fx_attr_t` 大小/对齐与 `FX_W_*` 控件枚举值通过 C 垫片函数获取，单元测试校验一致，不靠手写魔数。
