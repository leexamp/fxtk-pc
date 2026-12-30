# Changelog

## v2.5.8（文本/脏区性能跃升 + 不砍控件的内存削减 + 像素与 0 告警闸门）

> 版本号按发布计划从 v2.5.6 直接升至 v2.5.8。所有控件类型、`title[128]`/`name[24]` 容量与公共 API 语义保持不变；
> 图像正确性由画布金图（容差 0）与多场景逐像素 A/B 双重验证。

### 性能优化

- **文本缓存重构（`fxtk_font.c` / `fxtk_font_stb.c`）**：SDL 文本纹理缓存从 64 槽线性全扫改为 4 路组相联 512 槽
  （O(1) 查找）；stb 文本缓存改为直接比较 64 位整数哈希 + 4 路组相联，去掉每次查询的 `snprintf` 与字符串比较；
  实测 200 个可见标签场景约 3.7ms/帧 → 0.27ms/帧。
- **文本宽度缓存去抖动**：SDL 宽度缓存扩至 4096 槽并改为 16 次有界探测，满链覆盖单槽，不再在 75% 负载时全表清空重建。
- **脏区局部重绘不再退化为整屏清空重画**：`fx_repaint_rect` 增加 `s_full` 短路和“已包含在现有脏矩形内”短路
  （旧版在大量移动控件时单帧重复触发数万次 `fx_repaint()`，压测 82% 以上帧都在整屏重画）；8 槽满时并入外扩面积最小的
  脏块并保持两两不交，不再清空全部脏区。普通新增非网格控件只标脏自身矩形。多边形扫描线交点排序改插入排序。

### 内存优化（不削减任何控件）

- **全字号共享一份字体数据 + 只读 `mmap`（stb 后端）**：修复 `font_get()` 每新增一个字号就重新 `fx_file_read`
  把完整字体文件（如 wqy-zenhei 约 17MB）复制一份到堆的问题（8 个字号槽最多重复 8 份）；现在全字号共享 0 号槽的
  唯一字体缓冲，槽位淘汰不再 `free` 共享数据。POSIX 下字体文件优先 `PROT_READ` 只读 `mmap` 映射，未访问的字表页
  不进入 RSS，内存压力下内核可直接回收干净页（`mmap` 不可用时回退 `fx_file_read`，Windows 走回退分支同样共享单份）。
- **stb 文本缓存 CPU 像素压缩存储**：GPU 纹理上传完成后立即释放临时 RGBA 缓冲，CPU 侧只为离屏路径保存紧凑副本
  （透明底 `nobg` 1 字节/像素 alpha + 前景色，实底 3 字节/像素 RGB），省 25%~75% 缓存像素堆内存且离屏像素逐位一致。
- **SDL 文本缓存像素副本按需分配**：纯上屏字符串只保留 GPU 纹理（建完纹理即释放临时像素缓冲），仅离屏绘制过的
  条目保留像素副本；已有纹理的条目首次离屏时原地补像素副本而不淘汰原纹理。
- **`fx_widget_t` 紧凑排布**：按指针(8B) → int32/fx_color_t(4B) → int16(2B) → uint8/字符数组顺序重排消除对齐填充，
  单控件 328B → 312B，`s_pool` 与二进制 `.bss` 减少约 128KB（`.bss` 总量由约 3.01MB 降至约 2.88MB）。
- 实测（Xvfb + 软件渲染 Mesa，3 轮稳定复现）：默认 1080p 峰值 RSS 140.9MiB → 126.6MiB（约 -14.3MiB，-10.2%）；全 12 页巡游峰值
  RSS 195.6MiB → 135.0MiB（约 -60.6MiB，-31%）。

### 修复与安全加固

- `fx_draw_hline`/`fx_draw_vline` 直连驱动 `fill_rect` 前补齐屏幕边界钳制（防负偏移转 `uint16_t` 回绕成色带）与 `flush_line()` 保序；
  `fx_draw_line` 启用原本未接线的 `fx_line_sane`（仅对无变换线段做屏幕裁剪预剔除，不误伤仿射局部坐标线）；`isqrt` 二分乘法改 `int64_t`。
- `fxtk_par.c` 分块与块起点用 `int64_t` 计算防极大 `n` 时 `n + t - 1`/`i * chunk` 有符号溢出；线程回收上界改为已初始化槽位数 `started`。
- `fx_list_add` 拒绝 `NULL` 字符串并检查 `strdup` 返回值，失败不再占用条目槽；`fx_list_clear` 释放后置空；
  列表绘制补齐 `s->w` 判空。SVG 数值列表与 path 参数解析加 `end` 指针上界检查。
- `Makefile` 加入 `.DELETE_ON_ERROR`：避免中断编译留下 0 字节/半成品 `.o`（实测 `ltable.o` 等 0 字节残留导致链接缺 `luaH_setint`）被时间戳误判为最新。

### 安全审计与跨平台实跑验证（评审回归）

- **Linux 文件选择器命令注入修复（高危）**：`fx_backend_pick_file`/`fx_backend_pick_dir` 原先经 `popen` 拼接 shell 命令，
  `ext_csv` 中的单引号可提前闭合过滤串执行任意命令。现改为 `pipe` + `fork` + `execvp` 直接传 `argv`（不经 shell，
  stderr 重定向到 `/dev/null`，有界读取输出并 `waitpid` 检查退出码、处理 `EINTR`），扩展名 token 进一步限定为
  `[A-Za-z0-9_-]` 且 ≤31 字符；`title` 中的引号/`$` 原样作为单个参数传递。新增假 `zenity` 回归测试验证 `$(touch ...)` 不执行且合法过滤参数正确。
- **Windows 文件过滤器宽字符缓冲区溢出修复（中高）**：`fx_backend_pick_file` 原先 `wcsncat(pats, wpat, 200)` 不查剩余容量，
  长扩展名可撑爆 `wchar_t pats[256]`。现改为 `wcat_cap` 按剩余容量限长追加、始终 NUL 结尾，扩展名同样走白名单过滤，
  `filter` 与 `wtitle` 均显式保证容量内终止。
- **动态标题 UTF-8 截断修复**：`fx_set_title` 原先 `strncpy` 硬截 127 字节会切断多字节中文/日文；现与控件初始化、`name` 共用
  `copy_utf8_bounded`，按 UTF-8 字符边界回退截断（含 125 字节 ASCII 后接 3 字节汉字的临界回归测试）。
- **测试源码整数溢出告警清零**：`headless_test.c` 中故意的 `INT_MIN - 7` 改为无符号运算再转换（消除 `-Woverflow` 与常量表达式 UB），
  测试中 `snprintf` 加精度上限消除 `-Wformat-truncation`；测试源文件与 `TEST_CORE` 纳入 `warnings-check` 的 `-Wall -Wextra -Werror` 阻断。
- **Windows 截图回读补齐 + Windows 0 告警闸门**：`fxtk_sokol_driver.c` 原先 `#if !defined(_WIN32)` 禁用了 `glReadPixels` 导致 Windows
  `fx_screenshot` 必失败，现补上 `opengl32.dll` 的 `glReadPixels` 导入声明启用回读。新增 `win-warnings-check`（纳入 `make check` 与 CI
  `windows-cross`）：覆盖 Windows 核心、stb 文本、窗口、单/多窗口 sokol 驱动与测试源共 20 个文件 `-Wall -Wextra -Werror` 0 告警
  （顺带修掉 `fxtk_win.c` 两处 `-Wmisleading-indentation`）。
- **Wine 9.0 实跑验证（`make test-win-wine`）**：交叉链接原生 `headless_test_win.exe` 在 Wine 下完整运行 `PASS (0 fail)`；
  `tools/win_wine_smoke.sh` 在独立新 `WINEPREFIX` + `xvfb-run` 软件 OpenGL 下运行 `fxtk_sokol.exe`，内部帧缓冲回读截图 60,484B、
  退出码 0，目视确认中文标题、页签、黄色波形与红色标记颜色通道正确、绿色滑块/进度条清晰。中英文 README 新增平台支持与验证矩阵，
  明确 macOS 当前不可运行（驱动固定 GLSL 330/GLCORE、无 Metal 着色器后端、Rust `build.rs` 拒绝 darwin），CI 中 Windows 仍为仅交叉编译。

### Canvas / 文字图集与 MW 渲染升级（v2.5.8 追加）

- **GPU 混合模式与几何透明度**：新增 `fx_draw_set_alpha` / `fx_draw_get_alpha` 与 `fx_canvas_set_blend` /
  `fx_canvas_get_blend`（`FX_BLEND_NORMAL` / `FX_BLEND_ADD` / `FX_BLEND_MUL`）及 `fx_canvas_blend_supported`。
  sokol 驱动用惰性创建的 ADD(`SRC_ALPHA, ONE`)/MUL(`DST_COLOR, ZERO`) 管线参与批合并键，`fx_canvas_end` 自动复位
  NORMAL 与 alpha 255，`fx_canvas_clear` 临时强制普通不透明清底。同时修复 `FX_RGBA` 高字节 alpha 被
  `drv_fill_rect` 等强制改回 `0xFF` 的问题（实心/圆角/线段/椭圆/渐变几何管线现在真实生效）。
- **椭圆/圆 SDF 与图元合批**：新增驱动钩子 `draw_ellipse_fill` / `draw_ellipse_ring`（追加在 `fx_driver_t` 尾部，
  旧驱动缺省 NULL 自动回退）与椭圆 SDF 管线 `pip=5`（1 圆/圆环/椭圆 = 1 四边形且相邻可合批，抗锯齿边缘）。
  修复 `fx_fill_circle` 14 段固定扇 + 每三角形 push/pop clip 导致批拆碎的问题（非 sokol 扇回退也改为一次 clip push
  批完整个扇并按半径自适应分段）；GPU `fx_fill_triangle` 补上缺失的仿射变换与 `fx_fill_quad` sokol 双三角直绘快路径。
  修复 `drv_draw_line_aa` 胶囊半径被写死为 1px（忽略传入线宽 w）的 bug，并新增 `fx_draw_line_width`。
  `fx_draw_arc` 在 sokol 改自适应分段单次 clip push 提交，`fx_fill_arc` 改真圆心扇形三角扇（不再用放射细线模拟，
  大半径无放射缝）。`fx_fill_rect_gradient` 新增 GPU 顶点色插值钩子 `fill_rect_gradient`（单四边形，不走 CPU 像素层）。
- **纹理槽覆盖 bug 修复**：原 `TEX_MAX=256` 单帧超过 256 个不同纹理时覆盖槽位 0，导致前面的图元全部错贴同一张图；
  现 `s_tex` 改按需动态扩容（上限 4096），超限宁可跳过当前条并告警也不覆盖已有槽位。`drv_init` 图像/视图池由 512 扩到 1536
  以容纳缓存淘汰与延迟销毁的临时共存。
- **共享字形图集（透明底文字）+ 文本纹理延迟销毁**：透明底 `FX_TEXT_NOBG` 直接上屏文字改走共享 1024×1024 字形图集
  （槽位固定 + 每帧把本帧用到的字形 RGBA 小位图用 `sg_write_image_transient` 上传到当前轮换槽一次 —— 适配 sokol 非
  immutable 图像 3 槽轮换机制，不占整屏/整图集 CPU 影子缓冲），相邻文字合并成极少 draw call；图集满时整表清空重建防重叠。
  实底文字/离屏文字保留整串缓存（`TC_MAX` 128→512，按使用惰性分配），淘汰 GPU 句柄改为 `sg_commit` 后统一销毁
  （修复一帧画 >`TC_MAX` 个字符串时第 129 个字符串淘汰第 1 个纹理、导致后续命令引用已销毁句柄而叠字/错图的 bug），
  并补 `sg_make_image`/`sg_make_view` 失败保护与 `px_flush` 无效纹理保护。新增 `test/canvas_bench.c` 压测程序与
  `make canvas-bench`（场景 1–6，配合 `FXTK_GPU_BENCH` / `FXTK_STAT`）。
- **实测对比（1280×720，本机 llvmpipe 软件 OpenGL，`FXTK_NOVSYNC=1` 交替 A/B）**：
  多边形+旋转矩形场景 `12.6ms → 7.1ms`（约 -43%），命令 `3 → 2`，像素层上传归零；
  仪表扇/弧场景 `23.4ms → 10.9ms`（约 -53%），顶点由顶爆 `VB_MAX=262144` 截断丢几何降到 `56,782` 完整绘制（命令 2 条）；
  600 条每帧变化的透明底字符串：1 个纹理槽、2 条 draw 命令、整串纹理创建/淘汰均为 0（约 6.7ms/帧）；2500 个加法发光圆粒子约 9.5ms、2 条命令；
  360 个实底变化字符串基线截图大片叠字错图，修复后 20×18 网格完全整齐正确。同机 `stage_show`（2400 粒子+24 圆环+光束+200 HUD 数字）约 10.7ms/帧。
- **MW 多窗口隔离与空闲跳过**：持久画布、像素层纹理、CPU 像素缓冲与清屏标志改为**按窗口 id 槽位隔离**（修复按尺寸共用
  导致同尺寸两窗串画面、切不同尺寸窗触发全局 `s_need_clear` 清掉持久画布静态内容的问题）；窗口销毁/外部销毁通知调用
  `fxtk_sokol_mw_release_canvas` 释放对应 GPU/CPU 资源。新增 `fxtk_mw_current_id`。空闲窗口（本帧无新绘制、已呈现且无
  Expose/WM_PAINT/WM_SIZE/Map 失效）跳过画布 pass、swapchain blit、`sg_commit` 与 `SwapBuffers`（新增 `fxtk_sokol_frame_presented`）。
  `FXTK_MW_MAX` 默认由 8 提至 **16**（`fxtk_mw.h` `#ifndef` 保护，可 `-DFXTK_MW_MAX=N` 一致覆盖后端与驱动）。`docs/multi-window.md`
  修正“剪贴板未实现”等过时描述（驱动已委托 `fx_clip_set/get`）。
- **`fxtk_wm` 增强**：新增 `fx_wm_remove`（销毁隐藏基准画布释放槽位，避免控件池泄漏）、`fx_wm_clear_all`、
  `fx_wm_handle_input(x,y,pressed)`（点击聚焦置顶、标题栏拖动、标题栏不越舞台顶边）；槽位优先复用空槽、setter 检查 `used`、
  `fx_wm_add` 的 `cw/ch` 作为初始尺寸生效；`fx_wm_set_rot` 实装内容仿射旋转（绕内容中心，几何图元参与变换，文字与外框正交）。
  纠正 `window-manager.md` 与 `fxtk_wm.h` 顶部“离屏画布合成”与代码不符的旧描述，明确为按需链接模块（不进默认二进制，保持体积不变）。
- **示例与测试**：新增单窗口演出示例 `examples/stage_show.c`（`make stage-show`）与 12 窗演出示例 `examples/mw_stage.c`
  （`make mw-stage`）；无头测试新增画布 alpha/blend 复位与 `fx_wm` 生命周期/拖动/槽位复用/无控件泄漏断言（`fxtk_wm.c` 纳入
  `TEST_CORE`）；新增 `test/mw_canvas_test.c`（`make mw-canvas-test`）在 X11/GLX 与 **Wine 9.0 WGL**（MinGW 交叉编译 Windows 原生
  `.exe`）下均通过 5 项像素断言；新增 `tools/win_mw_wine_test.sh` 并纳入 `make test-win-wine`。Win32 MW 也补 `WM_PAINT`/`WM_SHOWWINDOW`/`WM_SIZE` 失效通知。
  以上验证图像均经截图或内部帧缓冲回读目视确认正确（舞台发光核心白炽叠加、颜色通道无交换、中文/数字字形完整清晰）。

### 质量闸门与脚本

- 新增 `test/dirty_test.c`（`make dirty-test`）：内存帧缓冲假驱动逐帧比对局部重绘（含移动/改色/显隐/脏区槽满合并）与整帧重绘，
  120 帧逐像素一致；已纳入 `make check`、`make test-asan` 与 CI `selftest`。
- `warnings-check` 升级为阻断式 0 告警闸门（SDL/Sokol 核心驱动与中英文 demo 三组均做**完整编译+链接**，不只 `-fsyntax-only` —— 后者会漏掉
  代码生成阶段才报出的 `-Wunused-function` 与 `-Wformat-truncation`），纳入 `make check` 与 CI；累计清理全部旧有与隐藏告警（含驱动死函数 `px_mark`/`clip_tool`）。
- `Makefile` 统一使用 `$(CC)`，`SOKOL_CORE` 由 `CORE` 自动 `filter-out` 派生消除清单漂移；`headless-canvas` 预编译核心 `.o` 一次复用。
- `tools/golden.sh` 修复 `--tol` 参数解析、改为每次运行独立临时目录（避免共享 `/tmp` 并发碰撞与旧二进制残留），
  核心对象预编译一次复用使画布金图回归从约 66s 降到约 11s。归档 `CMakeLists.txt` 补齐缺失的核心源文件清单。

### 窗口管理优化

- **单窗口桌面行为（`drivers/fxtk_window.c`）**：
  - X11 `fx_win_move` 改为按"根窗口客户区当前位置 → 目标位置"的相对位移移动，消除 reparenting WM 下重复 `move` 的边框偏移累积；与 `fx_win_get_pos` 严格互逆（Xvfb `window_test` 实测 move 偏差 (0,0)、center 偏差 (0,0)）。
  - X11 `fx_win_center` 优先读取 `_NET_WORKAREA`（排除 Dock/任务栏）居中客户区；Win32 `fx_win_center` 按 `MonitorFromWindow` + `rcWork` 在当前所在显示器工作区居中（支持多显示器负坐标，不再局限主屏也不强制夹到 x/y≥0）。
  - 单窗口 `fxtk_sokol_apply_size` 去掉尾部重复的 `fx_repaint()`；全屏 CPU 像素层缓冲 `s_fb` 改为 `push_pixels` 内懒分配（纯 GPU 界面 resize 不再每次 calloc 全屏缓冲）。
- **多窗口后端（`drivers/fxtk_sokol_mw.c`、`fxtk_win.[ch]`）**：
  - 修复销毁窗口后槽位/输入队列未清理导致后续轮次对已销毁 HWND/XID 渲染的问题：所有窗口操作与 `begin/end` 按句柄存活判活保护，对已销毁 id 操作均为安全空操作。
  - 关闭行为从"关任意窗口退出整个程序"改为"关闭单窗只销毁该窗，Esc 或关闭最后一扇窗才退出"。新增公开接口 `fxtk_win_alive(id)`（vtable 尾部追加可选 `alive` 回调，空指针兼容回退），同步中英文 `multi-window` 文档。
  - 槽位复用不漂移：新窗口优先复用已销毁空槽（保持其它窗口 id 稳定），重建时清空对应暂存输入队列；新增常驻测试 `test/mw_lifecycle_test.c` 与 `make mw-test`（已纳入 CI 在 `xvfb-run` 下运行）。
  - Win32 修复：运行时标题改用 `MultiByteToWideChar` + `SetWindowTextW`（修中文标题乱码）；无边框 `resize` 用 `AdjustWindowRectEx` 按实际样式计算；去掉 `WM_DESTROY` 全局 `PostQuitMessage`。
  - Win32 多窗口开启 PerMonitorV2 DPI 感知，`begin(id)` 时按窗口所在显示器 `GetDpiForWindow` 上报 DPI 缩放，并处理 `WM_DPICHANGED` 建议外框调整；X11 多窗口 move/resize/raise 补齐 `XFlush` 即时生效。

### 高 DPI（HiDPI）进一步推进

- **X11 `sokol_app.h` 底层支持 XSETTINGS 读取 `Xft/DPI`**：Xrm 查不到 `Xft.dpi` 时，回退读取 `_XSETTINGS_S<n>` owner 窗口（找不到则根窗口）的 `_XSETTINGS_SETTINGS` 属性，解析类型 0 `Xft/DPI`（值 = DPI×1024），支持大小端与完整越界保护（限定 48–768 DPI，正确跳过 serial 与字符串对齐字段）。Xvfb 实测注入 96/144/192 DPI 分别得到 `dpi=1.00 / 1.50 / 2.00` 与物理帧缓冲 1280×720 / 1920×1080 / 2560×1440；2 倍屏截图布局比例不变且文字锐利；解析函数单独抽取后用 ASan+UBSan 跑了 6 万次截断/变异输入测试无越界。
- **最小窗口尺寸按 DPI 缩放**：X11 `WM_NORMAL_HINTS` 与新增 Win32 `WM_GETMINMAXINFO` 都把逻辑最小 480×272 按 DPI 缩放（dpi=2.0 实测 WM hints `min=960x544`，逻辑最小仍为 480×272）。
- **macOS Retina 鼠标坐标换算**：`fxtk_sokol_handle_event` 在 Apple 平台把逻辑窗口点坐标乘 `sapp_dpi_scale()` 换算为物理帧缓冲像素（与 `sapp_width()` 一致）；X11/Win32 坐标单位本身一致，系数保持 1 不变。

### sokol 底层修改与未用功能裁剪（macOS Metal/Cocoa 完整保留）

- **物理移除后端代码块（`sokol_gfx.h`）**：从上游 28,640 行减至 19,598 行，移除 D3D11、WebGPU、Vulkan、Emscripten 后端实现块；`SOKOL_METAL` 与 `_SOKOL_ANY_GL`（GLCORE/GLES3 共享实现）代码未删改。用 `cc -O2 -DNDEBUG -E -P` 在 Linux gcc 与 MinGW Windows 下验证**裁剪前后预处理器展开代码 100% 逐字节一致**。`sokol_app.h` 同步移除 `__EMSCRIPTEN__` 平台分支并保留 X11/Win32 窗口逻辑。
- **release 默认 `-DNDEBUG` 关闭 sokol 自带调试校验层（`SOKOL_DEBUG`）**：此前 release 未定义 `NDEBUG`，导致每次 `sg_apply_bindings`/`sg_draw`/`sg_update_image` 都跑调试校验分支。开启后仅 `fxtk_sokol_driver.o` 的 `.text` 就从 305KB 降到 132KB（少 173KB）。默认 `Makefile` `CFLAGS`、`build_win_sokol.sh`、skill 的 `build_standalone.sh` 均已加 `-DNDEBUG`；`build_dbg.sh`、`test-asan` 和单元测试目标不带 `NDEBUG`，保留调试校验与 `assert`。
- **最终二进制瘦身实测**：Linux `fxtk_sim` 从 **394,136B 降至 258,952B（253KiB）**（减约 34%，`.text` 从 378KB 降至 247KB）；Windows `fxtk_sokol.exe` 降至 **342,016B（334KiB）**（仅依赖 `opengl32`/`user32`/`gdi32` 等系统 DLL）。随后 v2.5.8 追加 GPU 椭圆 SDF / ADD/MUL 混合 / GPU 渐变钩子后，最终 release 实测 `fxtk_sim` 为 **267,288B（261KiB）**、`fxtk_sokol.exe` 为 **351,232B（343KiB）**，仍只链系统库。
- `Makefile` 驱动对象依赖补上 `$(SOKOL_HDRS)`（修改 sokol 头文件自动重编驱动对象）；`LOCAL-CHANGES.md` 已更新全部本地修改条目、当前行号与验证记录。

