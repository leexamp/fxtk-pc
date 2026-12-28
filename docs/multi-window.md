# 多真实窗口（FXTK_MW）— 设计、接口与维护

> 状态：已合并 main，**v2.5.2 起鼠标/键盘事件会转发给控件层**（每窗一棵独立控件树），并带一个可交互 demo。
> 默认后端仍是单窗口 sokol_app；多窗口是 `drivers/` 里**换掉平台层**的第二个后端，不影响现有单窗口路径与体积。
> 参考实现：MV 仓库 `mv/pv/v2/single/movie.c`（6 窗、212s 渲染压测）；
> 交互参考：[examples/mw_interactive.c](../examples/mw_interactive.c)（按钮/滑杆/文本框/右键菜单/窗口控制）。

## 1. 它解决什么

sokol_app 是单窗口设计（全局状态 + 一次 `sapp_run`），做不了真正的多窗口。
本分支提供 **一个进程、一个 GL 上下文、N 个原生窗口** 的后端：

- 应用只包含 `fxtk.h` + `fxtk_win.h`，**不碰 X11/Win32/sokol**；
- 后端实现一个 vtable（`fxtk_win_backend`），Windows 走 WGL、Linux 走 GLX；
- 每个窗口有自己的画布/帧缓冲（尺寸可不同），每帧逐个窗口 `make_current → 画 → SwapBuffers`。

## 2. 文件与职责

| 路径 | 职责 |
|---|---|
| `drivers/fxtk_win.h/.c` | 后端无关 façade：注册 vtable、窗口生命周期、尺寸/位置/标题、屏幕尺寸、客户区偏移 |
| `drivers/fxtk_sokol_mw.c` | 多窗口后端实现（X11 GLX + Win32 WGL） |
| `drivers/fxtk_mw.h` | 后端内部接口（`fxtk_mw_register()`、窗口操作、屏幕尺寸、客户区偏移） |
| `drivers/fxtk_mw_gl.c` | 单窗口 GL 入口（上下文/交换链工具） |
| `drivers/fxtk_sokol_driver.c` | fxtk 的 sokol 驱动；`FXTK_MW` 分支下支持每窗口画布/帧缓冲缓存 |

## 3. 编译

应用统一加 `-DFXTK_MW`；Windows 需要 `-DSOKOL_GLCORE`。

Linux：

    gcc -DFXTK_MW -O2 app.c \
        drivers/fxtk_sokol_mw.c drivers/fxtk_sokol_driver.c \
        drivers/fxtk_font_stb.c drivers/fxtk_win.c components/fxtk/*.c \
        -Icomponents/fxtk -Idrivers -Ithird_party/sokol \
        -o app -lX11 -lXi -lXcursor -lGL -ldl -lpthread -lm

Windows（MinGW-w64；Linux 上交叉编译同理加前缀）：

    x86_64-w64-mingw32-gcc -DFXTK_MW -DSOKOL_GLCORE -O2 app.c \
        drivers/fxtk_sokol_mw.c drivers/fxtk_sokol_driver.c \
        drivers/fxtk_font_stb.c drivers/fxtk_win.c components/fxtk/*.c \
        -Icomponents/fxtk -Idrivers -Ithird_party/sokol \
        -o app.exe \
        -lopengl32 -lgdi32 -luser32 -lole32 -loleaut32 -luuid -lshell32 -lwinmm -mwindows

## 4. 应用侧 API（`fxtk_win.h`）

| API | 说明 |
|---|---|
| `fxtk_win_init() / shutdown` | 初始化/关闭当前后端 |
| `fxtk_win_create(w,h,x,y,title)` | 创建窗口，返回 id（失败 -1） |
| `fxtk_win_create_ex(..., flags)` | 带标志创建；`FXTK_WIN_BORDERLESS` = 无边框 |
| `fxtk_win_show(id,on) / raise / move / resize / title` | 窗口生命周期与几何 |
| `fxtk_win_begin(id) / end(id)` | 该窗口一帧的绘制区间（begin 设当前 GL 上下文/尺寸，end 合成并 present） |
| `fxtk_win_width/height` | 客户区像素尺寸 |
| `fxtk_win_poll() / quit() / time()` | 事件轮询、退出查询、单调时间 |
| `fxtk_win_screen(&w,&h)` | 屏幕像素尺寸（应用用来把 1280×720 舞台居中/等比缩放） |
| `fxtk_win_client_offset(id,&ox,&oy)` | 客户区相对外框偏移（Win32 需要；X11 为 0） |
| `fxtk_win_alive(id)` | 窗口 id 当前是否存活（销毁后为 0；槽位被新窗口复用后为新窗口的存活状态） |

最小流程：

    fxtk_mw_register();                 // 平台外壳注册后端（fxtk_mw.h）
    fxtk_win_init();
    int w1 = fxtk_win_create(640,300, 30,30, "notes");
    int w2 = fxtk_win_create(1200,80, 40,600, "player");
    for (;;) {
        fxtk_win_poll();
        if (fxtk_win_quit()) break;
        fxtk_win_begin(w1);  /* fxtk 绘制 */  fxtk_win_end(w1);
        fxtk_win_begin(w2);  /* fxtk 绘制 */  fxtk_win_end(w2);
    }

