# fxtk Rust 绑定 (`bindings/rust/fxtk`)

`fxtk` C 框架的模块化 Rust 封装，**零 crates.io 依赖**（`build.rs` 只用标准库调用系统 C 编译器与 `ar`），离线可构建。
程序入口为 Rust `main()`（C 侧 `SOKOL_NO_ENTRY` 关闭 `main`），`AppConfig` 配置窗口与生命周期回调后进入 sokol 主循环。

## 快速上手

```rust
use fxtk::{attr, button, label, AppConfig, Widget};

fn main() {
    AppConfig::new()
        .title("My Rust App")
        .size(800, 480)
        .on_init(|| {
            label(vec![attr::pixel("16,12", "300,36"), attr::title("你好 Rust")]);
            button(vec![
                attr::pixel("16,52", "160,92"),
                attr::title("点我"),
                attr::call(|w: Widget| w.set_title("已点击")),
            ]);
        })
        .run();
}
```

## 构建与测试（Linux X11/OpenGL 已全流程实测）

Linux 依赖：`cc`（gcc/clang）、`ar`、`libx11-dev`、`libxcursor-dev`、`libxi-dev`、`libgl1-mesa-dev`。工具链建议安装 rustup/cargo/clippy。

```bash
export PATH="$HOME/.cargo/bin:$PATH"
cd bindings/rust/fxtk
cargo test --offline                                   # 11 项无头单元测试（默认带池互斥锁，可多线程安全跑）
cargo clippy --offline --all-targets -- -D warnings    # clippy 全目标 0 告警检查
cargo run --example demo                               # 基础控件与画布示例
cargo run --example gallery                            # 页签/网格/列表/下拉/输入框/图片/SVG/flex 综合示例

# 无人值守 Xvfb 交互验证（模拟真实点击触发回调并截图，最后经 fxtk::quit() 干净退出）
FXTK_RUST_SHOT=/tmp/rs_demo.png xvfb-run -a -s "-screen 0 1280x1024x24" cargo run --example demo --offline
FXTK_GALLERY_SHOT=/tmp/rs_gal xvfb-run -a -s "-screen 0 1280x1024x24" cargo run --example gallery --offline
```

`FXTK_GALLERY_SHOT=/tmp/rs_gal` 模式会自动：
1. 点击列表第 2 项触发 Rust `on_select` 闭包，断言 `list_info` 标签变为 `List picked idx=1`（不满足直接非零退出）；
2. 截第 0 页到 `/tmp/rs_gal_p0.png`，切到第 1 页再截到 `/tmp/rs_gal_p1.png`，最后调用 `fxtk::quit()` 正常退出主循环。

## 模块与功能覆盖

| 模块 | 内容 |
|---|---|
| `attr` | `pixel`/`percent` 字符串坐标、`pixel_xy`/`pct_xy` 类型化坐标、`grid(name,r1,c1,r2,c2)` 五参数 1-based 切片、`title`/`text`/`name`/`color`/`fgcolor`/`value`/`page`/`line`/`row`/`anim`/`border`/`radius`/`dense`/`maxlen`/`sidebar(TabSide)`/`image(&Image)`/`call` |
| `widget` | 类型化 `WidgetKind`、`Widget` 句柄（`set_title`/`title`/`set_value`/`value`/`text`/`set_readonly`/`set_rect`/`rect`/`set_color`/`set_fgcolor`/`set_visible`/`set_focus`/`raise`/`lower`/`set_image`/`flex_simple`/`on_click`/`on_draw`/`on_select`/`delete` 等）、`button`/`label`/`textedit`/`slider`/`progress`/`checkbox`/`panel`/`tab`/`canvas`/`grid_map`/`scroll_view`/`image_view`/`list`/`dropdown` 构造函数、`find`/`parent`/`focus`/`pressed`/`touch_state` |
| `image` | `Image` 句柄：`create`/`from_file`/`width`/`height`/`set_px`/`get_px`，`Clone` 共享像素 |
| `svg` | `Svg` 独占 RAII 句柄：`parse`/`from_file`/`draw`/`skipped`，离开作用域自动 `fx_svg_free` |
| `draw` | 矩形/圆角矩形/圆/椭圆/圆弧/线/三角形/多边形/渐变/文字（含字号测量）/图片与 `draw_image_ex`/SVG/仿射变换栈 `push_affine`/`pop_affine`/裁剪 `set_clip`/`reset_clip` |
| `win` | 桌面窗口：`available`/`set_borderless`/`borderless`/`set_always_on_top`/`always_on_top`/`decorated`（回查实况）/`move_to`/`pos`/`center`/`drag_begin`/`set_title` |