### Rust 支持（`bindings/rust/fxtk`，完整模块化绑定）

- 新增零 crates.io 依赖的 Rust 绑定 crate `fxtk`（`version = "2.5.8"`，edition 2021）：纯 `std` 的 `build.rs` 按 Cargo 目标三元组串行调用系统 `cc`/`ar` 把 C 核心、sokol 驱动与自带 `rust_shim.c` 外壳编成静态库链接，离线可构建；C 侧 `SOKOL_NO_ENTRY` 关闭 `main`，入口完全来自 Rust `main()`。
- **模块化 API 覆盖**：拆分为 `attr`/`widget`/`image`/`svg`/`draw`/`win` 模块；提供 `WidgetKind`/`FlexDir`/`FlexJustify`/`FlexAlign`/`TabSide` 类型枚举，全部标准与扩展控件构造函数（按钮/标签/滑条/进度/复选/输入框/面板/页签/画布/网格/滚动容器/图片/列表/下拉），`Image` 引用计数+控件挂载生命周期（先 drop 用户句柄不释放仍在显示的图片，控件删除自动解除挂载后才释放）、`Svg` 独占 RAII 自动释放、完整画布绘图（含文字测量、多边形切片、仿射栈、裁剪、贴图）、flex 与桌面窗口 `fx_win_*` 封装。
- **FFI 与回调安全**：`FxAttr` 由 C 属性函数构造、`FxAttr` 布局与 `FX_W_*` 枚举由 C 垫片给出并经单测断言一致；临时 `CString` 保活到 C 拷贝完成（修掉了测试抓出的提前释放悬垂 bug），`grid` 名称钉入全局；回调闭包带 `gen` 代号与 C 侧槽位判活守卫，先移出再 `catch_unwind` 执行，支持闭包内重入换回调不被旧闭包覆盖、panic 不跨 FFI 展开且闭包保留可继续触发；`Widget::delete()` 在删除前收集**整棵子树**指针清理所有后代闭包与图片挂载引用；外部 C 路径直接删控件时守卫拦截旧闭包并清除残留条目，绝不在复用槽位上串回调。
- **验证**：
  - `cargo test --offline` **11 项无头单测全过**（测试间共享池互斥锁），`cargo clippy --all-targets -- -D warnings` **0 告警**。
  - 两个示例 `examples/demo.rs` 与 `examples/gallery.rs` 在 Xvfb 下实测：`demo` 模拟点击触发按钮闭包（按钮变"点了 1 次"）后截图成功；`gallery` 自动点击列表第 2 项触发 `on_select` 闭包并断言标签为 `List picked idx=1`，截第 0 页图后切页到第 1 页（SVG、图片控件与贴图、flex 排列）截第 1 页图，最后经 `fxtk::quit()` **正常退出主循环（exit 0）**，三张截图均经目视检查布局整洁无遮挡。
  - **Windows GNU 交叉验证**：用 `x86_64-w64-mingw32-gcc` 将 `build.rs` 的全部 C 源与垫片以 `-Wall -Wextra` 编译打包并用 `build.rs` 的 Windows 链接库列表链接成 `.exe`（仅依赖系统 DLL）；顺带修掉 MinGW 独有的 `fxtk_backends.c` Windows 分支 `snprintf` 多传一个空参数导致的 `-Wformat-extra-args` 告警。本机 Rust Windows std 目标因下载 `static.rust-lang.org` 超时未装上，完整 Rust `.exe` 交叉链接未在本机执行。
  - **macOS/MSVC 边界**：`build.rs` 在 macOS 或 MSVC 目标下给出明确错误说明而不静默产出错误产物（fxtk 自定义驱动为 GLSL 330 GLCORE，sokol macOS Metal 代码保留但驱动需 Metal 着色器适配）。

### Skill 强化（`skills/fxtk-gui`）

- **修正多处会误导模型的旧内容**：旧独立 `gcc` 命令手抄核心源清单漏掉 `par/gesture/flex/svg` 四个模块（链接必败），改为
  `build_standalone.sh` 与 `Makefile` 同源自动发现 `fxtk*.c`（排除 `fxtk_font.c`）；面板不再写成 `grid("name")` 属性定位；
  明确下拉选择回调同样走 `fx_list_set_cb`（不是虚构的 `fx_drop_set_cb`）；明确 `fx_set_title` 不会改写输入框显示文本。
- **补齐模型高频踩坑规则**：子控件 `pixel`/`PIXEL` 坐标是**叠加父控件左上角的偏移**而非窗口绝对坐标（参考模板首次渲染实测抓出并修正）、
  五参数 `grid("g", r1, c1, r2, c2)` 1-based 行列切片（警告单参数 `grid("g")` 的 0 下标退化）、`grid` 管理器 `line()`=行数/`row()`=列数、
  头插链表导致的逆创建层叠与 flex `items` 顺序、`fx_wptr` 删除宏用法与回调内延迟删除、不存在的单参数 `fx_<kind>_new` 幻觉黑名单。
- **参考与自检升级**：`ref_app.c` 去掉旧版本兼容宏守卫；新增覆盖 `960×600` 自定义设计稿/`PIXEL`/`grid`/`tab`/`list`/`drop`/图片/延迟删除的
  `ref_layout.c`；新增 `tools/check_skill.py` 自动校验 `SKILL.md` 符号存在性、固定参数函数调用参数个数、`FX_*` 常量与反例列表（含负向注入测试验证），
  `verify.sh` 升级为整个构建 0 告警门禁 + `build_standalone.sh` 独立构建验证 + `--run` 自动调用 `xvfb-run` 的真实 GL 2 秒帧循环自检
  （无显示无 Xvfb 时如实报 `[N/A]`）。纳入 `make skill-check`、`make check` 与 CI。

## v2.5.6（脏区局部重绘 + 按需批缓冲 + 质量闸门）

> 核心 API 语义未改。这一版补"可验证性"（质量闸门/文档一致性），并完成渲染正确性、
> 吞吐、内存与 HiDPI 四方面的优化；脏区重绘恢复有逐帧像素 A/B 兜底。

### 新增

- **类型化坐标宏 `PIXEL(x1,y1,x2,y2)` / `PCT(x1,y1,x2,y2)`**：字面量坐标不再经过运行期
  `sscanf`，参数个数写错在编译期就失败（字符串误传至少触发 `-Wint-conversion`，建议开 `-Werror`）；
  字符串版 `pixel()/percent()` 保留给动态坐标。
- **坐标解析失败/越界告警**：`pixel()/percent()` 现在走 `fx_log(FX_LOG_WARN, ...)`，不再静默
  退化成 0 坐标（写错一个逗号，以前只能在屏幕上用肉眼找）。
- **`make check` 质量闸门**（CI 也跑）：
  - `tools/check_symbols.py`：公开头文件的每个声明必须在【两种字体后端】里都有实现
    （此前 `fxtk_font_height` 声明了但没人实现，一调用就链接失败）；
  - `tools/check_version.py`：`fxtk.h` / `CHANGELOG` / `README` 三处版本号一致；
  - `tools/check_modes.py`：git 索引里所有 `*.sh` 必须是 100755。
- **`make test-asan`**：ASan+UBSan 跑无头测试两遍（含 leak 检测），CI 里真正执行 ——
  此前 README 写着 "ASan+UBSan 干净"，但 CI 从未跑过 sanitizer。
- **补上 `fxtk_font_height()`**：SDL_ttf 与 stb_truetype 两个文本后端都实现（返回行高像素）。

### 修复（都由新闸门抓出，不是"顺手改"）

- **stub 后端 `fx_file_read()` 未补 `'\0'`**：真实文件系统分支分配 `size+1` 并补零，stub 分支
  只分配 `size`；`fx_prefs_load()` 把返回缓冲区当 C 字符串读，于是读越界 1 字节。
  ASan 接入 CI 后第一个报的就是这个 `heap-buffer-overflow`（`fxtk_backends.c:773`）。
- **`skills/fxtk-gui/verify.sh` 缺可执行位**：上一轮"全部 18 个 `*.sh` 已置 100755"漏掉了它，
  新加的 `check_modes.py` 第一次运行就抓到。

### 性能与内存（本轮）

- **恢复脏区局部重绘**：`fx_repaint_rect` 不再一律退化为整帧重绘。A/B 逐帧验证（370 帧：
  波形/点击/滚动/焦点光标/画板）整帧与脏区**逐像素一致**；压测页整帧==脏区。
  排查中修掉两处真实根因：① tab 绘制子页时把裁剪重置成自身整 rect，脏区外控件被无擦除重画、
  AA 文字逐帧叠加变深；② 脏区消费循环边迭代边被回调追加，导致同一画布一帧被画多次、相位超速
  （压测页 `t` 快一倍）。改为消费前快照、重绘期新标脏归入下一帧。`FXTK_FULL_REDRAW=1` 可退回旧行为。
- **图元级裁剪 early-out**：渐变/圆/多边形/图片在完全移出裁剪区时直接返回；CPU 逐像素的图片与
  多边形只遍历裁剪区内的部分（多边形扫描线改为栈缓冲，常规不再每次 malloc）。
- **热路径消除隐藏开销**：`isqrt` 由 16 轮二分改为查表（圆角逐行内缩 `round_cut` 曾占软件路径 26%）；
  `fx_rect_dbg` 的 `getenv("FXTK_RECTDBG")`（每次填充都扫 environ，压测中被调用数百万次）与
  列表行高的 `getenv("FXTK_COMPACT")` 改为首次缓存。1080p 压测 110→129 fps（+17%）。
- **内存占用**：sokol 驱动顶点/索引缓冲由静态预分配（26 万顶点 9MB + 52 万索引 2MB）改为
  **按需增长**（初始 16k 顶点 / 32k 索引，帧内不够才翻倍、GPU 缓冲同步重建，硬上限不变）。
  二进制 BSS 由 16.1MB 降到 2.9MB，GL 批缓冲由 11MB 降到约 0.7MB 起步；渲染逐像素不变。
- **构建提速与 CI**：demo/lua 目标改为 `build/` 下 `.o` 增量构建（仍 `-Os -flto`，产物字节一致）；
  CI 增加模块自检（par/uiscale/gesture/flex/svg）与裁剪一致性检查 `trim-check`，并复用 Makefile
  的源清单替代 YAML 手抄；`clean` 补全遗漏产物。
- **autotrim 修复**：正则 `\${sym}_p?\(` 匹配不到常用写法 `fx_button_new(`，会把**用到的控件也裁掉**
  （能编出但界面空白）；改为 `\${sym}(_p)?\(`。另修 `FXTK_WIDGET_TAB=0` 时 `fxtk_anim_reset`
  裸引用 tab 动画槽导致编译失败。示例裁剪实测 -11.4% 体积。
- **HiDPI 字号**：几何按物理像素放大而字号是绝对像素、不乘 dpi，200% 缩放下文字相对过小。
  两个字体后端统一「设备字号 = 逻辑字号 × dpi」（测量与绘制共用），`dpi=1` 时逐字节不变。
  顺带修复 `FXTK_WIN` 在窗口创建后才解析（此前无效），新增 `FXTK_DPI` 诊断钩子。

## v2.5.5（统一滚动：容器/列表/下拉/输入框/画布同一套引擎 + 触摸屏拖动）

> **核心仍是 fxtk-pc-v2.5（C99，`FXTK_VERSION` = 2.5.5）。** 旧 API 全部保留（`fx_scroll_update` /
> `fx_scrollbar_draw` / `fx_set_scroll` / `fx_scroll_content` / `fx_wheel_take`），语义向后兼容。
> 本版把"滚动"从四套各写各的实现收敛成一套状态机，并补上触摸屏拖动/惯性。

### 新增

- **统一滚动引擎（内部 `fxtk_scroll_step`）**：滚动容器、列表/下拉、输入框、自绘画布共用同一套
  `off/tgt/vel` 状态：像素偏移、每帧 35% 缓动、滚轮增量 1:1、边界夹取、整数偏移不变时不重绘。
- **新公开滚动 API**：`fx_scroll_offset` / `fx_scroll_max` / `fx_scroll_view_h` / `fx_scroll_to`（缓动）/
  `fx_scroll_set`（立即）/ `fx_scroll_by` / `fx_scroll_to_top` / `fx_scroll_to_bottom`。
- **统一滚动条**：所有可滚控件同一套几何（宽 3px、滑块最小 20px）与配色（`FX_TOK_SCROLL_TRACK/THUMB`）；
  滑块在容器/列表/下拉/输入框/画布上都能鼠标拖动；`fx_scrollbar_draw` 在画布回调里自动切局部坐标。
- **滚动容器**：内容高可省略（按子控件包围盒自动推导）；自带滚轮与滚动条拖拽，不再需要应用写滚动代码。
- **列表/下拉**：从"行号×行高"改为像素偏移（首行 + 亚行余量渲染），滚轮/滚动条拖动/触摸拖动与滚动页手感一致；
  下拉弹层初始偏移定位到选中项前一行。
- **输入框**：滚轮、滚动条拖动、光标跟随、拖出边界自动滚动统一走引擎。
- **触摸屏拖动滚动**：按下记录候选，移动超过 8px 才接管（不影响点击/轻点回调）；1:1 跟手，
  松手按 0.92/帧摩擦做惯性（±90px/帧封顶），到边界即停。
- **触摸屏检测与开关**：`fx_touch_capable()` / `fx_set_touch_mode(-1 自动 / 0 关 / 1 开)` / `FXTK_TOUCH=1`。
  Linux 看输入设备 `INPUT_PROP_DIRECT`（触摸板是 POINTER，不会误判），Windows 看 `SM_MAXIMUMTOUCHES`；
  桌面无触摸屏时鼠标拖动保持旧语义（框选/拖控件/画笔画线）。
- **Lua 绑定**：同步暴露上述新滚动 API 与触摸开关（`fx_scroll_offset/max/view_h/to/set/by/to_top/to_bottom`、
  `fx_touch_capable/fx_set_touch_mode`）。

### 修复

- **滚动状态池只用了 8 个槽**：`scroll_state()` 申请/查找都硬编码 `i < 8`，而池实际是
  `FX_MAX_SCROLL_STATES`（PC 64），第 9 个并发滚动控件会被误判"池满"并退化成无缓动；现在用满全部槽位。
- **画布里的滚动条画到屏幕外**：`fx_scrollbar_draw` 在画布回调（局部坐标）里又叠加了一次画布原点，
  导致滚动条不可见；现在按当前是否在画布回调自动选择局部/绝对坐标。
- **列表/下拉滚动与滚动容器不一致**：旧的"行号×行高"跳行滚动无法复用缓动/惯性/滚动条拖动，
  已改为统一像素偏移（拖动时可见"半行"过渡，与滚动页一致）。

## v2.5.4（Lua 绑定：C 核心 + 同构 Lua 语法 + 12 页 Lua 演示）

> **核心仍是 fxtk-pc-v2.5（C99，`FXTK_VERSION` = 2.5.4，控件/绘制/输入/后端语义未改）。**
> 本版只新增可选 Lua 绑定层、Lua 语法层、Lua 演示与构建/测试入口。

### 新增

- **Lua 5.4 绑定（`bindings/lua/fxtk_lua.c`）**：把 `fxtk.h` 的主要公开 API 注册为 `fxtk.core`。
  - 控件句柄用 lightuserdata；图片/SVG 用带 `__gc` 的 full userdata。
  - C 回调经 `fxtk.cbs` 注册表 + trampoline 转成 Lua 函数；列表选择回调额外传 index。
  - C 的多输出参数改为 Lua 多返回值（`fx_widget_rect` / `fx_canvas_size` / `fx_touch_state` /
    `fx_last_key` / `fx_gesture_poll` / `fx_image_size` 等）。
  - 绑定层补充 `fx_image_fill` / `fx_image_line` / `fx_image_get_px` / `fx_image_size` 便捷函数。
- **Lua 5.4.6 vendored**：`third_party/lua/`（只保留 `src/`，排除 `lua.c`/`luac.c`），
  编进 exe，无系统 liblua 依赖；附 `third_party/lua/LICENSE`。
- **Lua 语法层（`lua/fxtk.lua`）**：与 C 属性宏同名的 `pixel/percent/grid/title/call/page/...` 构造函数；
  `install_globals()` 安装 `fx_*`、`fxtk_*`、`FX_*`，C 示例可逐行平移。
- **Lua 演示 `demo-lua/app.lua`**：12 页（波形/图形/控件/图片/3D/输入/画板/键鼠/压测/滚动/组件/粒子），
  页布局与 C 版 `app.c` + `app_desktop.c` 对齐；另附 `hello.lua` 最小冒烟。
- **宿主**：`drivers/main_lua.c`（sokol 窗口）、`demo-main/test/lua_host_sdl.c`（SDL dummy 无头，
  支持脚本/帧数/页/截图参数）；`demo-main/Makefile` 新增 `lua`、`lua-sdl`、`lua-test`。
- **通用 runner（`fxtk_lua_runner`）**：`make lua` 的主产物（`fxtk_lua` 是同一程序的兼容符号链接）。
  脚本在**运行时加载**：`./fxtk_lua_runner` 跑当前目录 `app.lua`，也可传脚本 `my.lua` 或目录
  `my_app/`（自动取 `my_app/app.lua`）；**改脚本不需要重新编译**，只有改 C 绑定/核心才要重编。
- **Windows**：`demo-main/build_win_sokol.sh lua` 产出 `dist/win_sokol/fxtk_lua.exe` +
  `fxtk_lua_runner.exe`（同一份 exe，内嵌 Lua，单 exe）。
- **文档**：`docs/lua.md`、`docs_en/lua_en.md`；中英文 README 增加 Lua 章节、构建命令、目录与验证边界。
  版本统一标为 **2.5.4**（仍属 2.5 线；Lua 绑定是可选层，核心语义不变，不另起 2.6 版本号）。

### 修复

- **直接调用 `fx_touch_press/release/move` 时 `fx_touch_state` 坐标不更新**：无头测试/脚本直接注入触摸后，
  列表等依赖 `fx_touch_state` 的回调拿到的是旧坐标（-1,-1），点击列表不触发选择。现在三个注入函数
  同步 `s_last_tx/s_last_ty`（不改 `s_touch_prev`，避免 `fx_poll` 把驱动未按误判为抬起）。
  这是绑定测试暴露出的真实边界，C 版行为只在直接注入时受影响。

### 验证

- `make -C demo-main lua`、`make -C demo-main lua-sdl`、`make -C demo-main lua-test` 通过。
- `lua_test.lua` 覆盖属性/控件/回调（含列表 index）/画布/图片/列表/flex/SVG/文件/手势/删除搜索。
- 无头截图与 C 版同页逐像素对比（1280×720、30 帧、SDL dummy）：控件/图片/输入/画板/滚动/组件页
  **各仅 1 像素差异**；波形/图形页约 1000 像素（帧相位/浮点 sinf）；键鼠/压测/粒子/3D 为动态页不做像素断言。
- `./build_win_sokol.sh lua` 交叉编译通过，产物 610.5 KB，依赖仅 Windows 系统 DLL。
- **合并到主线后的复核**：`make lua` / `make lua-test` / `make test`（真 + stub）/ `make uiscale-test` /
  `make golden`（10/10 容差 0）/ `check_api_docs.py` 全过；Xvfb + sokol 窗口跑 `fxtk_lua` 第 3、4 页截图正常；
  `ldd demo-main/fxtk_lua` 只有 libX11/libXi/libXcursor/libGL 等系统库（**无 liblua**）；
  `build_win_sokol.sh lua` 本次实测产物 612.5 KB，依赖仅 Windows 系统 DLL。
- **通用 runner 复核**：Xvfb 下验证三种入口都渲染正常（截图 1280×720）——
  `fxtk_lua_runner`（当前目录 `app.lua`）、`fxtk_lua_runner /tmp/lua_runner_app/`（目录参数 → `app.lua`）、
  `./fxtk_lua`（兼容名，默认 `demo-lua/app.lua`）；Windows 交叉编译同时产出
  `fxtk_lua.exe` 与 `fxtk_lua_runner.exe`（各 612.5 KB）；发布包 linux tar / win zip 均已含 runner。

### 边界（如实写）

- Lua 是绑定层，不是把 C 核心改写成 Lua；热路径有一次跨语言调用开销，演示对粒子（4000）与
  压测动态控件（1200）做了封顶。
- 没有把 `demo-main/raymarch.c` 的 CPU 光追移植到 Lua：3D 页在宿主有 GPU raymarch 钩子时用 GPU，
  否则画 Lua 回退动画。
- 无头 SDL 宿主编译期定义 `FXTK_LUA_NO_WINAPI`，`fx_win_*` 为桩；sokol/Windows 版链接真实窗口实现。
- 未覆盖：Lua 协程与绘制回调混用、脚本热重载、输入法全链路、多 Lua state。

## v2.5.3（语法优先的 README + ESP32 下线 + 多窗口缩放修复 + 设计稿坐标 API）

> 复核：`make test`（新增第 18 节：文字底色契约）、`make`（sokol demo 编译通过）、
> `make golden`（GOLDEN_SKIP_DEMO=1，10/10 容差 0）、Xvfb + `import` 截图对比（控件页标签白底消失；
> 多窗口窗口从 640x360 连续改 40 个尺寸再回原尺寸，内容始终铺满、无黑带、无崩溃）。

### 新增

- **设计稿坐标空间 API（v2.5.3）**：`pixel()` 的名字容易让人以为是设备像素，现在把它明确成"设计稿坐标"并且可以换稿：
  `fx_set_design_pixel(w,h)` / `fx_get_design_pixel(&w,&h)`。默认仍 480×272（行为零变化）；
  换稿时启动阶段调一次 `fx_set_design_pixel(1280,720)`，之后所有 `pixel()` 坐标直接按 1280×720 量，
  不用手算系数；文字/控件缩放（`fxtk_ui_scale`）同步以设计稿宽为 100%，不会出现"控件缩了、字没缩"。
  设计稿状态放在 backends 层（`fx_design_w/h`）：`fx_ui_scale_for()` 在只链接 backends 的
  `uiscale_test` 里也要读它，不能让 backends 反向依赖核心符号。