要点：

- 绘制坐标是**窗口客户区逻辑像素**；窗口尺寸不同完全没问题（每窗口独立画布）。
- **关闭单个窗口只销毁该窗口**（按 Esc 或关闭最后一扇窗口才退出整个程序），不再像旧版那样"关任意窗口就全局退出"。`fxtk_win_count()` 返回已分配槽位上界（0..count-1 为可用槽位 id 空间），遍历窗口时请用 `fxtk_win_alive(id)` 过滤已销毁槽位；被销毁的槽位会被后续 `fxtk_win_create` 优先复用（id 不漂移），对已销毁 id 的 show/move/resize/title/begin/end 操作均为安全空操作。
- 标题是 UTF-8：Win32 创建和运行时 `title` 更新均经 `MultiByteToWideChar` 转 UTF-16 调 `SetWindowTextW`（旧版运行时标题误用 `SetWindowTextA` 导致中文乱码，已修），X11 写 `_NET_WM_NAME` 与 `XStoreName`。
- Win32 多窗口自 v2.5.8 启用 PerMonitorV2 DPI 感知，并在 `begin(id)` 时按窗口所在显示器 DPI 更新缩放与字号（支持 `WM_DPICHANGED` 跨屏拖动）。
- 无边框窗口 `resize` 按实际窗口样式（`WS_POPUP`）计算外框尺寸，不再误套 `WS_OVERLAPPEDWINDOW` 边框偏移。
- **应用坐标 ≠ 外框坐标**：`fxtk_win_move` 传的是窗口外框位置；想对齐"客户区"用
  `fxtk_win_client_offset` 自行扣掉（Win32 标题栏约 30–40px，X11 由 WM 处理、偏移返回 0）。

### 4.1 多窗口里的控件 UI（v2.5.2）

核心控件层原本只有一棵全局根。多窗口下给每扇窗建一棵独立根，并在该窗口的 begin/end 之间调 `fx_poll()`：

```c
static fx_widget_t *roots[2];
/* 建窗后: */
roots[0] = fx_root_new();
fx_root_select(roots[0]); fx_parent(roots[0]);
fx_button_new(pixel("16,50","200,86"), title("点击我"), call(on_click));

/* 每帧: */
while (!fxtk_win_quit()) {
    fxtk_win_poll();                       /* 收原生事件(按窗口暂存) */
    for (int i = 0; i < 2; i++) {
        fxtk_win_begin(win[i]);            /* 切 GL 上下文/尺寸, 并把本窗事件投给驱动 */
        fx_root_select(roots[i]);          /* 切控件树 */
        fx_repaint();                      /* demo 用整窗重绘; 可按需改脏区 */
        fx_poll();                         /* 处理输入 + 布局 + 绘制 */
        fxtk_win_end(win[i]);              /* 合成 + SwapBuffers */
    }
    fx_sleep_ms(8);
}
```

输入链路：原生事件 → 后端按窗口排队 → `b_begin` 投递 → 驱动队列 → `fx_poll` → 控件层；
文本输入(WM_CHAR / XLookupString)、Ctrl+C/V/X/A/L、右键菜单、滚轮都在这个链路上。

一键构建/运行：

    make -C demo-main mw_interactive && ./demo-main/mw_interactive

![多窗口交互 demo](mw_interactive.png)

## 5. 后端实现要点（维护者看）

- 一进程一 GL 上下文；每个窗口 `CreateWindow` + 同一个 pixel format，渲染前 `make_current`。
- **每窗口持久画布与像素缓冲按窗口 id 槽位隔离（v2.5.8 起）**：同尺寸的两扇窗各自拥有独立的离屏画布纹理、
  像素层纹理与 CPU 像素缓冲，不再按 `(w,h)` 尺寸共用一张画布；不同尺寸窗口来回切换只切上下文，不会互相触发
  全局清屏（非整帧重绘的应用在跨窗切换后仍能保留本窗静态内容）。只有本窗尺寸变化或本窗 `Expose`/`WM_PAINT`/
  `WM_SIZE` 失效事件才会重清本窗画布或重合成。窗口销毁（含槽位复用）会释放它的画布纹理与像素缓冲。
- **空闲窗口跳过 present（v2.5.8 起）**：MW 窗口在某帧 `begin/end` 内没有任何新绘制命令、无需清屏、且之前
  已经呈现过且未收到原生失效事件时，驱动跳过画布 pass、swapchain 合成、`sg_commit` 和 `SwapBuffers`
  （避免双缓冲交换出未重画的前缓冲），输入事件正常投递不受影响。
