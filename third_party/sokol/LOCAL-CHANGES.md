# 本项目对 vendored sokol 的本地修改

本目录是**入树（vendored）**的上游 [sokol](https://github.com/floooh/sokol) 头文件，上游 commit 见 `VERSION.txt`。
本项目面向 **PC 桌面（Linux X11 OpenGL / Windows OpenGL / 保留 macOS Metal 与 Cocoa 代码）**，去掉了项目不使用的后端与平台分支，并在 X11/Win32 上做了窗口、输入法与高 DPI 定制。
**上游升级时必须重新施加**，因此逐条记录（源码中改动处均带 `本项目本地修改` 标记，可用 `grep -n "本项目本地修改" third_party/sokol/*.h` 核对）。

| # | 文件 | 位置（当前行号） | 改了什么 | 为什么 |
|---|---|---|---|---|
| 1 | `sokol_app.h` | 顶部本地修改注释 | **物理移除 Emscripten/HTML5 代码分支** | 项目仅面向桌面 PC（与 macOS 桌面），上游升级时直接按提交剥离纯 `__EMSCRIPTEN__` 分支 |
| 2 | `sokol_gfx.h` | 顶部注释（裁剪后共约 19598 行） | **物理移除 D3D11、WebGPU、Vulkan、Emscripten 后端代码块**（由 28,640 行减至约 19,600 行）；`SOKOL_METAL` 与 OpenGL（GLCORE/GLES3 共享实现）源码未删改 | fxtk 全部 GLSL 330 着色器与 `glReadPixels` 截图绑定 OpenGL 后端；Windows 已统一 `SOKOL_GLCORE`。裁剪前后用 `gcc -DNDEBUG -E -P` 在 Linux 与 MinGW 下验证展开代码 **100% 逐字节一致** |
| 3 | `sokol_app.h` | 13489（`_sapp_x11_show_window` 最小尺寸块，及 13497 DPI 缩放） | X11 设置**最小窗口尺寸**：逻辑最小 480×272，并**按 `_sapp.dpi_scale` 缩放物理像素最小尺寸** | 防止窗口被拖得太小挤压 UI；高 DPI 下按逻辑最小尺寸保持，不压缩设计空间 |
| 4 | `sokol_app.h` | 9957（Win32 窗口过程 `WM_GETMINMAXINFO`） | 新增 Win32 `WM_GETMINMAXINFO` 最小尺寸处理，按 `window_scale` 缩放 480×272 | 原记录声称 Win32 有最小尺寸但代码只有 X11 —— 本次补齐 Win32 侧并处理 HiDPI 缩放 |
| 5 | `sokol_app.h` | 13854–13900、14480 | 新增 **XIM（X11 输入法）** 支持（`XOpenIM`/`XCreateIC`、优先 `XIMPreeditPosition`、`XSetICFocus`），事件派发前调用 `XFilterEvent` | 上游 X11 不支持输入法，中文无法输入；不拦组字事件会重复上屏 |
| 6 | `sokol_app.h` | 13861 | 导出 `sapp_x11_set_ime_spot()`，配合 `XNSpotLocation` 把候选窗贴到光标位置 | 否则候选窗随机出现在屏幕角落 |
| 7 | `sokol_app.h` | `XSetLocaleModifiers` 调用处 | 尊重用户 `XMODIFIERS` 环境变量，未设置时才退回 `@im=fcitx`；调试 `fprintf` 改为仅在 `FXTK_IMEDBG=1` 时输出 | 不覆盖用户的 ibus 等输入法选择；库不默认往 stderr 打调试日志 |
| 8 | `sokol_app.h` | 按键 `CHAR` 派发处 | `Xutf8LookupString` 返回的多字节序列按码点逐个派发 `CHAR` 事件；补充必要 `extern` 声明 | 一次上屏多字符/emoji 不丢字；少动上游 include 结构便于对照 |
| 9 | `sokol_app.h` | 12655–12749 | 新增 **XSETTINGS `_XSETTINGS_SETTINGS` 的 `Xft/DPI` 解析回退**：Xrm 查询不到 `Xft.dpi` 时读取 `_XSETTINGS_S<n>` owner 窗口属性，带长度与越界保护 | GNOME/KDE 的 HiDPI `Xft/DPI` 常在 XSETTINGS 而不在 Xrm，原逻辑在这类桌面退回 96dpi 导致缩放不生效 |

## 验证方式

- **后端裁剪等价性**：在 `SOKOL_GLCORE`（Linux 与 MinGW Windows）下对裁剪前后头文件做 `cc -O2 -DNDEBUG -E -P` 预处理，展开代码逐字节一致；`SOKOL_METAL` 代码行除分支重组所需的 `#elif`→`#if` 提升外零删改。
- **XSETTINGS DPI**：在 Xvfb 下向根窗口写入含 `Xft/DPI` 的 `_XSETTINGS_SETTINGS` 属性，确认 `sapp_dpi_scale()` 返回注入值（实测 96/144/192 DPI → `dpi=1.00/1.50/2.00`，窗口帧缓冲分别为 1280×720 / 1920×1080 / 2560×1440，WM 最小尺寸在 2.0 下为 960×544）；解析器另有 6 万次 ASan+UBSan 截断/变异测试通过。

## 许可

- **sokol**：zlib 许可（见各头文件头部，`Copyright (c) 2017 Andre Weissflog`）。本仓库对其修改**同样以 zlib 许可发布**。
- **stb**（位于 `components/fxtk/vendor/`）：public domain / MIT 双许可（见文件头部）。
- 本仓库自身：MIT（见仓库根 `LICENSE`）。