### 文档

- **README 重写：以属性宏语法为第一卖点**。开头即"一个控件就是一行"的可运行片段 + 属性速查表 +
  "为什么用属性宏"的取舍说明；旧的版本更新流水账收回 `CHANGELOG`，首页只留定位、能力、构建、边界。
- **ESP32 下线**：删除 README 中的 ESP32 徽章/目标/构建/验证描述，明确写"v2.5.3 起停止支持"；
  删掉 CI 的 `esp32-smoke` job 与 `make esp32-smoke` 目标；`tools/esp32_smoke.sh`、
  `components/fxtk/CMakeLists.txt` 标注为"仅历史存档"（后者清单已过期，不可直接用于 IDF 构建）。
- 修正文档里的**幽灵 API**：`docs/api.md`、`docs/syntax.md` 曾出现不存在的 `x()/y()/w()/h()`
  属性，统一改成真实的 `pixel(...)` / `percent(...)` / `grid(...)`。
- 英文 README 同步重写（语法优先、去掉 ESP32、版本号对齐）。

### 修复

- **版本号漂移**：`fxtk.h` 的 `FXTK_VERSION` 一直是 `2.4.4`，而 README/CHANGELOG 已到 2.5.2 ——
  `tools/package_release.sh` 正是从这个宏取版本号，打出来的包会标错版本。现统一为 `2.5.3`。
- **标签/复选框文字带底色方块**：`fxtk_draw_label` / `fxtk_draw_checkbox` 在控件未显式 `color()` 时，
  用 `fx_get_bg()` 的窗口底色先铺一块矩形再画字；面板/卡片/画布底色与窗口底色不一致时，
  文字周围会露出一个方块（README 截图里"颜色选择器/背景"周围那圈浅灰就是它）。
  现改用 v2.5.1 就引入的 `FX_TEXT_NOBG`（只画字形、不铺底），显式 `color()` 的色块标签行为不变。
- **标签文字越界**：居中对齐/右对齐时若文字比控件宽，起始 x 会算成负数、画到控件左边外面；
  现在裁到控件左边界。
- **多真实窗口（FXTK_MW）外部缩放后内容缩在左下角、其余区域全黑**（用户截图复现）：
  X11 后端从未处理 `ConfigureNotify`、Win32 从未处理 `WM_SIZE`，所以用户拖边框/最大化窗口后
  `W[id].w/h` 仍停在创建值 —— 驱动继续按旧尺寸设置 GL viewport（GL 原点在左下角），
  新暴露区域自然是黑的。现在两个后端都同步客户区尺寸；`fxtk_sokol_apply_size()` 的多窗口分支
  补上 `fx_layout()` + `fx_repaint()`（单窗口分支一直有，多窗口分支漏了）,
  这样即使应用不逐帧换根，缩放后下一帧也会按新尺寸重排重绘。
- **多窗口尺寸缓存满后泄漏/抖动**：canvas 与 framebuffer 的 24 槽缓存原来"满了就不入缓存"，
  帧缓冲指针直接丢失（连续缩放泄漏），画布则留在旧槽上原地重建。现在两者都按 LRU 淘汰并释放旧资源，
  连续 40 次缩放后回到原尺寸仍能命中缓存。
- **交互 demo 布局越界**：`examples/mw_interactive.c` 的"关闭此窗"按钮写在 y=286..322、
  "events" 标签写到 y=276，超出 480×272 设计区 —— 按钮永远画不出来、标签被窗口下沿切掉。
  已移进设计区（关闭按钮与复选框同一行），并重新生成 `docs/mw_interactive.png`。

### 测试

- `headless_test` 新增第 18 节"文字底色契约"：透明标签必须向字体层传 `FX_TEXT_NOBG`，
  显式 `color()` 的标签必须仍用自身底色 —— 把这次修复钉成回归，不再靠截图肉眼比对。
- `headless_test` 新增第 19 节"设计稿坐标空间"：默认 480×272；同一个 `pixel("0,0","240,136")` 控件在
  设计稿改成 960×544 后物理宽度约减半（241→121，证明 pixel 是设计坐标而非设备像素）；非法尺寸（1×1）
  被忽略且不会除零。
- 多窗口缩放走 **Xvfb + xdotool** 人工回归（未进 CI，因为需要 X）：`xdotool windowsize` 连续改 40 个
  尺寸 → 截图检查内容铺满；再缩回 640x360 验证缓存复用；同时复测 demo 自带 `Resize controls +40`。

## v2.5.2（多窗口输入闭环 + 多根控件树 + 交互 demo）

> 复核：`make test` / `make -C demo-main mw_interactive` / `make golden`（GOLDEN_SKIP_DEMO=1）；
> 交互 demo 已用 Xvfb + xdotool 自动化验证按钮/复选/滑杆/键盘/右键菜单/窗口 raise·move·resize。

### 新增

- **多真实窗口输入闭环（FXTK_MW）**：X11（Button/Key/Motion/Wheel）与 Win32（WM_*）原生事件按窗口暂存，
  在 `fxtk_win_begin()` 投递给 `fxtk_sokol_driver` 的输入队列，`fx_poll()` 后控件层即可收到鼠标/键盘。
  驱动新增内部注入接口：`fxtk_sokol_input_touch/touch_move/wheel/key/right_click`（声明在 `fxtk_mw.h`）。
- **多根控件树**：`fx_root_new()` / `fx_root_select()` / `fx_root_active()` —— 每扇窗一棵独立控件树，
  单窗口应用不受影响（缺省根仍是 `&s_root`）。
- **交互 demo**：`examples/mw_interactive.c` + `make -C demo-main mw_interactive`（一键构建）；
  含按钮/复选框/滑杆/文本框/右键菜单 + 窗口 raise/move/resize。
- 文档：`docs/multi-window.md` 补输入与多根用法、限制更新；`docs/syntax.md`（属性/回调/布局优先级规则）；
  README 增 "当前定位/适用边界/已知限制/AI 验证边界"。

### 修复

- 输入事件曾是全局队列：一帧轮询多扇窗会把 A 窗 press/release 串到 B 窗（表现为"点了没反应"）；
  现按窗口暂存 + 每次只投 1 个 touch 事件，其余下帧投递。
- 连续 mousemove 会让键盘事件饿死（flush 被 touch 残留阻塞）；现键盘/滚轮/右键始终投递。
- `fx_root_select()` 每帧调用会清 `s_pressed`/`s_focus`，导致跨帧点击和键盘输入丢失；已改为保留状态，
  只按"是否属于当前根"过滤。
- 右键菜单原本在窗口轮询切换时被立即关闭；现记录 owner root，只在该窗绘制，切到别的根时才收起。

## v2.5.1（代码审查缺陷修复）

> 依据第三方代码审查报告逐项修复（H1/H2/H3/M1–M5/L1–L3）。
> 复核：`make test`（新增第 17 节：只读+剪贴板 / Shift+字母 / SVG 属性边界 / 池耗尽回归）、
> `make golden`（GOLDEN_SKIP_DEMO=1）、sokol 与 SDL 两个 demo 均编译通过、MV 示例实测无文字色块。

### 高优先级（可复现）

- **H1 只读输入框可被 Ctrl+V 绕过**：`fx_poll` 键盘分支补 `!ro`，与 Ctrl+X/右键菜单统一；
  回归用例：只读框注入 Ctrl+V 后内容不变。
- **H2 SDL 后端把 Shift+字母当 Ctrl 快捷键**：核心快捷键判断改为只认 `mod & 1`（Ctrl 位），
  SDL 驱动伪快捷键事件也只由 `mod & 1` 触发；Shift 位（bit1）只用于选区/光标语义。
  回归用例：Shift+V 不再粘贴、后续普通字符仍能输入。
- **H3 离屏画布文字变实心色块**：
  - `fxtk_font_stb.c`：透明底像素改为「前景色 RGB + alpha=0」；离屏路径按 `fxtk_put_px_alpha()`
    做 src-over 混合（此前直接写 RGB，把 alpha 丢掉）；
  - 新增 `fxtk_put_px_alpha()`（`fxtk_draw.c`）；
  - `fxtk_font.c`（SDL）实现透明底：保留 alpha、纹理 `BLENDMODE_BLEND`、离屏按 alpha 混合；
  - `fx_draw_text()` 默认背景统一为 `FX_TEXT_NOBG`（SDL 版此前是黑底，与 sokol 不一致）。

### 中优先级

- **M1 SVG 属性越界**：`sv_attr/sv_num/sv_attr_str/sv_transform/sv_style_from_tag` 全部带元素区间
  `[tag,end)`，`memcmp` 限定搜索；前一个图元不再继承后一个图元的属性。回归用例已加。
- **M2 list/drop 条目字符串泄漏**：`fxtk_extra_forget()` 回收槽位前 free `items[]`；
  弹层槽（owner!=0）的别名指针不重复 free，属主槽先关弹层断别名。
- **M3 池耗尽时 `fx_drop_new_p/fx_list_new_p` 空指针崩溃**：工厂判空返回 NULL。回归用例已加。
- **M4 文本纹理缓存 key 截断**：sokol 字体用 64 位 FNV 定长键；SDL 字体改为保存完整字符串 + 哈希比较；
  长前缀字符串不再串图。
- **M5 动画槽不随控件销毁回收**：新增 `fxtk_anim_forget()`，`unlink_free()` 里与
  `fxtk_extra_forget` 一起调用，清按钮/进度/标签页三组槽位。

### 低优先级 / 测试

- **L1 `fx_path_join()` 截断返回 -1**（原返回正数被误判成功）；内部两处调用改为 `< 0` 判失败。
- **L2 Win32 并行 for**：记录实际创建线程数，只 join 已创建的句柄；并 memset 句柄数组。
- **L3 无头测试临时目录**：Windows 用 `GetTempPathA`，POSIX 用 `TMPDIR`，默认 `/tmp`；
  打印实际目录，Windows 本地三项误报消除。

## v2.5（后端升级 + 单窗口行为 + 多真实窗口）

> 复核方式：`make` + `make test` + `make fxtk_sim_en` + `make window-test` + `make golden`（无头金图用 `GOLDEN_SKIP_DEMO=1`）。

### 新增：多真实窗口后端（独立分支 `feat/multi-window`）

- 新增 `drivers/fxtk_win.[ch]`（后端无关 façade vtable）、`drivers/fxtk_sokol_mw.c`（X11 GLX + Win32 WGL）、
  `drivers/fxtk_mw.h`、`drivers/fxtk_mw_gl.c`；`fxtk_sokol_driver.c` 增加 `FXTK_MW` 多窗口模式
  （每窗口画布/帧缓冲缓存、按尺寸选择、关闭 vsync）。
- 能力：N 个原生窗口、每窗口独立尺寸、窗口移动/缩放/置顶、无边框标志、UTF-8 标题、
  屏幕尺寸查询、客户区偏移查询（Win32 扣标题栏，X11 返回 0）。
- 已知边界：X11 only、主屏、最大 8 窗口、输入事件未转发到控件层、真 HiDPI 未验证；
  多窗口串行 Swap 必须关闭 vsync。
- 文档：`docs/multi-window.md`；参考实现：MV 仓库 `mv/pv/v2/single/`（6 窗口、81 句画面、全片 212s）。
- 该后端不改变默认单窗口路径与产物体积（未引用时链接器会剥掉）。

### 新增：单窗口桌面行为（`drivers/fxtk_window.c`）

- **★ 边界先说清：这是「单窗口」行为，不是多窗口。**
  sokol_app 是单窗口设计（全局状态 + 一次 `sapp_run`），**多窗口必须换掉平台层**。
  但它对外暴露了**原生窗口句柄**（`sapp_win32_get_hwnd` / `sapp_x11_get_window` /
  `sapp_macos_get_window`），所以「改窗口样式 / 挪窗口 / 置顶」这类**单窗口**动作
  不必换后端。真正被卡死的只有多窗口 —— 这一条此前在外部分析里被误判成「都做不了」。
- 新增 8 个 API（`fx_win_available` / `set|get_borderless` / `set|get_always_on_top` /
  `move` / `get_pos` / `center` / `drag_begin`）+ 回查用的 `fx_win_get_decorated`。
  X11 与 Win32 两套实现；其它平台（含 SDL 遗留后端）为**安全空操作**，返回 0 不崩。
- **体积代价：0 字节。** 演示仍为 385,912 B（与改动前逐字节相同）——
  未调用 `fx_win_*` 时整个模块被 `--gc-sections` + ICF 剥掉，**用了才付**。
- **实测结论（本机 GNOME Shell/mutter + XWayland 1920×1080，装饰高 38px）**：

  | 行为 | 结果 | 验证方式 |
  |---|---|---|
  | 置顶 | ✅ 生效 | 回查 `_NET_WM_STATE_ABOVE` |
  | 移动 | ✅ `fx_win_move(120,90)` 实测精确 `(120,90)`，偏差 (0,0) | 回查窗口坐标 |
  | 居中 | ✅ 期望左上角 `(760,371)` 实测 `(760,371)`，偏差 (0,0) | 按屏尺寸反推 |
  | 去标题栏 | ⚠️ **`_MOTIF_WM_HINTS` 无效**（连 unmap+map 都不行） | 回查 `_NET_FRAME_EXTENTS` |

- **去标题栏那条不是本模块的 bug**：mutter 走客户端装饰，就是不认 motif hints。
  因此 `fx_win_get_decorated()` 存在的意义就是让调用者能**回查验证**，而不是只能
  听返回值 —— 这正是 v2.4.5 那条「别把没验证的写成已修」的落实。
  自检把它归为 `[ENV]`（环境限制）而非 `[FAIL]`，并注明在 xfwm/openbox/KWin 等
  支持 motif hints 的 WM 上应走 `[PASS]`。

### 排查中挖出的两条使用铁律（已写进 `test/window_test.c` 文件头）

1. **别在 `init_cb` 里操作窗口。** 窗口刚 map，WM 还在做初始摆放，会把你的
   move/置顶**覆盖掉**。实测同一份 `fx_win_move(120,90)`：`init_cb` 里调 →
   停在 WM 摆的 `(760,423)`；延迟若干帧 → 精确落在 `(120,90)`。
2. **EWMH 请求（`_NET_WM_STATE` / `_MOTIF_WM_HINTS` / `_NET_WM_MOVERESIZE`）必须给 WM 留处理时间。**
   这些是发给 WM 的 ClientMessage，由 WM 事件循环**异步**处理；而 `XMoveWindow`
   直接落 X 服务器。无 vsync 时帧间隔只有几毫秒 —— 隔 3 帧就回查会拿到**假的 FAIL**
   （实测「置顶」就是这样被误判过一次）。间隔要按**时间**留，不能按帧数。

### 顺带修掉两处自己踩的坑（注释里都记了，免得后人再踩）

- **`MotifWmHints` 必须用 `uint32_t[5]` 而非 `unsigned long[5]`**：LP64 上 `long` 是
  8 字节，而 `XChangeProperty(format=32)` 按**连续 32 位单元**读取 → 整份 hints 错位，
  表现是「设了跟没设一样」。
- **`DisplayWidth(d, n)` 的 `n` 是屏幕*索引*，不是 `Screen*`**：要按 `Screen*` 取值
  得用 `WidthOfScreen` / `HeightOfScreen`（编译器报错时建议的 `XWidthOfScreen`
  **并不存在**，别被带偏）。

### 体积：stb 编解码改为编译期可选（含一次「我自己测错了」的更正）

- 新增 `-DFXTK_NO_STB_IMAGE` / `-DFXTK_NO_STB_IMAGE_WRITE`。关掉后对应 API
  变成**明确报不支持**（返回 0 + 一条 WARN 日志），而不是静默返回 0 让人以为文件坏了。
- **★ 实测节省（先给结论，再给更正过程）**：

  | 开关 | 整机实测（`ex01_hello`，基线 80,424 B） |
  |---|---|
  | `-DFXTK_NO_STB_IMAGE` | **0 B** |
  | `-DFXTK_NO_STB_IMAGE_WRITE` | **−8,248 B** |
  | 两个都关 | **−8,248 B** |

- **为什么 `NO_STB_IMAGE` 是 0**：`--gc-sections` + LTO 本来就会把没被引用的解码器
  整个丢掉（不加载图片的程序里它早就是死的）。所以这个开关**不是省体积的手段**，
  它的价值是「语义明确」——需要它的人是"引用了图片 API 但想编期拿掉"的场景。
- **为什么 `NO_STB_IMAGE_WRITE` 有 8KB**：`fxtk.c:178` 的 `fx_screenshot()` 调
  `fx_img_save_png()`，于是 PNG 编码器被核心框架钉住。关掉它 = 同时放弃截图存 PNG。
- **★ 更正：我第一版测出的是「省 46KB」，那是错的。** 当时只编单个 `.o` 而**没加
  `-ffunction-sections`** —— 所有 stb 函数挤在同一个 `.text` 里，链接期无从丢弃，
  于是把"gc-sections 本来就会去掉的代码"也算进了我的战果。
  **这和本文件里 v2.4.3 那条「拿不同帧数的两次读数在比」是同一个病**：
  数字好看，但对比条件不可比。教训：**体积要测「链接后的产物」，不是测 `.o`。**
- 顺带删掉 `fxtk_backends.c` 里的 `png_sink_write` / `png_sink_t`：v2.4.4 改成
  「先编码到内存再写文件」后它就没人调了，只贡献一条 `-Wunused-function` 警告。
  删除后该文件在 `-Wall -Wextra` 下**四档全部 0 警告**。

### 新增：并行 for（CPU 多线程 —— 并**不是** GPU，名字也如实叫 par）

- **★ 先把"GPU compute"这条路说清**：它在本项目里**做不成**，有两个独立的硬原因：
  1. **C 代码块没法编译成 GPU 指令。** GPU 上跑的是 GLSL/SPIR-V；要让
     `fx_gpu_threads(a,n){a[n]=n;}` 里的 C 代码块上 GPU，得先写一个 C 子集编译器
     —— 那是重写 nvcc，不是"后端升级"。
  2. **`sokol_gfx` 没有 compute shader。** 我查了 `third_party/sokol/sokol_gfx.h`：
     只有 vertex/fragment 管线，没有 `sg_dispatch` 之类，也**没有 `sg_read_image`**
     （连回读都没有）。这是它的设计边界，不是版本问题。
  真要做 GPU 并行，得绕过 sokol_gfx 直调裸 GL 4.3 compute / Vulkan
  （驱动确实已经直调 `glReadPixels`，所以裸 GL 是可达的），
  代价是**丢掉 ESP32 与 SDL2 后端的对等支持**，且它**不会改善压测页帧率**
  （瓶颈是重绘+上传，不是算力，见 v2.4.3 结论）。
- 所以本模块是 **CPU 多线程**，命名如实用 `par` 而不是 `gpu` ——
  把 CPU 循环叫 `gpu_threads` 正是本项目反复在修的"名字与行为不符"。
- 两种用法：
  ```c
  fx_par_for(n) { a[fx_i] = fx_i * fx_i; }          /* 语法糖: 串行, 零开销 */
  fx_parallel_for(n, body, ud);                       /* 真并行: 要回调 */
  ```
  宏没法把任务切给线程，所以"真并行"必须走回调 —— 这一点在头文件里写明了。
- **不用 OpenMP / C11 threads 的原因**：OpenMP 会引入 libgomp 依赖，破坏"零第三方
  动态库"；`<threads.h>` 在 mingw 与部分嵌入式工具链上支持不全。所以直接用
  pthreads / Win32 线程，ESP32 等平台**退化为串行**（接口与语义不变）。
- 实现上三个刻意取舍（注释里都写了）：小任务（<4096）**强制串行**，否则起线程的
  ~20-60µs 开销会把几 µs 的循环拖慢一个数量级；**调用线程必须参与干活**（负责第 0 块），
  否则 N 核只用 N-1 核；**起线程失败要让本线程把那一块做完**，避免 join 一个没起的线程。
- **体积代价 0 字节**：演示仍 385,912 B（未调用 + gc-sections）。
- **自检 `make par-test`**（无头）：除正确性外，重点验**每个元素恰好被处理一次**
  （切块边界错误的典型症状是漏一组或两组写同一段 —— 多线程下是静默数据竞争），
  覆盖 n = 1/2/3/7/100/4095/4096/4097/10000/65537 等边界。
  并用**数不同线程 id** 的方式给出"真的并行了"的**确定性**证据（实测 4 线程），
  而不是用计时 —— 计时受负载/调频影响，正是 v2.4.3 那条"两轮 A/B 结论相反"的坑。
- **★ 过程中自己踩的坑**：初版在 `fxtk_par.c` 里又实现了一份 `fx_cpu_count()`，
  而它**早就存在于 `fxtk_backends.c`**（还处理了 `ESP_PLATFORM` / `FXTK_BACKEND_STUB`）
  → `multiple definition of fx_cpu_count` 链接失败，把 `make test` 打红了。
  已改为文件内 `static par_cpu_count()`，并在 `fxtk.h` 注明"别重复声明"。
  同时给无头测试补上 `-lpthread`（库必须排在目标文件之后）。

### 新增：高 DPI（HiDPI）—— 开启 `high_dpi` + 让缩放按逻辑宽算

- **问题**：`main_sokol.c` 里 `.high_dpi = false` 是**显式关掉的**，所以在 2x 屏上
  帧缓冲只有逻辑分辨率、由系统放大 → **字和线是糊的**。
- **但只把 `high_dpi` 改成 `true` 会更糟**：帧缓冲变成物理像素后，
  `fxtk_ui_scale()` 若仍按物理宽算，会算出数倍大的缩放、随即被 cap(160) 砍回去，
  结果 **UI 只占屏幕宽度的一小部分**。两者必须配对改。
- **修法**——把两个驱动里各抄一份的算式抽成共享纯函数
  `fx_ui_scale_for(phys_w, dpi, cap, compact)`（`fxtk_backends.c`）：
  1. 缩放按**逻辑宽 = 物理宽 / dpi** 算；
  2. 结果再**乘回 dpi**（帧缓冲是物理像素）。
  写成纯函数还顺带解决了"两份手抄算式迟早分叉"的问题。