- **必须关 vsync**：N 个窗口串行 `SwapBuffers`，若开 vsync 会互相等垂直同步，帧率掉到
  `60/N`；帧率由应用自己的 fps 上限控制。
- 窗口事件走原生 API：Win32 `PeekMessageW/DispatchMessageW`（`WM_CLOSE`/`WM_DESTROY`/ESC）；
  X11 `XPending/XNextEvent`（`WM_DELETE_WINDOW`/DestroyNotify/ESC）。
- 已知限制（如实写）：
  - Linux 走 **X11/GLX**（Wayland 原生未做，可走 XWayland），Windows 走 **Win32/WGL**；
  - 只覆盖主屏，未处理多显示器；
  - 最大窗口数 `FXTK_MW_MAX` **默认 16**（v2.5.8 起；可 `-DFXTK_MW_MAX=N` 在编译期覆盖，`fxtk_mw.h` 同时定义后端与驱动槽位数；默认 16 在满配排队列下增加约百 KB 静态内存，多窗演出建议 `16`）；
  - 没有窗口图标/最小化状态/每窗口独立消息回调；
  - **剪贴板**：驱动 `.clip_set/.clip_get` 已委托给 `fxtk_backends.c` 的 `fx_clip_set/fx_clip_get`（Windows `OpenClipboard` 支持中文；Linux 依赖外部 `wl-copy`/`wl-paste` 或 `xclip`，都没有时退回进程内副本），但右键菜单内建复制/粘贴项与中文输入法(IME)在 sokol/MW 路径仍未完整接通；
  - 窗口被用户拖动/缩放后**没有应用层事件回调**；后端会同步客户区尺寸并在下一帧重排/重绘，
    应用可轮询 `fxtk_win_width/height` 取新尺寸。窗口仅被移动(x/y)不改变客户区内容。

## 6. 验证与演出示例

- **像素级隔离回归（`make -C demo-main mw-canvas-test`，需显示或 Xvfb）**：`test/mw_canvas_test.c` 实测断言：
  1. 同时存活 10 扇窗口（超过旧上限 8）；
  2. 两扇**同尺寸**窗口显示各自颜色不串画面；
  3. 跨窗切换 + 局部重绘 12 帧后持久画布黄带与底色仍在（未互相清屏）；
  4. 空闲帧的 `fxtk_sokol_frame_presented` 标志为 0 跳过交换而活跃窗为 1，画面保持；
  5. 销毁槽位复用创建同尺寸窗口无旧窗颜色残留。测试像素取自 swapchain pass 内帧缓冲回读。
- **多窗口 Wine 实跑（`tools/win_mw_wine_test.sh`，已包含在 `make test-win-wine`）**：把同一个
  `mw_canvas_test.c` 用 MinGW 交叉编译成 Windows 原生 `.exe`（`-DFXTK_MW` WGL 后端），在 Wine 9.0 + Xvfb 下实跑同样 5 项像素断言并 PASS。本机已在 Wine 下跑通 `examples/mw_stage.c` 的 Windows 版并核对窗口内截图。
- **多窗口演出示例（`make -C demo-main mw-stage`）**：`examples/mw_stage.c` 默认开 12 扇同尺寸原生窗口，
  每窗独立渲染加法发光粒子轨道/SDF 圆环/旋转矩形与实时文字，可直接看 12 窗互不串画面与吞吐；
  支持 `MW_STAGE_WINS`（1..`FXTK_MW_MAX`）、`MW_STAGE_QUIT_AFTER`（自动退出帧数）、`MW_STAGE_SHOT`（0 号窗 PNG 截图）。

- **交互闭环**：`make -C demo-main mw_interactive` 后运行；已验证（Xvfb + xdotool 自动化）：
  按钮点击、复选框、滑杆拖动、文本框键盘输入（ASCII）、右键菜单、窗口 raise/move/resize；
- MV 用例：`mv/pv/v2/single/`，6 窗口渲染 + 全片 212s（窗口缩放/移动/闪白），验证渲染与后端稳定性；
- 冒烟：多窗口标题栏/内容正常、关任意窗退出、连续 resize 不闪/不崩；
- **外部缩放**（v2.5.3）：Xvfb + xdotool 把窗口从 640x360 连改 40 个尺寸后回到原尺寸，内容始终铺满、
  无黑带、缓存复用正常；应用侧 `fxtk_win_resize` 路径同样复测；
- 已知坑/回归命令见 MV 仓库 `mv/pv/v2/single/MAINTENANCE.md` 第 5、6 节。

## 附：与画布内窗口管理器（`fxtk_wm`）的区别

- 本文件 = **系统真实窗口**（一进程 N 原生窗口，OS 标题栏/任务栏/焦点）；
- `fxtk_wm` = **单窗口内画出来的窗口**（自绘标题栏/边框/合成，不占系统窗口）；
  需要"看起来像窗口"而不是"真的是窗口"时用它，见 [window-manager.md](window-manager.md)。