布局规则与 C 一致：子控件的 `pixel`/`PIXEL` 坐标是**叠加父控件左上角原点的偏移**；`grid` 管理器的 `line(n)` 是行数、`row(n)` 是列数；同级后创建的控件绘制在先（位于底层），可用 `Widget::raise()` 置顶。

## 生命周期与回调安全设计

- **属性字符串**：`title`/`name` 的 `CString` 保存在 `Attr` 内，随 `Vec<Attr>` 活到 `fx_widget_new_impl` 返回（C 已拷入内部数组）才释放，临时 `String` 用完即丢也不会悬垂。`grid` 名称因 C 长期持有指针而钉入全局持有列表（有界于网格数）。
- **回调闭包**：闭包保存在线程本地注册表中，每项带代次 `gen`。trampoline 触发时先检查 C 控件槽位存活（池槽为静态内存，判活只读 `type` 字段安全），再把闭包临时移出后用 `catch_unwind` 执行（panic 不跨 FFI 边界展开，闭包也不因 panic 丢失）：
  - 闭包内重入 `on_click` 注册的新回调不会被旧回调回填覆盖；
  - `Widget::delete()` 在删除前通过 C 垫片收集**整棵子树**指针，一并清理所有后代闭包和图片挂载引用；若外部 C 路径直接删了控件，下次触发时守卫也会拦截并清除残留闭包，绝不在复用槽位上误调旧闭包。
- **图片所有权（`Image`）**：内部 `Rc<ImageInner>` 引用计数，挂载到控件时框架在挂载表保存一个 `Rc` 引用 —— 用户先 drop `Image` 句柄但控件还在显示图片时图片不会释放；控件删除解除挂载后，所有引用归零才 `fx_image_free`。
- **SVG 所有权（`Svg`）**：独占所有权（不实现 `Clone`），drop 自动释放；可以直接 move 进画布闭包随闭包一起释放。
- **ABI 一致性**：`fx_attr_t` 大小/对齐与 `FX_W_*` 控件枚举值由 C 垫片函数给出（`FX_W_IMAGE=16` 等非连续值不手抄），单测断言 Rust `#[repr(C)]` 布局一致。

## 平台支持边界（如实说明）

- **Linux (X11 + OpenGL)**：完整支持并已在本机全流程验证（单测、clippy、Xvfb 真实交互与截图、干净退出）。
- **Windows (GNU / MinGW)**：`build.rs` 已按目标三元组配置交叉编译器 `*-w64-mingw32-gcc` 与链接库（`opengl32`/`gdi32`/`user32`/`shell32`/`ole32`/`comdlg32`/`dwmapi`/`pthread`/`m`，与 `demo-main/build_win_sokol.sh` 一致）。本机已用 MinGW 将 `build.rs` 的全部 C 源和垫片编译打包并用该链接库列表链接成 `.exe`（验证只依赖系统 DLL）；本机 Rust Windows std 交叉目标因下载 `static.rust-lang.org` 超时未装上，故完整 Rust Windows `.exe` 交叉链接未在本机执行。
- **macOS / MSVC**：`build.rs` 会给出明确报错说明而不静默产出错误产物 —— `fxtk` 自定义渲染驱动使用 GLSL 330 OpenGL（`SOKOL_GLCORE`），sokol 现代 macOS 仅支持 Metal（vendored sokol 中 Metal/Cocoa 代码完整保留，fxtk 驱动需补 Metal 着色器后端后才能开启 Rust 在 macOS 的构建）。

## 高级互操作

`Widget::raw()` 与 `Image::as_ptr()` 返回原始 C 指针供需要调用未封装 C 接口的高级用户使用。生命周期规则不变：`Widget` 不拥有所有权，底层句柄的生命周期仍由 `Image` 引用计数或 C 控件池管理。