- `main_sokol.c` 的 `.high_dpi` 改为**默认开**，`FXTK_HIDPI=0` 可关回旧行为。
- **零回归的硬证据（不是"我看着差不多"）**：新增 `make uiscale-test`，
  在 **dpi=1.0 下穷举 48,048 组 (w, cap, compact) 与旧公式逐字节对比，全部相同**。
  另有 dpi>1 的定点校验（如 2560 物理 / dpi2 → 逻辑 1280 → cap160 → ×2 = **320**）,
  以及 dpi=0/负值/phys_w=0/负值 的防御检查。
- **实机验证边界（如实标明，别读成"HiDPI 已验证"）**：
  本机 `sapp_dpi_scale() = 1.000`（非 HiDPI 屏），所以
  **dpi>1 的数学被穷举验证了，但"在真 2x 屏上肉眼是否清晰、大小是否合适"没有实机验证**。
  已确认的实机事实：`FXTK_HIDPI=1` 与 `=0` 在本机输出**完全相同**
  （都是 `窗口 1280x720 dpi=1.00`）—— 即非 HiDPI 设备上零差异。

### 新增：触摸手势（单指）—— 单击/双击/长按/拖拽/四向滑动

- **做成"喂样本 → 吐事件"的纯状态机**（`fxtk_gesture.c`），而不是直接耦合驱动的
  `touch_read`。原因：手势逻辑一旦和取驱动耦合，就只能靠真触摸屏测，
  而真屏测手势几乎测不准（时序、抖动、坐标精度都不可控）。
  拆开之后可以用**合成触摸序列**做**完全确定性**的无头测试 ——
  时基由测试自己给，不依赖硬件、不依赖真实时钟，放进 CI 不会 flaky。
- 框架侧只需一行：`fx_poll()` 里**每帧**喂一次
  `fx_gesture_feed(s_last_tx, s_last_ty, s_touch_prev, fx_time_ms())`。
  **"每帧都喂"是必须的**：长按要"等够时间"、双击窗口要"时间走完"才能结算，
  手停着不动时同样要让时间推进，否则按住不放永远不报长按、单击永远不结算。
- API：`fx_gesture_poll(&ev)` 建议 **`while` 取空**（一帧内可能产生多条，
  例如一次快速拖拽会同时给出 DRAG_MOVE 若干条 + SWIPE + DRAG_END）。
  另有 `fx_gesture_config()` 调阈值、`fx_gesture_name()` 中文名便于调试页。
- **两个刻意的语义取舍（都不是 bug，写进头文件了）**：
  1. **单击会延迟到双击窗口过去才报** —— 要区分单击/双击，TAP 就必须等。
     所以"要立刻响应的按钮"应当用控件自身的按下/抬起，不要等 TAP。
  2. **长按后松手不再顺带报单击** —— 否则长按会顺手把按钮也点一下。
- **⚠️ 只支持单指，捏合缩放(pinch)未实现。** 不是"以后再说"：
  驱动接口 `touch_read(int*x,int*y,int*pressed)` **只给一个触点**，
  接口给不出第二个。要做必须先扩展驱动接口（多返回一组坐标 + 触点 id）。
  测试输出末尾也印了这句，免得被读成"多指手势已支持"。
- 自检 `make gesture-test`：单击/双击/长按/慢拖/四向滑动/抖动容差/
  未按时抬起/队列不丢事件，共 20+ 项，**全部用合成序列，确定性通过**。

### 修复：核心源文件清单第 3+ 次漏改（这次改成自动发现）

- **症状**：加了 `fxtk_gesture.c` 后，`sokol` 版演示报
  `对'fx_gesture_feed'未定义的引用`，10 张金图全部"编译失败"。
- **根因**：项目里**同一份核心源清单被手抄了 11 份**（`Makefile` 的 `CORE` 与
  `SOKOL_CORE`、`golden.sh`、`gallery.sh`、`build_ex.sh`、`build_shared.sh`、
  `build_win*.sh`、`esp32_smoke.sh`、`your_app/build*.sh`、`skills/.../verify.sh`）。
  `Makefile` 里 v2.3.1 的注释早就写着"三处清单都漏了它，链接必败" ——
  **这是第 3 次栽在同一件事上**。
- **修法**：
  1. `tools/golden.sh` 改为**自动发现**核心源文件
     （`ls components/fxtk/fxtk*.c | grep -v fxtk_font.c`，并断言结果非空），
     以后新增模块不需要任何人记得改它。
  2. 其余 10 份清单逐处补上 `fxtk_par.c` / `fxtk_gesture.c`。
     补的时候**按三种书写风格分别处理**（多行反斜杠续行 / 反斜杠续行的末行带闭合引号 /
     单行赋值 / 数组单元素行）—— 因为**第一版机械补丁把新路径插到了引号之外**，
     会让它们变成野命令。已用 `bash -n` 全量语法检查 + 实跑 `esp32_smoke.sh`
     与 `gallery.sh` 确认。
  3. `tools/esp32_smoke.sh` 结尾写死的"6 个核心文件"改为**动态计数**
     （v2.5 加两个文件后它已经在打印假信息：实际 8 个却仍说 6 个）。
- 顺带记一条教训进 `Makefile`：`SOKOL_CORE` **不是** `CORE` 的拷贝，
  新增核心 `.c` 时**两处都要加**。

### ★ 更正：帧率瓶颈不在"上传 7.7MB"，在 CPU 画控件（实测数据推翻旧结论）

- **旧说法**（本文件 v2.4.3）：压测页 59~108fps 的瓶颈是"每帧整画布重绘 + 上传约 7.7MB"。
- **实测**（`make bench`，1920×1080，2820 控件，SDLK 软件后端）：

  | 阶段 | 耗时 | 占比 |
  |---|---|---|
  | `poll`（布局+控件光栅化） | **12.95 ~ 14.20 ms** | **约 96%** |
  | `present`（呈现） | 0.47 ~ 0.53 ms | 约 3.5% |

  合计 13.44 ~ 14.70 ms → **68 ~ 74 fps**。**上传/呈现只占 3.5%**，
  所以"省上传"不是提帧率的入口；**省 CPU 画控件才是**。
- **⚠️ 这条实测的边界（别过度外推）**：跑的是 **SDL 软件后端**，
  它的 `present` 本来就不含 GPU 上传。sokol 后端的 `present` 会多出上传时间，
  两者占比可能不同。**sokol 路径没有用同样口径测过**，所以上面这张表不能直接
  搬到 sokol 头上。要下结论得给 sokol 也做一份同样口径的 bench。
- **顺带验掉一个"看起来很值钱"的想法**：`fx_repaint_rect()` 开头的 `s_full=1`
  确实让脏区合并成了死代码（v2.4.4 已记录），而且消费端 `fxtk_frame()` 的
  局部重绘分支（`redraw_region` 逐块重绘）**早就写好了** —— 看起来"删一行就能提速"。
  **实测：删掉后 13.77~14.21 ms，与基线 13.44~14.70 ms 无差别（在噪声内）。**
  原因：压测页每帧确实把全部控件都标脏了，整屏本来就是脏的，局部重绘无从省起。
  **已回退该实验** —— 零收益却引入残影风险，不值。
  结论：那行 `s_full=1` 对**压测页**不是帧率杠杆；它对"只有小块变化"的页面
  （光标闪烁、悬停高亮）才可能有价值，但那需要另行量化 + 残影验证，
  不能顺手删。

### 新增：弹性布局（flex 子集）

- **求解与应用分离**：`fx_flex_solve()` 是**纯函数**（只吃几何，只吐坐标，
  不碰控件与驱动），`fx_flex_apply()` 负责写进控件。
  这么拆的理由：**布局错是最难靠肉眼发现的一类 bug**——差 1px、gap 少数一次、
  最后一项被挤出容器，看截图基本看不出来，但用户会一直觉得"哪里不对劲"。
  纯函数才能穷举单测。
- API：
  ```c
  fx_flex_apply_simple(panel, FX_FLEX_ROW, 8, 6,          // gap, pad
                       FX_FLEX_SPACE_BETWEEN, FX_FLEX_ALIGN_CENTER);
  ```
  需要权重时用完整版 `fx_flex_apply(panel, items, n, ...)`，`fx_flex_item_t` 带
  `size / grow / min_size / max_size / cross_size`。
  子件被写入坐标并标成 `FX_POS_FLEX`，`layout_children()` 不再覆盖它们。
- **⚠️ 不是每帧自动跑**：它是一次性把坐标写死。**窗口缩放 / 容器改尺寸 / 增删子件
  之后要再调一次**，否则坐标是旧的。这条写进头文件了。
- **不做的事（不装做过了）**：① 不收缩（空间不够就溢出，不做 flex-shrink）
  ② 不换行（不做 flex-wrap）③ 不做嵌套 flex 的自动尺寸推导
  ④ 一次最多 64 个直接子件（超出不排，但不越界）。
- **自检 `make flex-test`**（无头，只链 `fxtk_flex.c`）：
  - **2640 组随机穷举**，断言两条不变量：主轴**不溢出**；存在可吸收项时有 grow
    就**恰好占满**（不丢像素）；且子件**从不重叠/逆序**、间距 ≥ gap。
  - 另有 grow 按比例、除不尽余数不丢、min/max 夹紧、justify 五种、align 四种、
    列方向、pad、0/1 项/反序容器/n>64 边界。
  - **⑪ 应用层用栈上手工搭的控件树测**（不需要链框架/驱动/字体），
    验坐标真的写进去了、不可见子件不被改、`pos_mode` 被正确标记。
- **体积代价 0 字节**：演示仍 385,912 B（未调用 + gc-sections）。

#### 过程中自己踩的两个坑

1. **夹紧逻辑写反了**（单测抓出来的）：旧写法"先一次性分完再夹紧，差额从别项扣"，
   这只在差额为**正**时成立。某项被 `max_size` 夹**小**时差额是负的，于是新逻辑
   从**本应拿更多空间**的另一项里倒扣，导致总和不足。改为**迭代式**
   （每轮把未分配空间分给"还能长"的项 → 夹紧 → 重复，最多 4 轮）。
2. **我把"主轴总和必须占满"当成了普遍不变量**——错的。全部是固定尺寸时，
   剩余空间由 justify 留白是**正确行为**。初版测试因此把正确结果误判成 FAIL。
   改成：**不溢出恒真**；只有存在 `grow>0` 且未达 `max_size` 的项时才要求占满。
3. 还有个纯 C 手误：头文件块注释里写了嵌套的 `/*gap*/`，注释提前终止 → 编译炸。

### 新增：SVG 子集 → canvas

- **解析与绘制分离**：`fx_svg_parse()` / `fx_svg_load()` 一次解析成几何，每帧在
  canvas 回调里 `fx_svg_draw(s, 0, 0, cw, ch)` 按目标框**等比缩放+居中**绘制。
  拆开既省掉每帧重新解析，也让**解析结果可单测**（形状数/点数/包围盒/跳过计数）。
- **支持的子集（明确列出）**：`<svg> <g> <rect> <circle> <ellipse> <line>
  <polyline> <polygon> <path>`；`fill/stroke/stroke-width/transform`
  （`translate/scale/rotate/matrix`）；路径 `M L H V C Q Z` 含小写相对形式；
  颜色 `#rgb` `#rrggbb` `rgb()` `none` + 常用颜色名。
- **不支持（不装做支持，会跳过并计数）**：圆弧 `A/a`、平滑曲线 `S/s T/t`、
  渐变/图案/滤镜、`<text>/<tspan>`、CSS `style` 与 `<style>` 块、
  `<use>/<defs>/<symbol>`、裁剪蒙版。用 `fx_svg_skipped()` 取"被跳过了多少"，
  调用方能知道自己那张图有没有被简化。
- **近似之处**：曲线用固定 12 段采样（非自适应细分），极大放大时能看到折线。
- **画质优先的映射**：无旋转时用原生图元（`fx_fill_rect` / `fx_fill_circle` /
  `fx_fill_ellipse` / `*_round`），有旋转时才退化为多边形采样 —— 因为旋转矩形不是
  轴对齐的，硬用原生矩形会画错。
- **自检 `make svg-test`**（无头，61 项）：viewBox 回退链、7 种元素、
  transform（含 `<g>` 继承与 `rotate`）、路径展平与相对命令等价性、
  不支持输入的跳过计数与不崩、退化输入/越界防御，以及**渲染路径**——
  用**绘制调用录制器替身**验"落到哪个图元、落在哪、什么颜色"
  （不需要真驱动，也不需要真像素比对）。

#### 单测又抓到两个错，一个在代码里、一个在我脑子里

1. **端点约定 bug（真的会画错）**：SVG 的 `width` 是**半开区间** `[x, x+w)`，
   而框架的 `fx_fill_rect` 是**闭区间** `[x1, x2]`。我直接写 `x2 = x + w`，
   于是**每个矩形都多画 1px**。改为"先定起点、再按宽度推进"。
   这类 1px 错误看截图根本看不出来，正是布局/渲染必须单测的理由。
2. **我把 SVG 的 transform 顺序搞反了**：`transform="A B"` 是**先 B 后 A** 作用到点上
   （矩阵 `A·B·p`）。所以 `translate(10,0) scale(2)` 对圆心 50 得到的是
   `50×2+10 = 110`，而我按 `(50+10)×2 = 120` 写了期望值。实测 110 才是对的。

### v2.5 进度（已完成 8 项，剩 GPU）

- **画布整体搬 GPU**（帧率方向；已选定，未开工）
- **高 DPI**：现状是 `main_sokol.c` 里 **`.high_dpi = false` 显式关掉的**，
  打开会影响渲染分辨率/布局/金图，需成套改。
- **触摸手势层**、**灵活布局**、**SVG → canvas**、**stb 可选化（约 -36KB / -9%）**
- **明确不做（架构级）**：多窗口、GPU compute（`sokol_gfx` 无 compute shader，
  这是它的设计边界而非版本问题）。

## v2.4.5（文档与可用性整改）

> 本轮针对「对外表述」与「入门第一公里」的集中整改，全部改动可用 `make` + `make test` + `make golden` 复核。

- **★ 幽灵 API 真正补上实现**：`fx_textedit_set_readonly` 此前只有声明（见下方 v2.4.4 条目的订正），
  现在补上定义 —— 调用者不再 undefined reference。运行时行为已实测：
  `set(1)` 置 bit9、`set(0)` 清除、重复调用幂等、非 TEXTEDIT 类型与空指针安全返回。
- **★ 消除 `FX_F_READONLY` 宏重定义**：删除 `fxtk_internal.h` 里那份 `0x20` 定义（它与 `FX_F_NOANIM` 撞位，
  又与公共头 `fxtk.h` 的 `(1<<9)` 冲突）。此前**每次编译喷 4 条 redefined warning**，现已为 0。
- **掩码宽度修正**：`fx_set_visible` 的 `(uint8_t)~FX_F_VISIBLE` 改为 `(uint16_t)` —— `flags` 字段是
  `uint16_t`，原写法在清除高位标志（如 bit9）时会失效。
- **首屏换成可验证的事实**：README 中文版与 `docs_en/README_en.md` 的自述从
  「单帧、脏区重绘」改为「377KB 单文件、零第三方动态库」，并给出可当场复核的命令
  `make && ldd ./fxtk_sim`。同时把 Linux 体积从 372KB 更正为实测 **377KB**（385,912 B）。
- **英文版终于被链接到**：`docs_en/README_en.md` 内容一直都在，但 GitHub 只渲染根目录 `README.md`，
  英文受众看不到入口。现已在中文 README 顶部加醒目的英文版指引，并让英文版反向链回中文版。
- **修正入门第一公里的依赖错误**：`docs/quickstart.md` 与 `docs_en/quickstart_en.md` 此前教用户
  `apt install libsdl2-dev ...`，而**默认构建早已换成 sokol，需要的是 X11/GL**。现在改为
  `libx11-dev libxcursor-dev libxi-dev libgl1-mesa-dev`，并说明只有 `--sdl` 与无头目标才需要 SDL2。
- **`FX_MAX_WIDGETS` 文档全量对齐**：8192（PC）此前只在中文 `api.md`/`guide.md`/`desktop.md` 更新过，
  中英其余 6 处仍是旧的 16384（英文版一条没改）。现已全部对齐。
- **`.bss` 口径更正**：`docs/internals.md` 曾写「16384 ≈ 5MB BSS」。实测 PC/sokol 版 `.bss` 为
  **14.77MB**，最大项是驱动的顶点/索引缓冲（`s_vb[VB_MAX]` 8MB + `s_ib[IB_MAX]` 2MB），控件池只占约 2.6MB。
  中英 internals 均已补充完整账目，并说明 `.bss` 按需分页（极简应用常驻 7.3MB / 完整演示 32.9MB）。
- **README 的 CI／金图矛盾消除**：此前 README 同时写着「金图不在 CI 里跑」和「CI 里跑的就是这个」，
  且宣称「容差 0」。事实是 **CI 会跑**，但用 `GOLDEN_TOL=1` 并跳过演示页。现已统一为准确表述。
- **★ 修复 `tools/golden.sh` 的静默通过缺陷**：两处比对写成
  `imgdiff ... | sed "s/^/  x:/" || fail=1`，而**管道的退出码是 `sed` 的（恒为 0）**，
  脚本又没开 `pipefail` —— 于是 `imgdiff` 报"有差异"（退出码 1）时 `fail` **不会被置位**，
  脚本仍打印 `✅ 金图回归通过: N 张全部一致` 并以 **0 退出**。这是"门禁假绿"：
  真正的不一致会被印在日志里，却不会让 CI 变红。现已改为先把输出落盘、单独取退出码。
  修复后立即**暴露出一个既有问题**（见下条）。
- **⚠️ 遗留待办：`test/golden/demo_p1.png` 与当前代码不一致（8.22% 像素差，最大通道差 255）**。
  已在 v2.4.5 之前的 `HEAD`（8044d41）上复现，**与本次改动无关**（我的改动产出的 p1 与干净树逐像素相同）。
  该页在 CI 中被 `GOLDEN_SKIP_DEMO=1` 跳过，所以从未被拦住。未在本次改动中刷新参考图 ——
  **需要先判定这是"刻意改动"还是"渲染回归"**：若是前者用 `make golden-update` 刷新即可；
  若是后者，这正是被上面那个静默通过缺陷盖住的问题。本地跑完整 `make golden` 现在会如实报 ❌。
- **★ CI 三个 job 全红的根因：`*.sh` 在 git 里没有可执行位** —— 仓库内全部 18 个 `*.sh`
  在 git 索引里是 `100644`。CI 用 `./tools/esp32_smoke.sh` / `./tools/golden.sh` 直呼 →
  `Permission denied`（**exit 126**）；`build_win_sokol.sh` 调 `../tools/autotrim.sh` 同理。
  **本地复现不出来**：开发机文件系统上这些文件恰好是 755，只有 `git ls-files -s` 看得出差别。
  现全部置为 `100755`（纯 mode 变更）。修复后 `esp32-smoke` 与 `windows-cross` 转绿。
- **★ canvas 渲染步骤缺 `fxtk_backends.c`**（v2.4.4 曾声称已修，实际那行一直没补）：
  v2.4.3 起 widgets 会调用 `fx_log`/`fx_time_ms`，缺它必然
  `undefined reference to fx_log`。现补上，7 个画布示例 × 2 分辨率在全新 clone 上全过。
- **★ Warnings 报告步骤引用旧路径**：仍写 `fxtk_sdl_driver.c` / `main_linux.c`，而这两个文件
  v2.4.0 已移到 `drivers/`，于是长期停在 `cc1: fatal error: No such file or directory`，
  自己打印 "report would be meaningless" 后 `exit 1` —— 一个"非阻塞"报告成了硬失败，
  **告警数统计从未真正跑过**。现改用 `../drivers/` 前缀，实测退出码 0、72 条 advisory。
- **附带修正步骤名**：原 `Cross-build an example` 其实编的还是 demo，一个 example 都没编。

## v2.4（开发中）

> 路线图见 `docs/ROADMAP_v2.4.md`。目标：sokol 自裁剪后端（替代实验性 SDL2）+ GPU 全局抗锯齿
> + 通用跨平台服务层 + 纹理四边形形变（真透视）+ 控件逐个审美打磨。

### 测试（v2.4.4 B7：补上项目里第一批颜色契约断言）
评审指出"每个测试都通过，但零像素断言"——核实属实：假驱动的 `fill_rect` 把颜色参数 `(void)c` 丢掉、
`push_pixels` 是空实现，因此全部检查只看面积与计数。
- 假驱动现在记录**最后一次 `fill_rect` 的矩形与颜色**，并累计 `push_pixels` 收到的像素数。
- 新增三条断言：填充矩形是否**按原样**送达驱动、颜色是否**按原样**送达、以及离屏画布路径的推送计数。
  实测输出：`[ok] 填充矩形按原样送达驱动 (11,22)-(33,44)`、`[ok] 填充颜色按原样送达驱动 (0x112233)`、
  `[info] 全程 push_pixels 累计像素 = 124`（>0 说明离屏画布确实推送了像素）。
- 同步更正 README 与测试文件头部的覆盖说明（此前写着"没有任何像素断言"，已过期）。
- **仍未做**：逐像素帧缓冲比对（把 push_pixels 写进内存帧缓冲再做像素级断言）、以及把金图纳入 CI。

### 审计整改（v2.4.4：B 级 —— CI 验对路径 / FXTK_AA 对任何应用生效 / bench 口径与文档一致）
- **B6 CI 验的路径已改对**：`windows-cross` 原先跑 `build_win_cross.sh` —— 那是**已废弃的 SDL 交叉路径**，
  产物是 exe + 三个 SDL DLL；而真正发布的是 `build_win_sokol.sh`（单 exe，`objdump` 验证只依赖系统 DLL）。
  现在 CI 改验发布路径，并顺带用 `--autotrim` 验证控件裁剪在 Windows 路径也成立。
- **B8 `FXTK_AA` 对任何应用生效**：文档（`docs/api.md`、`docs/guide.md` 及英文版）一直教用户设 `FXTK_AA=0|1|2`，
  但此前全仓库只有 `demo-main/app.c` 读它 → 用户自己的应用（含 `your_app`）照做无效。
  现在由框架 `fx_init()` 读取，显式调用 `fx_set_widget_aa()` 仍然优先。
- **B9 `make bench` 口径与文档一致**：原先跑 `1200 帧 / 480x272`（只到 84 个控件），而 README 引用的是
  "1080P / 2820 控件 / 102–130 fps" → 现在 `make bench` 默认就是这个口径，另加 `make bench-fast` 供快速冒烟。
  注：实测受机器负载影响明显（同一口径在空闲时 9.5–9.8 ms，在连续编译后的高负载下可到 12.1 ms / 82.7 fps），
  引用数字时请以区间与当时负载为准。
