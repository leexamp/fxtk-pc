# Windows（交叉编译，sokol 单 exe）

> v2.5 起 Windows 侧有两条路：**默认 sokol 单 exe（单窗口，零第三方 DLL）**；需要真实多窗口时用 **FXTK_MW**（见文末 / [multi-window.md](multi-window.md)）。
> （旧的 SDL 交叉编译路径已降级为遗留方案，见文末。）

## 一、准备工具链（MSYS2 或 Linux 上的 mingw-w64）

```bash
# MSYS2: 只需要编译器, 不需要任何 SDL 包
pacman -S mingw-w64-x86_64-gcc

# 或 Linux 上直接装交叉编译器
sudo apt install gcc-mingw-w64-x86-64
```
本仓库也带了 `demo-main/setup_win_cross.sh`（一键准备交叉工具链）。

## 二、构建

```bash
cd demo-main
./build_win_sokol.sh            # 中文版 → dist/win_sokol/fxtk_sokol.exe
./build_win_sokol.sh app_en     # 英文版 → dist/win_sokol/fxtk_sokol_en.exe
```

产物约 **334KB / 330KB**（中文主程序实测 342,016B = 334KiB），**静态链接**（`-static -static-libgcc`，`-mwindows` 去掉控制台窗口），只依赖系统 DLL。

## 三、验证"零第三方 DLL"

```bash
x86_64-w64-mingw32-objdump -p dist/win_sokol/fxtk_sokol.exe | grep 'DLL Name'
```
应当只看到系统 DLL（`KERNEL32.dll` / `USER32.dll` / `GDI32.dll` / `OPENGL32.dll` / `SHELL32.dll` / `ole32.dll` / `dwmapi.dll` 等），
**没有 `SDL2.dll` / `libwinpthread-1.dll` / `libgcc_s_seh-1.dll`**。

## 三·五、本地验证：0 告警闸门与 Wine 实跑

- CI `windows-cross` job 只做交叉编译/链接与 `win-warnings-check`（全部 Windows 核心、驱动、多窗口源文件 `-Wall -Wextra -Werror` 0 告警），**不在 CI 里运行 Windows 二进制**。
- 本机装有 Wine 与 Xvfb 时可执行 `make -C demo-main test-win-wine`：
  1. 交叉编译 `test/headless_test.c` 为原生 `headless_test_win.exe` 并用 Wine 实跑（要求 `PASS (0 fail)`）；
  2. 调用 `tools/win_wine_smoke.sh`：用独立全新 `WINEPREFIX`（禁用 Mono/Gecko 自动安装、强制 X11 `EGL_PLATFORM` 并清除 `WAYLAND_DISPLAY`）在 `xvfb-run` 软件 OpenGL 下运行 `fxtk_sokol.exe`，通过 `FXTK_SHOT` 内部 `glReadPixels` 回读 PNG 截图（驱动已支持 Windows `read_pixels`）；
  3. 调用 `tools/win_mw_wine_test.sh`：交叉编译 `-DFXTK_MW` 的 Windows 多窗口像素测试，在 Wine WGL 下验证同尺寸窗口画布隔离、跨窗持久画布保留、空闲跳过交换、10 窗容量与槽位复用。
- Wine 实跑能发现 DLL 依赖、窗口/OpenGL 初始化、像素回读与崩溃问题，但**不等同于真实 Windows 10/11 桌面实机测试**，正式发布前仍建议在真实 Windows 机器上回归。

## 四、Windows 端的已知限制（如实列出）

| 项 | 状态 |
|---|---|
| 图片导入 / 截图(PNG) | ✅ 可用（stb 编解码，无外部依赖） |
| 键盘/鼠标/滚轮 | ✅ 可用 |
| GPU 形变 / 两层抗锯齿 / 光追 | ✅ 可用（走 OpenGL） |
| **剪贴板** | ✅ 已实现（`OpenClipboard` + `CF_UNICODETEXT`，UTF-8↔UTF-16，支持中文） |
| **中文输入法** | ❌ **不支持**（XIM 是 X11 专有；Windows 需走 IMM32） |
| 中文显示 | ✅ 正常（内置字体，与输入法无关） |

需要 Windows 原生中文输入法（IMM32）时，可临时用遗留的 SDL 交叉编译路径（SDL2 在 Windows 上原生支持输入法）：

```bash
./build_win_cross.sh    # 遗留方案: 需要 mingw-w64 的 SDL2 全家桶, 产物要带 SDL2 dll
```

## 五、发布打包

```bash
make package      # 或 ../tools/package_release.sh
# → dist/pkg/fxtk-<版本>-win-x86_64.zip (中英两个单 exe + README + 运行说明)
```

## v2.5：Windows 多窗口（FXTK_MW）

- 编译：`-DFXTK_MW -DSOKOL_GLCORE`，链接
  `-lopengl32 -lgdi32 -luser32 -lole32 -loleaut32 -luuid -lshell32 -lwinmm -mwindows`。
- 每个窗口单独 `SetPixelFormat`（共享 WGL 上下文要求 pixel format 相同）；窗口是 Unicode 窗口：
  `CreateWindowExW` + `DefWindowProcW`（否则标题/消息字符串会被截断）。
- 关窗走 `WM_CLOSE` / `WM_DESTROY` / Esc；标题 UTF-8 内部转 UTF-16。
- 限制与坑位见 [multi-window.md](multi-window.md)。