- **B2 无需改动**：告警文案建议"加大 `FX_MAX_SCROLL_STATES`" —— A2 已把循环从硬编码 8 改为该宏，建议现已成立。

### 审计整改（v2.4.4：按第三方深度评审逐条核实与修正）
评审给出「行号 + 复现路径 + 证据等级」，我们逐条自行核对，**全部属实**。已完成 P0 与关键表述更正：
- **★ 崩溃（已修）**：空下拉框点击 → SIGFPE。`fxtk_extra.c` 弹层高度计算量纲/顺序错误：`n==0` 时把上一行刚设的最小高度抹成 0
  → 负高度弹层 → `ex_draw_list` 里 `(ch-2)*(ch-2)/total` 除零。并给 `draw_canvas_only` 补上与正常路径一致的几何门槛
  （退化矩形此前只在这条路径上畅通，是崩溃能藏住的原因）。
- **★ 幽灵 API（v2.4.5 才真正修复）**：`fx_textedit_set_readonly` 只有声明没有定义，调用者必然 undefined reference。
  **订正**：v2.4.4 此处曾记为「已修」，实际只补了 `fxtk_internal.h` 里一个 `FX_F_READONLY` 宏，
  **实现一行都没加**，链接仍然失败——是一次未经验证的假修复。v2.4.5 补上真实实现，并删除那个重复宏定义
  （它定义为 `0x20`，与 `FX_F_NOANIM` 撞位、又与公共头 `fxtk.h` 的 `(1<<9)` 不一致，导致每次编译喷重定义 warning）。
  同时把 `fx_set_visible` 里 `(uint8_t)~FX_F_VISIBLE` 的掩码宽度改为 `(uint16_t)`（`flags` 是 `uint16_t`，原写法无法清除 bit9）。
- **★ CI 结构性失败（已修）**：canvas 渲染步骤漏 `fxtk_backends.c`（v2.4.3 起 widgets 调用 `fx_time_ms`/`fx_log`）→ 链接必败；
  warnings 步骤缺 `working-directory: demo-main` → 路径必败。两条都是"红着的门禁"，已修。
- **★ 二进制入库（已修）**：`your_app/` 的 exe 与 `.so` 曾被 tracked，而 `package_release.sh` 用 `git archive` 打「纯源码」包
  → 二进制会随源码包出门。已 `git rm --cached` 并补 `.gitignore`。
- **★ 对外表述更正（重要）**：README 曾把「脏区合并重绘」列为头号性能卖点，**该功能当前是死代码**
  （`fx_repaint_rect()` 开头无条件 `s_full=1`，消费端 `else if (s_full)` 排在脏区分支之前，合并结果永远用不到）。
  现状是**每次请求都整帧重绘**（因此不残影，但也没有脏区优化）。README 已改为如实描述，代码注释里写明启用条件与验证方法。

### 轻量化（v2.4.3：控件池收窄 + sokol 体积结论落定）
- **控件池 PC 默认 16384 → 8192**：`.bss` **16.6MB → 14.1MB**（省约 2.5MB 常驻内存）；
  压测页实际只到约 2820（受画布容量限制），因此**可达规模与帧率都不受影响**（复核：2820 控件 8.701 ms / 114.9 fps）。
- **sokol 校验层**：确认它由 `#if defined(SOKOL_DEBUG)` 控制，而驱动**从未定义**它 ⇒ **校验层本来就是关闭的**，
  所以此前试的 `-DNDEBUG` 省 0KB 是必然的（不是失败，而是本来就没开）。**体积这条路到此为止**：
  359KB text = sokol_app + sokol_gfx + GL 加载器 + 框架 + 12 页演示，想再小只能砍功能（用户已明确不要）。
- 顺带确认：本仓库 vendored 的 sokol 是 **X11-only** 版本，没有可裁剪的 Wayland 分支。

### 复核（v2.4.3：压测性能未回退，且不能再引用单次读数）
用户要求"压测性能还得有"，因此做了一次**交替 A/B**（同机、同命令、同控件数 2820、相邻两轮）：

| 轮次 | 对照（动画代码之前的 52f7f6f） | 当前（动画代码 + 默认关） |
|---|---|---|
| 第 1 轮 | 8.559 ms / 116.8 fps | 7.710 ms / 129.7 fps ← 当前更快 |
| 第 2 轮 | 9.153 ms / 109.2 fps | 9.754 ms / 102.5 fps ← 当前更慢 |

两轮结论**相反**，说明**机器噪声（±10%）远大于任何真实差异** —— 即：**当前版本与加入动画代码之前没有可测出的性能差异**。
结论与教训：
- 今后文档/文章里**不要引用单次读数**（例如早先写的"9.24 ms / 108.2 fps"只是一次幸运采样）。
  正确的表述是区间：**1080P 饱和压测 7.7–9.8 ms（约 102–130 fps）**；
- 需要更稳的对比时，必须**交替多轮**取中位数，而不是分两次跑各取一次。

### 修复（切页"揭示"过渡真正生效 —— 裁剪参数被覆盖）
- **现象**：切页过渡写好却看不到效果（`b60a48c` 记为 WIP）。
- **根因**：`draw_widget(child, x1, y1, x2, y2)` 的**第 2~5 个参数本身就是裁剪矩形**；
  我在外面先 `fx_set_clip(收窄后的矩形)`，进函数后被它用原矩形覆盖回去 —— 收窄等于没做。
- **修法**：把收窄后的矩形**当作裁剪参数直接传进去**（`draw_widget(c, c1, c2, c3, c4)`）。
  另一条路径 `draw_canvas_only` 不带裁剪参数，所以那侧的 `fx_set_clip` 是有效的，保持不变。
- **实测**（点"控件"标签后逐帧采样）：第 21 帧整页仍未出现 → 第 23 帧右端先出现 → 第 30 帧中部 →
  第 40 帧左端 —— 新页面按标签方向**逐步揭示**进来 ✓
- 动画默认关 → 换页过渡只在 `fx_animation(1)` 时生效；金图 20/20 仍一致，`make test` 双变体 PASS，ESP32 冒烟通过。

### 结论（v2.4.3：压测页"每帧强制整画布重绘"—— 今天已冗余，且它省不出性能）
这一条我先后给过两个结论，**第一个是错的**，这里留下更正过程，也当作方法教训：
- **第一次判断（错）**：说它是"性能与闪烁的根源"。实测去掉后帧率不变（6.33 → 6.59 ms，噪声内），
  我据此写下"少画三分之一控件（27609 → 18795）"—— **这是拿不同帧数的两次读数在比**（240 帧 vs 200 帧），
  结论无效。
- **同帧数对照（正确）**：同为 200 帧时，**去掉前后像素数完全相同（都是 18795）**，帧时间也在噪声内。
  ⇒ 那行**今天已经冗余**（当年可能是必要的，我后来修过脏区相关逻辑），去掉它既不损失画面也不提速。
- **但性能上也没得赚**：压测页每帧移动的是**全部**约 1200–2800 个控件，脏区并集本来就是整个画布；
  即使不写这一句，实际重绘范围也已是全画布。所以"1080P 下 sokol 路径 59 fps"是**这一压力模型固有的**：
  每帧必须完整重绘 + 上传整块画布。想更高帧率只能改压力模型本身（少动控件，或让画布内容走 GPU 绘制），
  那是新功能，不是修 bug。
- **第 4 项关闭**（无缺陷可修）。演示里那行保留（无害且语义清晰），不为了"看起来优化过"而删。

### 修复（v2.4.3 动画补齐与健壮性）
- **进度条缓动改为时间基准**：与标签淡入同样的问题 —— 按帧累加会被"同一帧内控件被多次绘制"重复推进，
  表现为缓动卡在中途。改用起始值/目标值/起始时间，按 `fx_time_ms()` 求进度（幂等）。
  实测：拖动滑杆后进度条绿色填充右端 947 → 974 → 1016 平滑推进后稳定。
- **动画槽位宏化 + 池满告警**：原先是固定 4 槽，超出即**静默不动画**。现在统一为 `FX_ANIM_SLOTS`（默认 8），
  槽位耗尽时用 `fx_log` 明确告警并提示加大宏（与"不做静默降级"的一贯原则一致）。
  为此 `fxtk_widgets.c` 补上 `fxtk_backends.h`（告警出口）。
- **未使用变量清零**：此前 `app.c` 报的两处 `unused variable 'ts'` 其实是 `clock_gettime` 隐式声明的连带效应
  —— 补上 POSIX 特性宏后自动消失（`-Wall -Wextra` 下未用变量 2 → 0）。
- 顺带核实：控件移动时 `fx_widget_set_rect` **本来就同时标脏旧矩形与新矩形**，框架侧无需修改；
  压测页那句"止脏=整画布"针对的是**画布局部重绘路径**（新位置在画布缓冲里被裁掉），属另一处待修项。

### 新增（v2.4.3：全局动画开关 + 令牌权重修正）
- **`fx_animation(int)` / `fx_animation_enabled()`**：全局动画开关，**默认关**（无头测试与金图必须确定性）。
  演示里 `app_init()` 打开；`test/bench.c` 在 app_init 后显式关闭，保证金图不受影响。
- **单控件关闭**：`anim(0)` 现在会置 `FX_F_NOANIM`，优先于全局开关（`anim(非0)` 保留原语义）。
- **补齐框架侧通道**：原先 `FX_F_ANIM` 只对 canvas 生效 —— 普通控件即使设了标志也不会被继续重绘，
  动画只会走一帧就停。现在只要动画开启，带该标志的可见控件每帧把自身矩形标脏，核心自然会重绘它。
- **首版两个动画**：标签选中药丸**淡入**（140ms，按时间而非按帧累加 —— 按帧累加会被同帧内重复绘制干扰，
  实测会"淡到一半卡住"）；进度条数值缓动。
- **修正令牌权重错误（真 bug）**：`btn_mix(a,b,t)` 的 `t` 是 **0~256 权重**而非百分比，而 P5 里两个令牌按百分比填了值 ——
  `FX_TOK_TAB_PILL_MIX 85` 实际只有 33%、`FX_TOK_BTN_EDGE_MIX 25` 实际只有 10%。
  改为真实权重 **218（≈85%）** 与 **64（≈25%）**，药丸与按钮描边达到当初设计意图（实测药丸最终色 234 → 250）。

### 新增（GPU 路径基准模式 `FXTK_GPU_BENCH`）
- 用途：回答"压测页在 **GPU(sokol)** 路径下的真实帧时间"，与 SDL 软件路径的 `make bench` 对照。
- 用法：`FXTK_CLICKS="<压测页 tab>,80,20" FXTK_GPU_BENCH=<帧数> ./fxtk_sim`
  （可选 `FXTK_GPU_BENCH_AT=<起始帧>`，用于先把窗口 resize 再开测）。
- 实测（本机，窗口经 xdotool 放到 1920×1000、`FXTK_NOVSYNC=1`）：

| 路径 | 控件 | ms/帧 | fps |
|---|---|---|---|
| 纯软件路径（SDL dummy bench）@1080P | 2820 | 9.24 | **108.2** |
| sokol 应用（GPU 路径）@1080P | 2748 | 16.86 | **59.3** |
| 纯软件路径 @720P | 1236 | 4.30 | 232.6 |
| sokol 应用 @720P | 1236 | 6.33 | 158.1 |

- **结论（反直觉但重要）**：这一页在 **sokol 路径上比纯软件路径更慢**。原因不是驱动低效 ——
  驱动的像素层本来就是**按脏区局部上传**（`sg_update_image` 带 x/y 偏移）；而是**压测页 demo 每帧主动把整个画布标脏**
  （源码注释："止闪: 脏区=整画布, 新位置不被裁"）→ 于是每帧都要 CPU 光栅化 2748 个控件 **并** 上传约 7.7MB 像素，
  比纯软件路径多出约 7.6ms。
- 因此"优化到 200fps"的入口不在控件绘制，而在**别让一页强制整画布重绘**（修掉那个闪烁，改用按控件的脏矩形），
  以及考虑把画布内容改为 GPU 侧绘制。这条已作为后续优化项记录。

### 质量（v2.4.3：按外部评审意见做的类型与警告清理）
评审指出的问题逐条核实后处理（**74 条 `-Wall -Wextra` 警告 → 54 条**）：
- **真缺陷（已修）**：`app.c` 用 `clock_gettime` 却未声明 POSIX 特性宏/包含 `<time.h>`，严格 C99 下是**隐式声明**
  （补 `_POSIX_C_SOURCE 199309L` + `<time.h>`，中英两份）；
- **类型不一致（已修，一处消除一类）**：`fx_driver_t.width/height` 原为 `uint32_t`，而框架内部坐标一律 `int`，
  导致 13 条 `-Wsign-compare` —— 改为 `int`（驱动侧赋值不受影响）；
- **越界隐患（已修）**：`app_desktop.c` 文件名截断处 `nm[cw/2/2-4]` 在窄画布下可能写到**负下标**，已加边界判断；
- **误导缩进（已修 28 行）**：一行写两句、第二句看起来被 `if` 管着（37 条 `-Wmisleading-indentation`）—— 仅换行，语义不变；
- 另删除 3 处未使用变量。
- 剩余 54 条主要是**回调未用参数**（`-Wunused-parameter`，属接口约定，非缺陷）与少量缩进提示。

### 修复（画布抗锯齿圆断裂 + README 截图更新）
- **缺陷**: `aa_circle` 按"行扫"实现, 只在各行圆环水平极值 ±1 处上色 —— 圆的顶部/底部曲线接近水平,
  相邻多行落到同一个 x, 于是圆呈现为**断线/虚线**(看图时发现"圆缺了一段")。
  改为覆盖该行与圆环带宽 `|d-r|<1` 相交的完整区间; 实测圆环区墨迹 441 → 463(补上断口), 目视连续 ✓
- **README 截图**: 四张演示图按当前代码重截(伪3D/形变/GPU光追/输入页);
  四张画布截图(aa/gradient/gauge/checker)原先还是 **2026-09-06** 的 v2.3 时代产物, 已换成当前渲染。

### 变更（v2.4.3：切断平台日志依赖 + 并发槽位可配置）
- **核心不再依赖平台日志头**：`fxtk.c` 原先无条件 `#include "esp_log.h"`，靠 demo 提供的**假头**才编得过
  （PC 端的 `demo-main/esp_log.h` 垫片）—— 现已改用框架自带的 `fx_log()`（ESP32 侧自动转发 `esp_log_write`），
  **垫片文件已删除**，删后仍能构建即为依赖确已切断的证明。
- **并发槽位从硬编码 8 改为可配置**：`FX_MAX_SCROLL_STATES`（默认 8→**32**）、`FX_MAX_EXTRA_WIDGETS`（8→**32**，
  列表/下拉等扩展控件）。原先超出即失效，用户只会看到"这个列表滚不动了"；现在池满会**明确告警**并提示加大宏。
- 说明：这两条来自一份外部点评。其"静默退化"的描述不准确 —— 代码里本来就有告警，只是告警走的是那个垫片；
  其建议的"新写 fxtk_log.h"也无必要 —— 框架早有 `fx_log()` 与级别控制，缺的是**让核心用它**。

### 修复（终于定位并解决："拖角点出界 → 窗口出现橙色横带/布满黄线"）
**复现**: 关键在于"抓手柄"的落点 —— 手柄在画布左上角约 (80,165)(不是我以为的 (88,170)), 差 8px 就落在 10px 命中半径之外。
我此前 7 次复现失败, **全是没抓住手柄**, 拖的是空白画布。抓对之后一次复现成功 ✓

**取证过程(两层探针)**:
1. 框架侧探针(坐标越界/面积异常/半径异常/图片角点)→ **用户现场与我的复现都"零输出"** ⇒ 排除了"参数非法"这一类;
2. 驱动侧探针(请求矩形 vs 顶点/命令区间) → 抓到关键一行:
   `[drvdbg] fill_rect 请求=(41,493)-(1279,507) 1239x15 color=ffa000` —— 正是手柄橙、正是横带;
3. 手柄橙定向探针打印**钳制前**原始值:
   `[handleprobe] fill_rect 原始=(-348,341)-(-334,355) clip=(0,0,731,498)` ⇒ **调用方参数完全正常**(15×15, 只是位于屏幕左侧外)。

**根因**: `fx_fill_rect` 的裁剪夹取顺序有问题 ——
```c
if (x1 < s_clip_x1) x1 = s_clip_x1;   // -348 → 41
if (x2 > s_clip_x2) x2 = s_clip_x2;   // -334 不大于 1279 → 保持 -334
// 夹完 x2(-334) < x1(41), 但没有再判空区间 ✗
```
然后这个负 x2 传给驱动的 **`uint16_t`** 形参 → 变成 **65202** → 驱动画 41..65202, 被 scissor 裁到 41..1279 = **横贯整屏的一条** ✓

**修法**:
- `fx_fill_rect`: 裁剪夹取后**再判一次空区间**即返回;
- `fx_draw_rect` / `fx_fill_rect_round` / `fx_draw_rect_round`: 入口增加"完全落在裁剪区之外即返回"(在任何夹取/类型转换**之前**);
- 图元入口的退化坐标拒绝(64 位判宽高, 超 65536 视为溢出产物)。

**验证**: 同一复现步骤下橙色像素 **18585 → 0**; 无头测试新增精确回归"裁剪区外的矩形一笔不画(未发生无符号回绕)" ✓;
`make test` 双变体 PASS; 金图已更新。

**留下的工具**: `FXTK_RECTDBG=1` / `make fxtk_sim_dbg`(探针编进二进制) + 启动自检行 + 驱动侧探针 ——
以后这类"参数合法但画面错"的问题可直接取证, 不必再靠猜。

### 修复（"拖顶点出界 → 窗口布满黄线"：图元坐标未钳制，整数溢出把填充拉成整屏色带）
- **用户复现要点**: 按住角点(此时手柄变橙黄 `255,160,0`)→ 拖出屏幕 → 向下移动 → 窗口布满黄线。
- **机制**: 拖拽把指针位置反解成归一化坐标 `s_quad_n`, **完全没有钳制** → 出界后数值退化,
  换算成像素后 `(int)` 转换可得到 `INT_MIN` → 调用处 `hx - 7` / `hx + 7` **整数溢出** →
  交换上下界后变成"从 INT_MIN 到 INT_MAX"的巨大区间 → 钳到裁剪即**横贯整屏的色带**(每个手柄一条, 每帧重画)。
- **修法(两层)**:
  ① **框架**: 五个图元入口(`fx_fill_rect` / `fx_draw_rect` / `fx_draw_line` / `fx_fill_rect_round` / `fx_draw_rect_round`)
     统一把坐标钳到 ±32767, 之后任何算术都不可能溢出 —— 任何调用者都无法再造出溢出型几何;
  ② **演示**: 角点拖拽结果钳到归一化 [-1.5, 2.5](仍能拖到画布外一段距离, 但永不退化)。
- **回归测试**: 无头测试新增 "[14] 极端坐标鲁棒性" —— 用 `INT_MIN/INT_MAX` 直接调图元,
  断言填充面积受限(`1281 <= 391680`); 假驱动加了面积统计; UBSan 变体下若发生溢出会直接报错。
- **如实说明**: 我用合成拖拽(窗口内/窗口外/负坐标/自交/旧提交)共 6 种方式仍未复现出那条色带,
  因此这是**按机制定位的修复**: 用户描述的颜色(手柄橙黄)+ 形态(横线)与"手柄填充被溢出拉伸"完全一致,
  而代码路径上这是唯一能产生该形态的通路。

### 修复（图片形变：退化/自交四边形在 GPU 路径没有保护 → 拉出界出现横贯屏幕的色带）
- **用户反馈**: 把图片左侧角点拉出边界后, 屏幕上出现一条横贯的色带(截图)。
- **根因**: "退化(面积≈0/自交)四边形回退为包围盒映射"这道保护**只存在于 CPU 路径** ——
  GPU 分支在检查之前就 `return` 了(选 GPU 时根本走不到那段代码)✗
  → 自交(蝴蝶形)四边形被直接送进顶点着色器, 透视权重(`gl_Position.w`)爆掉 → 几何被拉到屏幕外 ✗
- **修法**: 把相同的退化判据(`fx_quad_homography` + `fx_mat3_invert`)提到 **GPU 分支之前**, 退化即走
  `quad_fallback` 包围盒映射; 并补 `quad_fallback` 前置声明(ESP32 冒烟把隐式声明当错误, 已用它验证 ✓)。
- **复现说明(如实)**: 我在本地试了三种触发(角点拖出窗口、跨页切换后拖动、把上左角拖过右上角成自交)
  **都没能复现**那条色带 —— 因此这是**防御性修复**: 按代码路径分析, 一旦真出现自交四边形, 原实现必然爆几何;
  修复后无论何种触发都会安全回退。若你还能稳定复现, 请把"哪个角点 / 拖到哪里 / 窗口多大"告诉我, 我按步骤复现验证。

### 修复（关键：SDF 命令合并未比较裁剪区 → 跨区图元被 scissor 裁掉，"按钮没填满/一闪"）
- **用户反馈**: 点压测页会闪; 按钮"未充满"的老问题又回来了。
- **根因**: 驱动把相邻的 SDF 四边形合并成一条命令以减少 draw call, 但合并条件**只比较了管线与纹理, 没比较裁剪矩形**;
  而 scissor 是按命令设置的 → 来自不同裁剪区的图元合并后, 后画的会被前者的裁剪框裁掉
  (代码注释里早就写过"控件用自己的紧裁剪时会被整块裁掉", 这次是同一坑的另一面)。
- **定位证据(A/B)**: 用现成开关 `FXTK_SDFNOMERGE=1`(每段 SDF 独立成命令)对比同一页:
  合并时命中调色板实色像素 **5645**, 不合并 **27609** → 差 5 倍, 元凶即合并。
- **修法**: 新增 `cmd_can_merge(pip, tex)` —— 合并条件加入**裁剪矩形比较**; 同一裁剪区内照常合并, 批处理收益不丢。
  实测修复后: 该页实色像素 **27609**(= 不合并基准), 控件页 302127(正常)。
- 这一修复同时解释了之前几次"填充退化成一圈边界"的测量:它们也是跨裁剪区合并导致的裁剪, 而非着色器参数丢失。

### 修复（图六：键鼠页"太空" → 改成输入监视器）
- 原来整页只有两行字贴在大块黑底上(用户反馈"键鼠页太空")。重做为一个真正有用的**输入监视器**:
  圆角标题条、两张状态卡(键盘/鼠标, 标签灰+数值白)、**最近 18 条事件日志**(等宽行 + 交替行色, 最新一条高亮),
  画布内**指针十字标**(按下变绿), 底部一行操作提示。
- 事件日志只在内容变化时入队(按键变化 / 按下松开 / 拖动位移), 不会刷屏。
- 中英文两版同步实现(_en 文案独立)。
- 审图方式改进: 不再"凭点击坐标赌页面", 改用 `test/bench <帧> 7 ...` **确定性渲染页7** 再目视 ✓

### 修复（图五：控件层 SDF 抗锯齿恢复默认开启 —— "看着不像矢量图"的根治）
- **用户反馈**: 按钮圆角有锯齿、不像矢量图。根因是此前把控件层 SDF 抗锯齿**默认关掉了**
  (当时理由: 图形页按钮只画出一圈边界、填充退化成 50% 混合)。
- **复核结论**: 该现象**已不再复现** —— 开 AA 后按钮区按钮色像素 8984(正常≈9095, 坏时≈1635),
  控件页键盘 149024 像素同样正常。此前记录的 1635/2174 经查是**测量口径问题**
  (点击未落准、量到了别的页面), 不是渲染缺陷。
- **处置**: `s_widget_aa` 默认恢复 **1**(圆角/斜线走距离场, 边缘与文字均抗锯齿 → 矢量观感);
  保留 `FXTK_AA=0` / `fx_set_widget_aa(0)` 作为即时回退。
- 新增诊断开关 `FXTK_SDFNOMERGE=1`(每段 SDF 独立成命令): A/B 实测"合并/不合并"结果一致(均 8984),
  排除命令合并因素。
- 性能同控件数 A/B(1080P/1900 帧): AA=0 vs AA=1 见文件末尾实测段; `make test` 双后端 PASS; 金图已更新。

### 新增
- **通用后端服务层 `fxtk_backends.h/.c`**（P0）: 能力协商 `fx_backend_caps()` / 日志 / **PCG32 随机(同种子可复现)**
  / 单调时间 / 路径工具 / 文件与目录 / 图片解码(stb)与 PNG 编码 / 剪贴板 / 文件对话框 / 偏好持久化 / 系统信息。
  `-DFXTK_BACKEND_STUB` 提供确定性时钟 + 定种子随机 + **内存文件系统**，`make test` 同时跑真实与 stub 两份。
  设计原则：不引入新链接依赖（屏幕/DPI 由驱动注入）；PNG 编码经 `fx_file_write` 回调，真实 FS 与 stub 行为一致。
  `fxtk_fs.c` 已并入并删除，`fxtk_fs.h` 保留为 inline 兼容薄壳。
- **截图能力 + 截图画廊**（P0）: `fx_driver_t.read_pixels` 钩子 + `fx_screenshot(path)`（统一走 stb PNG 编码）。
  已接线 SDL 驱动与 render_canvas 假驱动（**无头 harness 也能出 PNG，CI 金图不需要显示器**）。
  `tools/gallery.sh` 一条命令生成 12 个演示页 + 9 个画布示例 × 2 分辨率。
- **四边形形变 `fx_draw_image_quad`**（P1）: 把整张图映射到任意凸四边形，**真透视**（单应矩阵求解 +
  逆变换逐像素双线性采样；"uv∈[0,1]"即凸四边形内判定）。附 `fx_draw_image_quad_persp` 参数化便捷版、
  `fx_quad_homography`/`fx_mat3_invert` 工具函数、退化四边形自动回退与告警。无 GPU(ESP32)与离屏画布走 CPU 路径，
  GPU 路径由驱动 `draw_image_quad` 钩子接管（P4）。新示例 `examples/canvas/canvas_09_quad.c`（矩形/梯形/强透视/旋转/斜切）。
- **canvas 变换栈 `fx_canvas_push_affine/pop_affine`**（P1）: 2D 仿射栈(深度 8, 每帧自动复位,
  后 push 的变换在外层)。push 后立即模式图元自动过变换: 像素/线段 → 端点; **矩形填充 → 实心四边形**
  (`fx_fill_quad`, 可旋转/斜切); **图片 → 透视四边形**(旋转/缩放/斜切一次到位)。附
  `fx_canvas_transform_point`/`fx_transform_depth`/`fx_transform_reset`。
  新示例 `examples/canvas/canvas_10_transform.c`(斜切墙面/旋转贴图/变换栈平铺地板/旋转网格线)。
- **vendored 依赖**（P0）: `third_party/sokol`（app/gfx/glue/time/log/fetch，pin 到 commit）+
  `components/fxtk/vendor/stb`（truetype/image/image_write/rect_pack）提交入库，CI 无需联网拉依赖。
  `tools/ppm2png.c` 提供 PPM→PNG 转换。

- **sokol PC 后端（P2，开发中）**：`fxtk_sokol_driver.c` + `main_sokol.c` + `fxtk_font_stb.c`
  （stb_truetype 文本层）+ `gpu_raymarch_stub.c`；`make fxtk_sim_sokol` 构建。
  - sokol_app 回调 → **事件环形队列** → 框架既有的轮询契约（`fx_driver_t` 零改动，ESP32/无头测试不受影响）
  - 绘制走**全批处理**：CPU 侧攒顶点+索引 → 每帧各上传一次 → 逐批 `sg_draw`（顶点带色，换色不打断批次）
  - 软件像素层（文字/抗锯齿/离屏画布）每帧一次整屏上传；截图在 pass 内、交换前回读
  - **持久离屏画布 + 整屏 blit**：与 SDL 驱动同构，保证脏矩形重绘框架的静态内容跨帧保留
  - 文本不再依赖 SDL_ttf/SDL_Renderer（stb_truetype 光栅 + LRU 纹理缓存 + 离屏像素路径）
  - 首个像素级对照：同一页(波形)SDL 215 色 vs sokol 209 色，各主色像素数差 < 1%
- **`fx_image_load` 迁到 backends/stb**：删除 `fxtk_image_sdl.c`，图片解码不再依赖 SDL_image
  （PNG/JPG/BMP/GIF/TGA 全支持，ESP32/无头环境同样可用）。

### 修复（sokol 后端，实测驱动）
- **颜色整体 R/B 互换（严重）**：`SG_VERTEXFORMAT_UBYTE4N` 是把**内存第 0 字节**喂给 vec4.x，
  小端下直接写 `0xAARRGGBB` 得到的是 `vec4(B,G,R,A)` → 片元 `frag_color = vcol` 让整屏红蓝互换
  （红按钮显示成蓝色）。顶点色现在与纹理路径统一走 `rgba_pack`（内存 R,G,B,A）。
  字体纹理层此前按 B,G,R 写（同一个错误结论的产物）也一并纠正。
- **"颜色已修好"的误判根因**：`fx_screenshot` 约定驱动 `read_pixels` 交出 `0xAARRGGBB`，
  而 sokol 驱动直接回传 `glReadPixels(GL_RGBA)` 的原始字——回读的 R/B 错误与渲染的 R/B 错误
  **互相抵消**，截出来的 PNG 看着正确、屏幕上却是错的，于是把"顶点直接写 0xAARRGGBB"当成了实测结论。
  现在回读显式搬一次字节，**截图与屏幕逐像素一致**（已用 X11 抓屏对照验证）。
- **图片页/画板页闪退**：所有图片共用一张 `s_img_tex`，而 sokol 校验"同一帧同一图片只能
  `sg_update_image` 一次"，一帧画第二张图就 `VALIDATE_UPDIMG_ONCE` → panic → abort。
  改为**图片池**（8 张轮转，暂存缓冲共用：GL 的 image update 是立即上传，安全）。
- **拖动/操作延迟高**：sokol_app 按系统速率逐个投递鼠标移动事件，而框架 `fx_poll` **每帧只消费一个**
  touch 事件（与 SDL 驱动同款语义），逐个入队会让界面用的坐标落后指针 100~200ms（实测排队
  max=216ms/avg=101ms、队列深度 15+）。改为**移动事件合并**（同状态时覆盖队尾，按下/抬起边沿原样入队），
  与 SDL 驱动"只保存最新鼠标坐标"等价 → 实测排队 max=0.0ms、队列深度 1、每帧 3 个事件也不积压。
- **3D 页用不了 GPU**：生成的 GLSL 把 `u_rect/u_time` 放在 `uniform` 块里，而本版 sokol 的 GL 后端
  用 `glGetUniformLocation` **逐个名字**定位成员——块成员拿不到 location → `sg_apply_uniforms` 直接
  `continue` 跳过，参数永远传不进去。改用松散 uniform，并把 3D 页接到 `fx_raymarch_available()` /
  `fx_draw_raymarch()`（满分辨率、不占 CPU 像素、不回读）。GPU 成为默认，"GPU: 开/关"按钮可切回 CPU 路径对比。
- **验证工具补齐**（两个后端对齐，便于 CI 与金图）：`FXTK_CLICK` / `FXTK_CLICKS`（多段点击，测跨页残留）、
  `FXTK_DRAG[,帧号]` / `FXTK_DRAG_LOOP`（持续拖动，模拟 125~1000Hz 鼠标）、`FXTK_SHOT[_AT]`、
  `FXTK_QUIT_AFTER` 现对 SDL 驱动同样可用；`FXTK_STAT=1` 输出**分段耗时**（输入排队/整帧/像素层/提交/
  图片数/文本纹理数与淘汰）——只报 fps 判断不出"手感延迟"。

### 新增（P3 GPU 抗锯齿, 第一层）
- **控件层 SDF 抗锯齿**（`fx_set_widget_aa(level)` 0/1/2, **默认 1**）: 圆角矩形填充/描边不再逐行拼,
  而是由驱动一次 draw 完成, 片元按到边界的**有符号距离**求覆盖度（`0.5 - d/fwidth(d)`）→ 边缘天然平滑。
  驱动钩子 `fill_rect_round` / `stroke_rect_round`；SDL/ESP32 无此钩子时自动回退原逐行路径（API 不变）。
  实测(图片页): 命令数 **1184 → 7**、顶点数 5162 → 212；压测页顶点 5996 → 3212, fps 不变。
  档位含义: `0=关`, `1=SDF`(默认), `2=1+图元羽化`(线段/圆/弧, 待做)。
  与画布 CPU AA（`fx_set_aa` 的 v2.2 语义, 默认仍关, 开销大）**解耦**：`fx_set_widget_aa()` 只动 GPU 层。
- **掉帧自动降档** `fx_aa_autodegrade()`: 驱动检测连续掉帧后调用, 降一档并打印一次日志（路线图 §3.3）。
- `FXTK_AA=0|1|2` 环境变量: 同页同帧 A/B 对比截图用（已用于目视核对圆角过渡像素 52→68）。

### 新增（P3 GPU 抗锯齿, 第二层）
- **图元层羽化线段**（档位 2）: 线段扩成四边形, 局部坐标沿线段轴向, 片元用**胶囊距离**羽化边缘 ——
  任意角度的斜线都不再有阶梯。与圆角矩形共用同一条 SDF 管线（`vsdf.z < 0` 表示胶囊, `|z|` 为半宽）。
  框架侧 `fx_draw_line_plain` 在档位 ≥2 且非离屏/非变换上下文时改走 `draw_line_aa` 钩子;
  无钩子（SDL/ESP32）自动回退原双三角硬边路径。实测波形页: 颜色数 234 → 575, 波形线周围过渡像素 0 → 5916, fps 仍 60。
- 档位含义定为: `0=关`, `1=SDF 控件层`(默认), `2=1+图元羽化`。`FXTK_AA=2` 可即时对比。

### 修复（P3 期间挖出的三个真 bug）
- **离屏 pass 的裁剪矩形被垂直镜像（严重, 影响所有紧裁剪绘制）**: sokol 的 render-target pass
  裁剪原点是左下, 而框架给的矩形是左上原点。传 `origin_top_left=true` 会让裁剪框上下翻转 ——
  表现一: 控件用自己的紧裁剪时被**整块裁掉**（SDF 圆角填充全部消失, 排查了半天）;
  表现二: 画布裁剪"看起来正常"其实只是画布矩形接近满屏、镜像后仍大面积重合的巧合。
  四种组合实测后定为 `sg_apply_scissor_rect(x, y, w, h, false)`（直接用屏幕坐标 y）。
- **顶点属性与结构体字段顺序必须一致**: 给顶点加 SDF 参数槽时, 先漏声明第 4 个属性、
  再是字段写在末尾（颜色读到偏移 32 处）—— 两次都表现为**整屏全黑**, 且没有任何报错。
  现在 `vtx_t{pos,uv,color,sdf}` 与 `layout.attrs[0..3]` 严格同序, 注释写明"别再改顺序"。
- **SDF 着色器不能复用带纹理绑定的 shader desc**: 复用会让 SDF 管线要求 view/sampler 绑定,
  未绑定直接 `VALIDATE_ABND_EXPECTED_VIEW_BINDING` panic。改用独立 desc。

### 新增（最小窗口尺寸限制 —— 观感保护）
- **现象(用户反馈)**: 窗口能被拖到很小, 设计空间 480x272 被压到 1:1 以下 —— 控件互相挤压、文字重叠, 观感很差。
- **修法**: 在裁剪版 sokol_app 的 X11 建窗处设 WM 尺寸提示 `PMinSize = 480x272`(与框架设计分辨率一致)。
- **实测**: `xprop -id <窗口> WM_NORMAL_HINTS` → `program specified minimum size: 480 by 272` ✓
- 说明: 这只是 hint, 少数 WM 会忽略(属窗口管理器行为, 不在框架可控范围); 已加注释说明。

### 修复（sokol 版字体看着偏小 → 与 SDL_ttf 的字号语义对齐）
- **根因**: 字号语义不同。SDL_ttf 的 size 是 **EM 大小**;而 stb 层用的是 `stbtt_ScaleForPixelHeight`,
  它让 **ascent+descent 等于 size** —— 而多数字体(尤其中文)的 ascent-descent 比 EM 大 ~15%,
  于是同样名义字号在 sokol 版渲染更小(用户反馈"换了 sokol 之后字体略小")。
- **修法**: 改用 `stbtt_ScaleForMappingEmToPixels`(EM 映射), 与 SDL_ttf 语义一致。
- **实测(同尺寸对拍)**: 同一页同一段提示文字, SDL 版(bench @1280x720)墨迹 282 像素 vs
  sokol 版(改后)287 像素 → **差 1.8%**(改前约小 15%)。
- 字体尺寸变化影响所有页面 → 已 `make golden-update` 更新 20 张金图基线。

### 修复（输入法候选窗位置 —— 跟随光标, 已由用户实测确认）
- **现象**: 输入法能用后, 候选/预编辑窗**位置不对**(不在光标处)。
- **根因**: IC 建的是 `XIMPreeditNothing` 样式 —— 输入法只能自己猜位置, 客户端没告诉它光标在哪。
- **修法(完整版, 四段链路)**:
  ① 框架新增 `fx_set_ime_pos(x,y)` 与驱动可选钩子 `ime_pos`, textedit 画光标时上报**屏幕坐标**;
  ② sokol 驱动 `drv_ime_pos` → `sapp_x11_set_ime_spot()`;
  ③ 裁剪版 sokol_app 把 IC 换成 **`XIMPreeditPosition`**(带 `XNSpotLocation` + `XFontSet`;IM 不支持时回退 `PreeditNothing`),
     并导出 `sapp_x11_set_ime_spot()` 实时更新 spot;
  ④ 无输入法/无钩子时整条链路空转, 不影响其它后端。
- **实测确认(用户截图)**: 第二个输入框内键入 `nihao`, 预编辑串 `ni hao` 与候选列表
  (`1 你好 2 你好 3 逆号 4 你 …`)**正好贴在输入框光标下方** ✓

### 修复（中文输入法在 sokol 版可用 —— 给 vendored sokol_app 补 XIM）
- **现象**: sokol 版无法用输入法打中文(界面显示中文一直正常, 受限的只是键盘输入)。
- **排查过程**(逐步收窄):
  ① `xprop -root` 显示 `XIM_SERVERS=@server=fcitx`、locale 为 `zh_CN.UTF-8` → **服务与 locale 都没问题**, 是客户端没接;
  ② 上游 sokol_app **从不创建输入上下文**(`XOpenIM`/`XCreateIC`/`XSetICFocus` 出现 0 次);
  ③ 补上后日志显示 `XOpenIM=ok` / `XIC=ok`, 但打字仍是拉丁字符 → 继续查;
  ④ 发现 sokol_app 里那处 `XFilterEvent` 在 **selection/XDND 回调**里, **按键路径根本没做输入法过滤** ← 这才是根因。
- **修法**(全部在 `third_party/sokol/sokol_app.h` 的 X11 分支, 本项目裁剪范围内, 已在代码里标注"本项目本地修改"):
  ① 惰性创建 XIC: `setlocale(LC_ALL,"")` + `XSetLocaleModifiers("@im=fcitx")` + `XOpenIM` + `XCreateIC`
     (`XIMPreeditNothing|XIMStatusNothing`) + `XSetICFocus`;
  ② **事件循环取到事件后立刻 `XFilterEvent`, 组字期间的事件直接 `continue`**(关键);
  ③ 按键处理改用 `Xutf8LookupString`, 组字结果按 UTF-8 **逐码点**仍走原 CHAR 事件通道(上层驱动零改动);
  ④ 没有输入法环境时 `XOpenIM` 返回 NULL → 完全退回原 `XLookupString` 路径, 行为不变。
- **实测(端到端)**: 本机 fcitx5(带 rime)在跑 → 启动 sokol 版 → 点进输入框 → 注入 `ctrl+space` + `nihao` + `space`
  → 截图显示输入框内容为 **`hello 你好你好`**(原默认文字 + 组字上屏的"你好")✓
- 顺带: 之前 README「已知限制」里"中文输入不可用"那一条已改写成"已解决"。

### 修复（v2.4.1 止血：SDF 控件填充在混排场景下退化 → 默认关闭）
- **现象(用户反馈, 编译产物同样存在)**: 图形页"切换模式"按钮只画出一圈蓝色边界 + 中心一点,
  看着是"白底 + 蓝边 + 蓝字", 其余控件正常。
- **量化**: 该按钮区域内的按钮色像素 **1635**(正常约 9095);中心点采样 (135,198,248) = 按钮蓝与底色的 50% 混合
  —— 这是 SDF 距离场 `d≈0` 的典型特征, 等于**四边形的半宽/半高参数没送到片元**, 实心填充退化成边界环。
- **已排除**: ①与按钮圆角无关(改回 4 后交界正常, 但此按钮纹丝不动); ②与伪 3D 无关(图形页模式 0 同样 1635);
  ③`FXTK_AA=0`(旧逐行填充)下完全正常(**1635 → 9095**)。
- **止血措施**: 控件层 SDF 填充**默认关闭**(`s_widget_aa = 0`), 保证默认观感正确;
  能力保留为显式开启 —— `fx_set_widget_aa(1)` 或 `FXTK_AA=1`。
- **根因未定位(如实说明)**: 嫌疑集中在 `emit_round` 发出的参数与 `pip==4`(quadwarp)混排时的状态交互,
  但本会话余量不足以完成定位;已在代码里写明 TODO 与复现口径(图形页切到伪 3D 模式, 量按钮区按钮色像素)。
- 附带: 该路径当初只验证了控件页(命令数 1184→7、单测与金图都过), **没覆盖"画布 + 文字 + quadwarp 混排"** —— 验证面不够宽的老问题。
- 已重建全部产物(Linux 中英 / Windows 中英 exe / 动态库中英)并重打四个发布包; `make test` 2/2 PASS; 金图基线已更新。

### 修复（按钮圆角把成组网格画"崩"了）
- **现象(用户反馈)**: 演示键盘那 9 个按钮的四角露出页面底色, 四个格子交界处出现白色小菱形, 整片网格看着像坏了。
- **根因**: P5 按钮那轮把圆角从 4 加到 7 —— 单个按钮更"软", 但**按钮常被成组紧密排列**(演示键盘、
  工具栏), 每个格子圆角一露就露底色。**按钮圆角必须保守**, 需要更圆的场景(卡片/胶囊标签)另有令牌。
- **修法**: `FX_TOK_RADIUS_BTN` 回到 **4**(token 注释里写明原因, 免得以后又有人"顺手调圆")。
  P5 那轮真正的收益(描边加深 25%、按下整块压暗)保留。
- **实测**: 四格交界窗口内露底像素 **6 → 0**; 两版截图 md5 不同(确认修复真的生效)。
- **度量教训(记下来)**: 我第一版用"整片键盘区的底色像素数"做对比, 两次都得到 39130 一模一样 ——
  因为那个数字被 1px 缝隙主导, 完全淹没了圆角差异。**要测交界处的细节, 度量窗口就必须只含交界处**。
- 刻意改观感 → 已 `make golden-update` 更新基线。

### 新增（P5 审美迭代 9/9: 标签 —— P5 收官）
- 带底色的"色块标签"(如"颜色显示区"那种色条)由硬直角改圆角(令牌 M)。
- **自保护规则**(写进注释): 文字是用 `fx_draw_text_c` 铺一块底色矩形画上去的, 若文字块够到四角就会把圆角重新切方 ——
  所以只在"文字块四周留白 ≥ 圆角半径"时才圆, 否则保持方形(宁可不圆, 也不出现半圆角)。
- 效果刻意克制: 只有色块标签的四个角变化(同源 bench 差异 28 像素); 普通纯文字标签本就没有可圆的形状。
- `make test` PASS; 已 `make golden-update`。

### 新增（P6: ESP32 编译冒烟）
- `tools/esp32_smoke.sh` + `make esp32-smoke`: **不需要 ESP-IDF 工具链**的接口级冒烟 ——
  用最小假 IDF 头(框架在 ESP32 下只用到 `esp_log_write`/`esp_timer_get_time` + FreeRTOS 的
  `vTaskDelay`/`pdMS_TO_TICKS`)+ `-DESP_PLATFORM` 对 6 个核心文件做 `-fsyntax-only` 检查; 已接进 CI。
- **抓到一个真 bug**: `fxtk_backends.c` 在 ESP32 路径里调用 `vTaskDelay(pdMS_TO_TICKS(...))`
  却**没有包含 FreeRTOS 头**, 靠别处传递包含侥幸编过 —— 已补 `freertos/FreeRTOS.h` + `task.h`。
- **把测试本身也验证了一遍(负向验证)**: 第一版冒烟"通过"其实不可信 —— C99 下**隐式函数声明只是警告**,
  故意调用一个不存在的 `esp_*` 函数居然编过了。加 `-Werror=implicit-function-declaration`
  等四条升级为错误后, 负向用例被正确抓住, 真正的缺失包含也随即暴露。
  教训: 一个"通过得太容易"的检查等于没有检查, 必须先用负向用例证明它能抓到错。
- 不覆盖: `fxtk_font.c`(SDL_ttf 文本层, ESP32 用另一套文本层)、链接与真机运行(需 IDF 与硬件)。

### P5 收官小结(9/9)
按钮 / 输入框 / 滑杆 / 标签页 / 列表 / 进度条 / 复选框 / 卡片 / 标签 全部过了一遍。回头看,
**9 项里有 7 项的"改前问题"都是同一类: 圆角与留白不一致**(硬编码 4、硬直角、选中行顶格、
圆角填充配直角描边、圆角+直角描边矛盾、屏幕底板与卡片不分)。这正是设计令牌要解决的问题 ——
现在全部控件从同一套令牌取圆角/留白/描边比例, **改一处即可统一换肤**。
量化: 7 轮零额外绘制调用; 标签页那轮顺带把 12 个标签从 ~60 次绘制降到 ~3 次;
期间靠"看图评审"救回过一次可用性倒退(标签页文字对比度)。

### 新增（P5 审美迭代 8/9: 面板/卡片）
- **框架**: `fxtk_draw_panel` 由硬直角改圆角, 规则是实用判据 —— **铺满整屏的面板(页面底板/根面板)保持方形**,
  其余(卡片)圆角: 底板露圆角会在四角透出窗口底色, 那是 bug 不是美化。带描边的面板描边也从
  `darken(bg)` 换成 18% 混合(token 化方向一致)。调用次数不变。
- **演示**: 控件页加了一张**圆角 + 1px 描边的白色卡片**, 托住整组"颜色选择器" —— 这是框架面板能力的
  真实用例, 也让"卡片"这个 P5 项有可看的前后对比(同源 bench 对比: 差异 22.24% 像素, 最大通道差仅 26,
  即"整片底色轻微变化 + 圆角边缘", 无突兀色块)。
- **顺序坑(已写进注释)**: 同级新控件排在链表头、绘制时先画(=最底层), 所以**卡片必须最后创建**才能托在下面;
  另外 `hit_test` 会跳过 PANEL, 所以卡片不会挡点击。
- `make test` PASS; 已 `make golden-update` 更新基线。

### 新增（P5 审美迭代 6+7/9: 进度条 + 复选框）
- **进度条**: 轨道/填充/描边由硬直角改圆角(圆角按高度收敛, 短填充不会因圆角过大而变形);
- **复选框**: 方框由硬直角改圆角(令牌 S, 与输入框/列表同一套语言), 勾选标记形状不变; 留白走令牌;
- 两者**调用次数都不变** → 压测开销不变。
- 同源对比(金图 demo_p0 ↔ 重建后的 bench 渲染): 差异 100/921600 像素(0.01%), 放大可见绿色填充两端与轨道端头变圆。
- **过程坑(记下来免得再犯)**: `make` 只构建 `fxtk_sim`(sokol), **不会重建 `test/bench`** ——
  我第一次做同源对比时 bench 还是旧二进制, imgdiff 报"完全一致"差点让我以为改动没生效。
  做金图/同源对比前必须先 `make -B test/bench`(`tools/golden.sh` 内部自己会重建, 所以那边不受影响)。

### 新增（P5 审美迭代 5/9: 列表/下拉）
- 同类的"圆角不一致 + 顶格"问题: 列表外框原为硬直角, 选中行从 x=1 铺到 cw-2 **紧贴外框**。
- 改为: 外框圆角(令牌 S) + 选中/悬停行改成**内缩 2px 的圆角胶囊**(与标签页选中态同一套语言),
  文字左右留白改用 `FX_TOK_TEXT_PAD_X`; 滚动条配色也从字面量收进令牌
  (`FX_TOK_LIST_EDGE`/`LIST_HOVER`/`SCROLL_TRACK`/`SCROLL_THUMB`)。
- **调用次数不变**(填充/描边各 1 次, 只是换圆角版本); `make test` PASS; 已 `make golden-update` 更新基线。

### 新增（P5 审美迭代 4/9: 标签页）
- 原先是"每格铺色 + 4 条立体线"的方格倒角: 与按钮/输入框/滑杆的圆角语言不统一, 一格要 5 次绘制。
- 改为: **选中 = 圆角胶囊高亮**(内缩 2px 留出间隔, 圆角走令牌), **未选中不铺色、不画立体线**
  (直接露标签条底色) —— 视觉更干净, 且 12 个标签从 ~60 次绘制降到 ~3 次(纯收益)。
- **过程中被"看图"这一步救了一次**: 第一版改完未选中标签的浅灰字压在浅色标签条上几乎读不出来(可用性倒退),
  目视对比后改成深灰(TEXT_DIM), 选中用正文色 —— 这正是 docs/design 流程里"必须看图"的价值。
- `make test` PASS; 刻意改观感 → 已 `make golden-update` 更新基线。

### 新增（P5 审美迭代 3/9: 滑杆）
- **修掉同类不一致**: 滑块一直是**圆角填充 + 直角描边** —— 圆角被描边的直角切掉, 看着像"方块贴了个圆角",
  和按钮/输入框的圆角语言也不统一。描边改用同半径的圆角矩形, 半径比例走新令牌 `FX_TOK_RADIUS_KNOB_DIV`。
- **零额外绘制调用**(仍是 1 填充 + 1 描边) → 压测开销不变。
- 实测: 滑块区域(100x50)内差异像素可见四角变化; `make test` PASS; 已 `make golden-update` 更新基线。

### 新增（P5 审美迭代 2/9: 输入框）
- **修掉一处设计不一致**: 输入框一直是**硬直角**, 而按钮/滑杆都是圆角 —— 同屏看就是"两套设计"。
  改成圆角填充 + 圆角描边(圆角取 `FX_TOK_RADIUS_S`, 比按钮的 7 更"方"一点, 保持输入区的稳重感)。
- **零额外绘制调用**: 仍是 1 次填充 + 1 次描边(只是把 `fill_rect`/`draw_rect` 换成圆角版本),
  所以压测开销不变; 留白也从字面量 6 改用 `FX_TOK_TEXT_PAD_X` 令牌。
- 前后对比: 差异 2548/921600 像素(0.28%), 全部落在输入框四角; 放大目视可见四角变圆。
- 刻意改观感 → 已 `make golden-update` 更新基线; `make test` PASS。

### 新增（P5 审美迭代 1/9: 按钮）
- 按 `docs/design/README.md` 的流程做的第一轮控件审美(改前留档 → 改后出图 → 逐图 imgdiff → 看图评审):
  - 圆角 4 → **7**(新增令牌 `FX_TOK_RADIUS_BTN`): 触摸目标边缘更柔和;
  - 描边加深到 25%(`FX_TOK_BTN_EDGE_MIX`): 按钮与背景分离度更好, 边缘更清晰;
  - 按下态整块压暗 12%(原先只压暗顶边), 触摸屏上"按没按到"一眼可辨。
- **刻意不增加绘制调用**(只改圆角与描边颜色) → 压测页开销不变(实测 1080P/2816 控件仍 9.2ms 级)。
- 前后对比: 差异 7848/921600 像素(0.85%), 全部落在按钮上; 放大目视可见圆角与描边改善。
- 这是**刻意改观感**的一轮, 已按流程执行 `make golden-update` 更新金图基线(20 张)。

### 变更（后端策略: sokol 转为默认, SDL2 降为遗留）
- `make` / `make fxtk_sim` 现在构建 **sokol 版**（产物仍是 `./fxtk_sim`，361KB）；
  `make fxtk_sim_en` 也换成 sokol（361KB）；`fxtk_sim_sokol` 保留为别名，旧脚本/文档不用改。
- SDL 版移到 `fxtk_sim_sdl` / `fxtk_sim_sdl_en`，**明确标注为遗留**（仅对照/过渡，不再加新功能）。
- **为什么保留 SDL 代码**：`test/bench` 与 `tools/golden.sh` 依赖 `SDL_VIDEODRIVER=dummy` 做
  无头确定性渲染（CI 没有显示器，sokol 起不来 GL 上下文）—— 它现在的角色是"无头假驱动"，
  不是发布后端。发布产物一律 sokol，也是 Windows 单 exe 无 DLL 的前提。
- 实测: 默认 `make` 产物可运行出图(控件页 810 色)；`make test` PASS；金图回归 20/20 一致。

### 修复（粒子页常驻 40MB 静态内存）
- `app.c` 里 `static pt_t s_pt[2000000]` 常驻 **40MB `.bss`**，且首次进入要把 200 万粒子全部初始化 ——
  对一个以 ESP32 为目标的框架完全不可接受。
- 改为**按需分配**（`pt_reserve()` 扩容并只初始化新增区间；上限收敛到 40 万，滑杆 0~100 → 0~40 万）。
- 实测: sokol 版 `.bss` **52MB → 12.7MB**（余下是顶点/索引缓冲与控件池），粒子页渲染正常。

### 新增（P5 地基: 设计令牌）
- `components/fxtk/fxtk_tokens.h`: 把散落在 `fxtk.c` / `fxtk_widgets.c` 里的颜色与几何字面量
  收拢成一套语义化令牌(PRIMARY/SUCCESS/DANGER/TEXT_DIM/TRACK/KNOB/EDGE_DOWN/BORDER +
  圆角/轨道厚度/滑块宽度上下限)。**改这一处就能统一换肤/统一圆角**, 是后续控件审美优化的前提。
- 替换 18 处字面量(控件绘制 13 处 + 每类型默认色板 5 处);
- **本次是纯重构**: 令牌取值与改造前逐位相同 → `make test` PASS 且 **金图回归 20/20 逐像素一致(容差 0)**,
  即"没有顺手改坏画面"的机器证据。
- `docs/design/README.md`: 写入审美迭代的标准动作(改前留档 → 改后出图 → 逐图 imgdiff →
  纯重构要求金图不变 / 改观感才 make golden-update 并写清原因), 避免"我觉得更好看了"式空口评审。

### 优化（动态库再瘦身: libfxtk.so 147.8 → 119.8 KB）
- ①`--exclude-libs,ALL` + gold 的 `--icf=all`（折叠等价函数）;
  ②版本脚本 `fxtk.exports` 只隐藏内部符号（`stbi_*`/`_sg_*`/`_sapp_*` 等）。
- **踩坑记录**: 版本脚本 `local: *` 不能配 `-fvisibility=hidden` —— sokol 实现段里的 `main` 会一起被隐藏,
  而版本脚本只能"降级"符号、无法把它再提升回来, exe 链接直接报 `main` 未定义;
  更坑的是给 **exe** 也加 `--version-script` 会把 `sokol_main` 降为局部符号 → 无人引用 →
  `--gc-sections` 把整个 demo 删掉, 产物变成 6KB 空壳(实测踩到)。现在库与 exe 用两套链接参数。
- 结果: exe 62.3 → **58.4 KB**, `libfxtk.so` **119.8 KB**(−19%), 截图与静态版**逐像素一致**(最大通道差 0)。

### 实测（性能: 压测页解除帧率限制后的上限）
无头 bench(SDL dummy 驱动, 无合成器/无 vsync), 压测页跑到控件饱和:

| 分辨率 | 饱和控件数 | ms/帧 | fps |
|---|---|---|---|
| 480x272 | 202 | 0.67 | 1478 |
| 1280x720 | 1235 | 4.34 | 230 |
| **1920x1080** | **2819** | **9.0~9.3** | **107~111** |

- 图形窗口下即使 `FXTK_NOVSYNC=1` 也仍是 60fps: **GNOME 合成器**把窗口统一限在 60Hz, 应用侧关 vsync 绕不过去
  —— 所以上面的数字才是框架的真实上限(poll 3.1ms + present 6.0ms)。
- 与路线图里记的 v2.3 基线(2816 控件 8.0ms/125fps)相比慢约 13%, **需进一步查**(present 占大头)。

### 新增（动态库打包 —— 多示例共享同一份框架）
- `build_shared.sh` + `make shared`: 把框架拆成 **`libfxtk.so`**(核心 6 个 .c, 与后端无关) +
  **`libfxtk_sokol.so`**(sokol 平台层 + stb 文本; `SOKOL_*_IMPL` 只在这一个 TU 里) + app 层 exe。
  rpath 用 `$ORIGIN`, 整包拷到任何位置都能直接运行(实测拷到 /tmp/bundle 正常启动)。
- **体积**: exe **361KB → 62.3KB**(5.8 倍); 两个库 147.8KB + 326.4KB, 多个示例/多语言版共用同一份。
- **正确性**: 同一页截图与静态版**逐像素一致**(最大通道差 0), 证明拆分不影响渲染语义。

### 修复（图形页与 SDL 版不一致: 旋转贴图整块消失）
- **根因**: sokol 驱动的 `blit_img_rot` 自 P2 起一直是空实现(注释写着"走 quadrilateral"待办),
  而图形页正好用 `fx_draw_image_rot` 画两张旋转图片 —— 于是那两张图在 sokol 后端**完全不见**,
  与 SDL 版一眼可见的差别。
- **修法**: 用 P4 的 GPU 真透视四边形实现(旋转是仿射特例, 每角权重恒 1, 硬件做旋转+双线性);
  语义与 SDL 驱动严格对齐: 以 (cx,cy) 为中心、尺寸 dw x dh、角度取 **-ang 度**
  (SDL_RenderCopyEx 正角为顺时针, 框架传的是逆时针角)。
- **实测**: 修前后对比截图可见两张旋转图片恢复; 与 SDL 版的差异从"结构性缺失"降为动画相位差。

### 修复（压测页在 1280x720 段错误 / Windows 崩溃 —— 无限递归爆栈）
- **根因**: 上一轮修"滑块残影"时, 我把立即重绘改成了 `redraw_region()`(会遍历控件树),
  于是形成递归环: `draw_widget → redraw_region → redraw_widget_now → fx_set_value → 控件回调 → draw_widget …`,
  直接把线程栈压爆。压测页(2816 控件)在大分辨率下必崩 —— 这正是用户 Wine 下
  `virtual_setup_exception stack overflow` 以及金图跑批 `demo_p8 渲染失败` 的原因。
- **修法**: 加绘制重入计数 `s_draw_depth`(=在 draw_widget 外层计数), 绘制期间到达的"立即重绘"
  只标脏交给本帧统一重绘, 不再嵌套遍历。
- **实测**: `SDL_VIDEODRIVER=dummy ./test/bench 30 8 1000 1280 720 out.png` 修复前 3/3 段错误(exit 139),
  修复后 3/3 正常出图 + ASan 零报错; 同时滑块残影修复未回退(滑杆区纯白像素仍为 805)。

### 修复（Linux 无法导入图片）
- **两个真 bug**: ①文件过滤器是往 **96 字节小缓冲**里反复拼 `--file-filter`, 6 个扩展名必然截断 →
  zenity 收到畸形参数直接失败; ②zenity 失败后**没有回退 kdialog**(哪怕系统里装着)。
- **修法**: 过滤器改成**单一** `--file-filter='图片 | *.png *.jpg …'`(不再拼接); zenity 失败继续试 kdialog;
  标题里的引号/换行先净化; 新增 `FXTK_PICK_DEBUG=1` 打印实际命令行便于排查。
- **实测(用假 zenity/kdialog 脚本, 不弹窗)**: 过滤器串为 `*.png *.jpg *.jpeg *.bmp *.gif *.tga`;
  正常路径返回选中文件; 把 zenity 换成"失败"脚本后**正确回退到 kdialog** 并返回其选中文件。
- **新增无头导入通道** `FXTK_IMPORT=<路径>`: 不走系统对话框直接导入(服务器/CI 可用)。
  实测: 设该变量启动 → 图片页画布出现导入图内容(11137 色 / 9290 深色像素)。

### 新增（P6 金图回归）
- `tools/imgdiff.c`: 零依赖像素比对(vendored stb), 输出差异像素数/最大通道差 + 差异可视化 PNG。
- `tools/golden.sh` + `make golden` / `make golden-update`: 无头渲染 10 个画布示例(480x272, 纯软件驱动)
  与 10 个演示静态页(1280x720, SDL dummy)共 **20 张**金图, 与 `test/golden/` 逐像素比对;
  容差可选(`GOLDEN_TOL=2`)。**天然非确定的 p4(3D 页画 FPS 标签)与 p11(读真实文件系统+悬停)已排除**并在脚本里注明原因。
- 实测: 20/20 一致(容差 0); 自检: 拿两张不同的图比对 → 报 116548/130560 像素不同(89.27%), 证明检测有效。

### 修复（伪 3D"到后面就没了"）
- **场景周期性变空**: 伪 3D 原本让整个世界绕相机**连续旋转**, 转到背面时整条走廊都落在相机后面,
  所有四边形被投影丢弃 → 画面整个空掉(HUD 里四边形数从 105 掉到 7)。
  用户反馈"伪3D怎么到后面没了"就是这个。改为**有界摆动**(±22°, 周期约 14s), 走廊永远在相机前方。
- 实测: 帧 200 / 700 / 1500 / 2400 都有稳定几何(砖墙 9.2万~18.7万像素, 地板 9.2万~14.2万),
  修复前帧 1500 两类都是 0。

### 新增（P6：Windows 单 exe 无第三方 DLL）
- **驱动在 Windows 上也改用 OpenGL(GLCORE)**, 不再用 D3D11: ①D3D11 要另写 HLSL, 而全部着色器都是
  GLSL 330; ②D3D11 后端下 `glReadPixels` 截图失效(金图回归没依据)。Windows 自带 opengl32.dll, 正好。
- 新增 `demo-main/build_win_sokol.sh`: 不链 SDL, 只链系统库 + `-static -static-libgcc`
  (否则 raymarch 的线程会引出 `libwinpthread-1.dll`, 又变成要带 DLL)。
- **实测达标**: `dist/win_sokol/fxtk_sokol.exe` 的 `objdump -p` 只剩 Windows 系统 DLL
  (comdlg32/GDI32/KERNEL32/msvcrt/ole32/SHELL32/USER32), **无 SDL2.dll / SDL2_ttf.dll / libwinpthread**。
- 体积 431KB: 超过路线图 ≤250KB 的口径(那是 SDL 时代的 demo 目标; sokol 后端自带 sokol_app+gfx+glue
  与 stb_truetype)。**关键项"单 exe 无 DLL"已达标**, 体积项待定口径或后续再瘦。

### 新增（P4 第二部分：图形页伪 3D demo）
- 图形页新增第 4 个模式「伪3D(四边形形变)」: 场景**全部由 `fx_draw_image_quad` 拼出, 没有 3D 管线** ——
  地板/天花板(每格一个四边形, 近大远小)、走廊两侧砖墙(按 z 分段的四边形序列)、
  旋转纹理立方体(6 个面各一次形变 + 画家算法按深度排序)、公告板精灵(屏幕空间四边形, 永远正对相机)。
- HUD 显示 `四边形数 · fps · 形变路径(GPU/CPU)`; 新增 `fx_quad_warp_gpu()` 供 HUD 判断。
- 驱动新增**一帧内上传去重缓存**: 同一张源图(指针相同)只上传一次。没有它, 上百个四边形会耗尽
  图片池(第 8 张之后的上传被丢弃)—— 表现为"画面全空, 但 HUD 显示画了 94 个四边形"(实测踩到)。
- 实测: 105 个四边形 / 1280x720 下 fps 60(GPU 形变路径)。

### 修复（"脏区未清除"的真正根因 —— 拖滑杆留一串滑块残影）
- **`redraw_widget_now()` 立即重绘不擦背景（严重）**: 按钮/滑杆/进度条/复选框的"立即重绘"分支
  只设了裁剪就把控件画上去, 完全不擦旧像素。于是拖动滑杆时, 每个中间位置都留下一个白色滑块,
  拖一次就攒出一排残影（用户截图里滑杆区域那一片等间距条纹就是这个; 文本光标、进度条同理）。
- 修复方式: 立即重绘改为与脏区路径 **同语义** —— 调用 `redraw_region()`（先用窗口背景铺满该矩形,
  再重画所有与之相交的控件, 容器自己会铺自己的底色), 所以放在彩色卡片上的控件也不会被凿出洞。
- 实测证据（滑杆区域内纯白像素, 单个滑块约 1000）: 拖动前 **6094 → 修复后 805** ✓;
  目视对比: 修复前拖动路径上 8 个滑块残影 → 修复后仅当前滑块一个。
- 复现方法（已固化, 供回归）: `FXTK_CLICKS="80,80,60" FXTK_DRAG_LOOP="390,604,790,604,8,1,120"`
  + `FXTK_SHOT`，然后数滑杆矩形内的纯白像素数。

### 新增（P4 第一部分：GPU 真透视四边形）
- **驱动实现 `draw_image_quad` 钩子**（框架侧早已就绪, 缺的一直是驱动）: 新增 `quadwarp` 管线 ——
  顶点着色器把**每角透视权重 d_i 放进 `gl_Position.w`**, 硬件据此做透视校正插值 uv;
  片元着色器与普通贴图完全相同(复用 `fs_tex_src`)。这是"两个三角形各做仿射 → 对角缝"的正解:
  单次 draw 即透视正确。权重由 `fx_quad_corner_weights()` 从单应算出(上一轮已验证)。
  退化/自交四边形回退成包围盒直绘(与框架 CPU 路径的回退语义一致)。
- 图片上传逻辑抽成 `img_upload()`, 与 `drv_blit_img` 共用图片池; 新增 `pip==4` 命令类型。
- **修框架一处契约错**: GPU 钩子拿到的是**屏幕坐标系**, 而框架只给裁剪矩形加了画布原点偏移
  (`s_ox/s_oy`), 四角坐标原样传出 → 整幅图偏移一个画布原点(实测偏 (41,152))。
  现在四角同样加上偏移; CPU 路径不受影响(它在离屏缓冲里按局部坐标画完再整体 blit)。
- **验收实测**: 同一张图片、同一个被拖歪的四边形, GPU 与 CPU 两路径逐像素比较 ——
  差异 >8 级的像素 **0 个**(0.000%), 其余 28.8% 差异均在 8 级以内(两条路径双线性采样相位的正常差别),
  目视两图完全一致。A/B 开关 `FXTK_NO_QUADGPU=1` 可强制回 CPU 路径做对照。

### 工程链
- 构建清单同步新增 `fxtk_backends.c`（Makefile / build*.sh / CI / ESP32 CMakeLists）；Win32 侧补 `-lcomdlg32`。
- `tools/spike/README.md` 记录 sokol 迁移的 7 个坑位（EGL 上下文类型、GLSL 310 es、uniform block 名、
  surfaceless 无默认帧缓冲、stdout 缓冲、mingw 链接等）。

### 测试
- 无头测试扩至 14 节：新增 [13] 后端服务层（随机可复现/边界、路径、文件往返+追加、PNG 往返、
  偏好持久化、能力/时间单调、截图优雅失败）与 [14] 四边形形变（四角精确映射、逆单应回代、退化拒绝）。
- 真实后端与 stub 后端**都**跑同一套测试。

## v2.3

> 本版次随发布做了一次全面审查, 覆盖工程链(构建/CI)与正确性(渲染/核心/平台)两部分。
> 所有修复均经 12 节无头测试、28 个目标干净构建、7 个画布示例修复前后像素级(PPM)回归、
> ASan+UBSan 全量清洗与真实 demo 运行验证。

### 新增
- **渲染吞吐基准 `demo-main/test/bench.c`（`make bench`）**：dummy 驱动无 vsync 测纯吞吐，可注入窗口 resize
  模拟大屏、切换任意页、输出「控件数 / ms-per-frame / poll / present」分段耗时，并支持回读渲染目标存 PPM
  做 A/B 像素回归。压测页（页 8）在 1920×1080 下自动增长到 2816 控件，是本次性能问题的复现入口。
- **可选控件编译（减小体积）**：`fxtk_internal.h` 新增 `FXTK_WIDGET_*` 配置宏（默认全 1）。用 `-DFXTK_WIDGET_XXX=0` 编译时裁掉对应控件的**绘制/创建实现**，减小二进制（为 ESP32 等体积受限平台）。可裁剪：BUTTON/LABEL/GRID/CANVAS/SLIDER/PROGRESS/CHECKBOX/PANEL/TAB/IMAGE/TEXTEDIT。
  - 实现：`fxtk_widgets.c` 各控件绘函数、`fxtk_extra.c` 的列表/下拉用 `#if FXTK_WIDGET_XXX` 包裹；`fxtk.c` 的 `draw_widget`/`redraw_widget_now`/`draw_canvas_only` 对应 case 用 `#if` 包裹。
  - 验证：默认全开行为不变；裁掉按钮+复选框 170KB→142KB，且编译/链接通过、无 undefined；甚至 `FXTK_WIDGET_CANVAS=0` 也能编译；关闭 list+drop 后无头测试仍通过。
- **标签页侧边栏方位 `sidebar(side)`**：标签条可放上(`FX_TAB_TOP`)/左(`FX_TAB_LEFT`)/右(`FX_TAB_RIGHT`)/下(`FX_TAB_BOTTOM`)四边。英文标签较长时常用左右侧（`FX_TAB_SIDE=88` 宽），顶部/底部用 `FX_TAB_H=24` 高；`fx_draw_tab`/命中/页码计算均按方位适配。用于 v2.3 国际化（英文标签更长）。
- **国际化（i18n）**：新增英文文档 `docs_en/`（README_en/quickstart_en/api_en/guide_en）与英文 demo `demo-main/app_en.c`（左侧边栏放长英文标签）；新增 Makefile 目标 `make fxtk_sim_en` 构建英文 demo；中文保持 `docs/`+`app.c`。英文文件一律 `_en` 后缀。
- **自动裁剪 `tools/autotrim.sh`**：扫描源文件用到的控件工厂宏，自动输出"未使用控件"的 `-DFXTK_WIDGET_XXX=0` 开关，无需手动跟踪（示例 ex01 100KB→88KB）。
- **内存微优化**：文本贴图缓存 `TEXT_CACHE_SIZE` 256→64（省缓存内存，命中不足自动重建）；`FXTK_MAXW` 真正生效（限制窗口上限，防大窗口撑爆窗口尺寸表面/GL 目标）。注：demo 的 ~180MB 驻留基准为 SDL2+GLES2 驱动基线（非泄漏，近 3000 控件压测稳 60 帧）。
- **抗锯齿性能**：`aa_*` 全部改为扫描线（见 v2.2 修复）。
- **发布产物体积优化**：默认构建档改为 `-Os + LTO + gc-sections + 去 unwind/ident`——
  Linux demo 154KB→101KB（**-35%**），Windows exe 801KB→182KB（**-77%**，旧交叉脚本连 `-s` 都没加）。
  需要 -O2 调试时 `make CFLAGS="-O2 -g" LDFLAGS=` 即可。
  ⚠ mingw 坑实录: `-fdata-sections` 与 LTO 同用会让 PE 的 `.data` 实体化 ~44.6MB 零填充
  （ELF 无此问题），Windows 侧必须剔除——`build_win_cross.sh` 注释里已立牌。
- **跨平台文件 API `fxtk_fs.h/.c`**：`fx_fs_pick_dir(out,cap)` 系统对话框选文件夹（Win32 `SHBrowseForFolderW` / Linux `zenity`）；`fx_fs_list(dir,out,max)` 列目录内容（Win32 `FindFirstFileW` / POSIX `opendir+stat`），返回 name/is_dir/size/date。双平台编译通过；`build_win_cross.sh` 加 `-lshell32 -lole32`。
- **demo 组件页（文件浏览器 + 颜色选择器 + 可拖动组件）**：
  - 左列名字列表编辑器：`fx_grid_map(dense())` 网格排列输入框+"+"，文本框添加+删除，字号滑杆（12~60）缩放"示例缩放文本"。
  - 右列：可拖动组件区（3 盒可拖、clamp 画布内、带边框）；文件夹浏览器（选中文件夹预览 → 表格呈现 名称/大小/日期，竖分隔线、行灰底、长名省略号、**可拖动/滚动的平滑滚动条**（悬停变宽变蓝）、**悬停提示**（跟鼠标显示完整信息）、点击行选中+悬停边框）；`选择文件夹预览` 按钮（跨平台 `fx_fs_pick_dir`）。
- **框架层修复**：tab 子控件裁剪到 tab 自身矩形（防画到 tab 外）；`draw_canvas_only` 的 TAB case 同样裁剪；字号缓存淘汰时**不关正在用的 `g_font`**（防 use-after-free 段错误）；`fx_list_clear`/`fx_textedit_text`/`fx_set_fgcolor_w` 新增。
- **控件页颜色选择器**：两套独立 RGB（背景改按钮底色 / 文字改按钮字色），文本框无 "n/3" 计数，实时更新示例按钮+颜色显示区。
  - 注：关掉的控件仍可创建（枚举/创建宏不变），只是不绘制；请只裁确实不用且跑通的控件。

### 修复 — 工程链
- **恢复 `demo-main/Makefile` 统一构建入口**（此前宣布过它, 但仓库中并不存在, 导致 README 快速开始与 CI 全断）:
  `make` / `make fxtk_sim_en` / `make test` / `make exXX_*` / `make canvas_*` / `make clean`。
  `test` 目标显式 `.PHONY` + 真实规则, 根除"同名 test/ 目录被 make 判为最新"的假成功
  （此前 `make test` exit 0 却一行测试都没编译运行）。
- **四处源清单补上 `fxtk_fs.c`**: `build.sh` / `build_ex.sh` / `build_win.sh` / CI warnings 步骤此前漏编,
  `./build.sh` 链接必败（undefined reference to `fx_fs_pick_dir`/`fx_fs_list`）。
  现以 Makefile 的 `CORE` 清单为唯一事实来源。
- **`build_win.sh` 示例路径修正**: `examples/$EX.c` → `../examples/$EX.c`（demo-main 下不存在 examples/ 子目录）。
- **CI**: warnings 步骤编译失败时不再 `exit 0` 假装成功, 并移除形同虚设的 <64 "门禁"; windows-cross job
  在交叉编译前先执行 `setup_win_cross.sh` 下载 vendored SDL2 开发包（此前 third_party/ 不在仓库, job 必红）。
- **`tools/autotrim.sh`**: 匹配正则补 `_p` 变体（`fx_list_new_p` 等）。旧正则对只用 `_p` 变体的源码会误判
  "未用 LIST"并产出让链接失败的 `-DFXTK_WIDGET_LIST=0`——对自家 demo 即复现。
- **Windows 交叉编译依赖自举**：`build_win_cross.sh` 检测到缺编译器/vendored SDL 时自动调用
  `setup_win_cross.sh`（不再直接失败）；setup 改为幂等（已就绪秒退），工具链按 apt/pacman/dnf 自动安装，
  SDL2/SDL2_ttf/SDL2_image mingw 开发包下载带重试与解压校验（URL 已逐一验证）。
  实测：Linux 上产出 PE32+ exe + 三个 DLL，wine 冒烟进入主循环。
- **ESP32 `CMakeLists.txt`**: 补齐缺失的 `fxtk_effects.c` / `fxtk_extra.c` / `fxtk_fs.c`（旧清单组件链接必败）。
- `test/headless_test.c` 内过时的手动构建注释改为与 Makefile 一致。

### 修复 — 正确性
- **P0 渲染**: `fx_image_create` 对 >32767 的宽高返回 NULL（旧: int16 截断为负 → `fx_draw_image_ex` 越界读 SEGV, ASan 实证）。
- **渲染**: GPU 快路径（draw_line/fill_tri）补上裁剪 —— 旧"去clip保批"使被 tab/滚动/画布上下文裁剪的线条溢出到邻居控件; 行缓冲滞留像素在离屏 blit/文字 blit/旋转 blit 前先刷出（修 z-order 违例）; 负坐标画布离屏 blit 与屏幕求交（旧 `(uint16_t)` 回绕整块丢失）; `aa_arc` 负角度区间（如 -90..90）归一化+模长比较（旧跨 0 段整段丢失）, 弧端点边界像素不再丢失; `fx_fill_rect_gradient` 末行到达 c2; `fx_set_clip` 饱和防 int16 回绕; 行缓冲扩容失败不再把未写入像素当数据刷出。
- **核心**: `te_grow` 返回成败, OOM 时 `te_insert` 放弃插入（旧: 粘贴+OOM 堆越界写）; `hit_test` SCROLL 分支检查容器/子件可见性并拒绝视口外触点（旧: 点击滚动框外任意位置按 +scroll_y 命中看不见的子件）; grid 引用布局期重解析（旧: 先子后父/名字打错 → 子件 (0,0,0,0) 静默）; `percent()` 钳到 [-1,1]（旧: "100,100" int16 回绕把控件甩出屏幕）; 只读文本框禁止 Ctrl+L 清空 / Ctrl+X 剪切; `fx_init`/`unlink_free` 清理全部悬垂状态（ctx 弹层/滚轮目标/滚动状态池/extra 槽位）; scroll 状态池满退化为无缓动直滚（旧: 静默别名到 [0] 两控件互踩）; 列表弹层条目为别名指针, `fx_list_clear` 先关弹层再释放（修 UAF）, 属主删除后弹层安全停放; title/tab 标签截断按 UTF-8 边界回退; `te_next_off/te_prev_off` 判空。
- **控件**: 滑条 value=0 不再画 1px 假填充（filled-1 反向矩形）。
- **渲染性能（2816 控件压测，1920×1080，gprof 定位）**：**13.25ms → 8.0ms/帧（75 → 125 fps，-40%）**，
  框架侧 poll **6.82 → 2.85ms（-58%）**：
  - **矩形批处理**：`fx_fill_rect_round` 原来**逐行**调 `fx_draw_hline`（一个 20×16 圆角按钮 16 次驱动调用，
    该函数独占 40% 自身耗时），裁剪量恒为 0 的中间带 `[y1+r, y2-r]` 现合并成一次填充；SDL 驱动原来
    「每矩形一次 SetRenderDrawColor + RenderFillRect」（压测下 **29,113 次/帧**），现连续同色矩形攒批走
    一次 `SDL_RenderFillRects`，颜色变化 / 顶点批 / 纹理混合 / 呈现前自动冲刷，绘制顺序完全保持。
  - **文本宽度缓存**：`fx_text_width`/`fxtk_text_width_size` 原来每次都调 `TTF_SizeUTF8`，而按钮/标签每帧
    都要量文字宽度（压测下 **1276 次/帧**）——该耗时在 libSDL2_ttf 内部，gprof 看不见却是大头。现用开放
    寻址哈希缓存（字体指针 + 字符串），字符集满 75% 整体重建，字体销毁时同步失效。
  - **文本贴图缓存查找**：先比 32bit 键哈希再比字符串（旧：每次 lookup 一次 snprintf + 最多 64 次 strcmp）。
  - **控件计数 O(1)**：`fxtk_widget_count` 旧实现每次扫 4096 项（约 40μs/次，demo 每帧调用）→ 改存活计数；
    分配改为游标查找（旧实现每次从 0 扫描，压测页每帧建控件时是 O(n²)）。
  - `fx_text_width_n` 短串改用栈缓冲（逐字符测量路径免 malloc）。
  - 正确性：14 张画布渲染 + demo 静态页（输入页 / 画板页）回读像素**逐字节一致**。
- **字体**: `fxtk_put_px` 声明修正为 uint32_t（旧与定义类型冲突, LTO 实证 UB）; `fx_text_width_n`/`fx_draw_text_c_n` OOM 判空。
- **平台**: SDL 驱动 `push_pixels` 在 set_window 之前收到像素不再除零; raymarch 线程池创建失败按实际数降级（旧: 任一 pthread_create/barrier 失败 → 主线程永久死锁在 barrier）; gpu_raymarch 共享状态改锁内读取, 新增 `gpu_raymarch_shutdown`（atexit 注册）; `fx_init` 重置时同步清理 extra 模块静态池; fxtk_fs Win32 路径转换检查+限长拼接+64 位文件大小。

### 测试
- 无头测试扩至 12 节: 原有 8 节 + 新增回归 [9] 超大图像拒绝 / [10] SCROLL 隐藏子件不可点（正反例）/ [11] grid 晚绑定 / [12] percent 钳制。
- 验证矩阵: 28 目标干净构建 0 error; 7 画布示例 PPM 修复前后对比（6 个完全一致, canvas_07_aa 仅弧终点 3 像素为改善性差异）; ASan+UBSan 下无头测试与全部画布示例 CLEAN; 真实 demo（SDL dummy）运行干净。

### 说明
- **退出时堆损坏（已修，根因实录）**：1920×1080 压测长跑约 25–33% 概率在**退出时**报
  `corrupted size vs. prev_size in fastbins`（3 实例并发可稳定复现 **8/24**）。
  根因：`gpu_raymarch_shutdown` 只置 `g_quit` 就返回，而该 atexit 处理器在 `SDL_Quit` **之前**运行（LIFO），
  于是主线程拆 SDL/GL 的同时 GPU 线程仍在驱动内部使用 EGL，破坏了驱动的小块堆。损坏发生在**未插桩的
  驱动库内部**，所以 ASan（3000 帧）与 TSan 均不可见，gdb 拖慢时序也会掩盖它。
  修法：shutdown 改为**限时 join**（`pthread_timedjoin_np`，上限 2s；超时照常退出，不会把关窗口变成挂死）。
  修复后同条件并发压力 **0/12 崩溃**（对照 8/24）。
- 实测澄清: 裁剪 BUTTON+CHECKBOX 的体积收益在 .o 级约 2.3KB, 链接产物大小不变;
  此前所记 "170KB→142KB" 无法复现, 待用统一 Makefile 重新标定。

## v2.2

### 新增
- **画布学习教程** `examples/canvas/`：canvas_01_primitives / 02_immediate / 03_offscreen / 04_custom_widget / 05_image / 06_interact / 07_aa，从图元到交互到抗锯齿逐级讲解，带详尽注释。
  - 所有示例把内容写成 `cw`/`ch` 的**比例坐标**，窗口任意缩放（大/小）内容都跟随画布、不挤角、不越界；并用无头渲染验证了 480x272 / 800x480 / 200x112 都不崩坏。
- **无头渲染工具** `demo-main/test/render_canvas.c`：用假驱动把任意 canvas 示例渲染成 PPM，无需 SDL/窗口/字体即可在不同窗口尺寸下查看/回归（CI 已加入渲染冒烟测试）。
- **便捷画布 API**：
  - `fx_canvas_size(w, &cw, &ch)` — 取画布本地宽高，替代重复的 `fx_widget_rect` + 宽高样板。
  - `fx_canvas_clear(w, color)` — 一键把画布清成指定颜色，替代 `fx_set_color` + `fx_fill_rect` 样板。
- **抗锯齿（平滑渲染，默认关闭/opt-in）**：`fx_set_aa(1)` 开启（默认关，避免把一切画布改成离屏/CPU 渲染而影响按直接/GPU 绘制设计的页面，如滚动页）——`fx_draw_line`/`fx_draw_circle`/`fx_fill_circle`/`fx_draw_rect`/`fx_fill_rect_round`/`fx_draw_arc`/`fx_draw_ellipse`/`fx_fill_ellipse` 等按到图形的距离/子像素覆盖做边缘混合，边缘平滑。调 `fx_set_aa(1)` 后**画布自动离屏**以支持混合（无需手动 `fx_canvas_set_buf`），示例 `canvas_07_aa`。
  - **抗锯齿性能**：`aa_circle`/`aa_fill_circle`/`aa_ellipse`/`aa_fill_ellipse`/`aa_arc`/`aa_fill_rect_round` 由"整框逐像素 sqrt"(O(r²))/SDF 逐像素改为**扫描线**（每行 1 次 sqrt/算角内缩，只扫边缘带/边缘列 + 填充内部），约 **60× 更少 sqrt**，大圆实测 ~9.7ms、含圆角矩形 ~10.7ms/帧且边缘依旧平滑；并移除不再使用的 `sd_round_box`。
- **渐变填充**：`fx_fill_rect_gradient(x1,y1,x2,y2,c1,c2,vertical)` 在矩形内做 `c1→c2` 线性渐变（vertical=1 上下，0 左右），用于按钮/进度/背景等。
- **离屏缓冲推广到任意画布**：`fx_canvas_enable_buf` 去掉按名字（rt_cv/pt_cv/…）的性能锁，并加 4M 像素内存护栏；任何画布都能 `fx_canvas_set_buf(w, 1)` 使用离屏缓冲。
- **canvas 性能**：
  - `fx_fill_rect` 离屏路径加**逐行直写 offbuf 快刷**（不再逐像素经 `fxtk_put_px`/边界检查），大块填充（棋盘/背景）显著提速。
  - 行缓冲改为**按连续段刷新**（见"圆/圆弧修复"），既修伪影也避免多余像素上传。
- **命名颜色常量**：`FX_WINDOW_BG` / `FX_WINDOW_DARK` / `FX_UI_FG` / `FX_BTN_BLUE` / `FX_OK_GREEN` / `FX_RED_ACCENT` / `FX_PURPLE` / `FX_CANVAS_DARK`，统一各处灰色（消除 240/245 不一致）。
- **CI**：`.github/workflows/ci.yml` — Linux 构建 + 无头测试 + 示例/画布示例 + 警告报告，Windows 交叉编译。

### 修复
- **头文件 include guard 尾部落空**：`fxtk.h` / `fxtk_desktop.h` 的 `#endif` 移到文件末尾，所有声明回到 guard 与 `extern "C"` 内（修复 C++ 链接/重复包含隐患）。
- **数字宏枚举归并**：`FX_W_IMAGE`/`FX_W_TEXTEDIT`/`FX_W_SCROLL`/`FX_A_IMAGE`/`FX_A_MAXLEN` 并入 `fxtk.h` 主枚举，消除 `-Wswitch` 警告。
- **`build_win.sh`**：删除对不存在脚本 `tools/gen_gpu_stub.py` 的依赖，补上缺失的 `fxtk_extra.c`。
- **`strdup` 隐式声明**：`fxtk_extra.c` / `fxtk_font.c` 增加 `_POSIX_C_SOURCE`，严格 `-std` 下可编译。
- **圆/圆弧/椭圆渲染伪影（蝴蝶结）**：行缓冲之前按 `x0..x1` 整段 `push`，会把其它行的旧像素一起带上，导致画布上的圆/圆弧/椭圆出现“实心/蝴蝶结”。改为**按连续段刷新**（断点即刷），圆/圆弧恢复为干净描边。（用 `demo-main/test/render_canvas.c` 无头渲染复现并验证。）
- **画布随窗口缩放**：canvas 示例内容全部改为 `cw`/`ch` 比例坐标，窗口任意缩放都跟随、不挤角、不空白；无头渲染验证 480/800/200 三尺寸不崩坏。
- **窗口放大后 canvas 空白 / 控件消失（根因修复）**：`fxtk_sdl_driver.c` 的 `sdl_apply_size` 在 resize 时先把 `fb_w/fb_h` 设成新尺寸、**再**释放 `fb_rgba`，导致 `fb_ensure` 判定"尺寸未变"而**永不重新分配** `fb_rgba`；随后 `sdl_push_pixels` 因 `fb_rgba==NULL` 直接丢弃所有**软件渲染像素**（离屏 blit、圆/圆弧/描边/文本等），于是放大后 canvas 空白、部分控件消失。改为释放后置 `fb_w=fb_h=0`，让 `fb_ensure` 按新尺寸重分配。该修复覆盖 canvas03 的"放大空白"与 canvas04 的"转盘/描边消失"（软件像素在 resize 后不再被丢弃）。
- **离屏缓冲（+ 缩放限制说明）**：离屏画布在窗口**放大**时受驱动器/合成路径限制可能出空白（demo 的 3D 页也为此主动关离屏）。已在 canvas_03 标注，离屏建议用于固定尺寸/静态内容；`fxtk_draw.c` 的 `fx_canvas_enable_buf` 推广到任意画布并加 4M 护栏。
- **示例**：`ex16_dynamic` 动态按钮改用独立点击回调（修复复用画布回调导致的错位）；`ex02_widgets` 更正“grid 默认黑色”的错误注释；demo 键盘按钮删除冗余 `call()+fx_set_cb`。

### 文档
- `docs/guide.md` / `api.md` / `internals.md`：修正颜色表（16-bit vs 24-bit）、`fx_list_new_p`/`fx_drop_new_p` 第三参（页签页码）、默认缩放 2.5→1.6、默认背景 240→245、`uint16_t`→`fx_color_t`、`fx_delete` 用法（`fx_wptr`），并补写主题/滚动容器/GPU 光追三节。
- 新增画布教程说明于 `docs/examples.md`。

### 工程化
- 统一 `demo-main/Makefile`（demo/examples/test 单一源清单）。
- 无头单元测试 `demo-main/test/headless_test.c`（布局/命中/value/计数/查找删除/画布 API）。

## v2.1（历史）
- 桌面扩展完善、渲染引擎（光追/贴图/后处理）、动态压测、12 页演示。
