# 画布内窗口管理器（fxtk_wm）— 设计、接口与维护

> 这是 **单窗口框架内部**的"窗口管理"：在当前画布上按 z 序直接绘制自绘标题栏/边框/焦点高光与窗口内容。
> 它和"系统真实多窗口后端（FXTK_MW）"是两回事：`fxtk_wm` 用 fxtk 直接画出窗口外观，不占系统窗口；真实多窗口见 [multi-window.md](multi-window.md)。

## 1. 它解决什么

想让界面看起来像"桌面上的多扇窗"（标题栏、边框、圆角、焦点高光、重叠、z 序、拖动置顶），但**不依赖系统窗口管理器**，用 `fxtk_wm`：

- **直接画布绘制，无离屏纹理复制**：外框/标题栏画在当前画布上；内容通过 `fx_canvas_begin(w->cv)` 以该窗内容区为局部原点与裁剪直接绘制（`w->cv` 是一个设为不可见的画布控件，只作坐标与裁剪基准，销毁窗口时随之 `fx_delete` 释放）。因此内容不会按位图缩放变糊。
- **分辨率无关**：`fx_wm_set_ui(scale)` 缩放标题栏/边框/字号系数。
- **槽位可删除复用**：`fx_wm_remove` / `fx_wm_clear_all` 释放槽位和隐藏基准画布，不会因为开开关关把 `WM_MAXW=32` 个槽或控件池耗尽。
- **可选内置输入**：`fx_wm_handle_input` 提供点击聚焦置顶、标题栏拖动（限制标题栏不拖出舞台顶边）。

## 2. 编译与链接

`fxtk_wm.c` 是按需链接模块（默认 `make fxtk_sim` 等核心二进制不含它，避免不用 WM 的应用增加体积）。使用时把 `components/fxtk/fxtk_wm.c` 加入你的编译单元即可（无额外平台依赖，核心/无头测试均可链接）。

## 3. 数据模型与生命周期

每扇窗由 `fx_wm_add(title, style, cw, ch)` 创建并返回槽位下标 `idx`：

- `cw/ch` 作为初始窗口外框宽高（随后通常调 `fx_wm_set` 指定位置与显示尺寸）；
- 槽位下标在窗口存活期间不变；`fx_wm_remove(idx)` 后该槽位 `used=0`，下一次 `fx_wm_add` **优先复用最小空闲槽位**，返回值可能是同一个 `idx`（因此复用后旧调用方不应把旧 `idx` 当成旧窗口继续用）；
- `fx_wm_count()` 返回当前槽位上界 `s_n`（0..count-1 中可能有已删除空洞）；对空槽调用 `fx_wm_get` 会把 `w/h/x/y` 返回为 0，`fx_wm_draw` 跳过空槽。

| 字段/属性 | 设置方式 | 说明 |
|---|---|---|
| 标题 | `fx_wm_set_title(idx, s)` / add 参数 | 画在自绘标题栏上 |
| 样式 | `fx_wm_set_style(idx, st)` | `FX_WM_LINUX / FX_WM_WIN11 / FX_WM_TERM / FX_WM_PLAIN` |
| 位置/尺寸 | `fx_wm_set(idx, x,y,w,h)` | 在当前画布局部坐标中的窗口外框矩形 |
| 层级 | `fx_wm_set_z(idx, z)` | 数值大者后画（在上层）；`fx_wm_handle_input` 点击窗口会自动提到最高 z+1 |
| 焦点 | `fx_wm_set_focus(idx, f)` | 影响标题栏高亮与焦点色；点击聚焦会清掉其它窗焦点 |
| 可见 | `fx_wm_set_visible(idx, v)` | 隐藏不参与绘制，也不参与 `fx_wm_handle_input` 命中 |
| 旋转 | `fx_wm_set_rot(idx, deg)` | **窗口内容**绕内容中心旋转 `deg` 度（正角屏幕顺时针）；基于仿射栈作用于几何图元，文字与外框保持正交 |

## 4. 每帧顺序与输入

    fx_wm_set_ui(1.0f);                          // 初始化阶段一次即可
    int a = fx_wm_add("notes", FX_WM_WIN11, 640, 300);
    fx_wm_set(a, 40, 40, 720, 360);
    // 在铺满舞台的根画布回调里:
    ...画桌面背景...
    fx_wm_draw(content_fn, ud);                  // 按 z 序绘制窗口外框/标题栏/内容
    int tx, ty, pr; fx_touch_state(&tx, &ty, &pr);
    if (fx_wm_handle_input(tx, ty, pr)) { /* 输入落在某窗口上并已捕获（本帧或拖动了窗口） */ }

`content_fn` 签名：`void fn(int idx, int cw, int ch, void *ud)` —— `idx` 是该窗槽位下标，`cw × ch` 是内容区像素宽高，绘制期间当前画布局部原点已切到内容区左上角、裁剪已限制在内容区内。窗口移动/聚焦变化后请确保舞台画布每帧重绘（如舞台画布带 `anim(1)`）。

## 5. API 一览（`fxtk_wm.h`）

| API | 参数个数 | 说明 |
|---|---|---|
| `fx_wm_add(title, style, cw, ch)` | 4 | 新建（或复用空槽）一扇窗，返回槽位下标（满 32 个存活槽或控件池耗尽返回 -1） |
| `fx_wm_remove(idx)` | 1 | 删除该窗并销毁其隐藏基准画布，槽位可被后续 add 复用；对已删除/越界下标安全空操作 |
| `fx_wm_clear_all()` | 0 | 删除全部 WM 窗口、释放隐藏画布并把槽位计数归零 |
| `fx_wm_handle_input(x, y, pressed)` | 3 | 输入处理（坐标为舞台画布局部坐标，与 `fx_wm_set` 同一坐标系）：按下窗口即聚焦置顶；在标题栏按下并拖动则移动窗口（y 最小为 0）。返回 1 表示本次按下/拖动落在窗口上被捕获，点空白处返回 0 并清除焦点 |
| `fx_wm_set(idx, x, y, w, h)` | 5 | 位置/尺寸 |
| `fx_wm_set_style / set_title / set_z / set_focus / set_visible / set_rot` | 见头文件原型 | 属性（对未存活槽位安全忽略） |
| `fx_wm_set_ui(k)` | 1 | 全局 UI 缩放（标题栏/边框/字号系数，最小 0.2） |
| `fx_wm_prepare(content, ud)` | 2 | 兼容保留（空操作） |
| `fx_wm_draw(content, ud)` | 2 | 按 z 序绘制所有存活且可见窗口的外框、标题栏与内容 |
| `fx_wm_count()` / `fx_wm_get(idx,x,y,w,h,style,focus)` | 0 / 6 | 查询槽位上界 / 读取窗口位置尺寸样式与焦点（空槽 w/h 返回 0；各输出指针均可传 NULL） |
| `fx_wm_title_h(style)` | 1 | 某样式的标题栏高度（受 `fx_wm_set_ui` 缩放） |

## 6. 限制与注意

- `fx_wm_set_rot` 只旋转**内容中的几何图元**（受 `fx_canvas_push_affine` 支持的矩形→实心四边形、多边形/三角扇、圆/线等）；文字与外框保持水平正交，以避免位图字体旋转模糊。
- 旋转/缩放舞台时想让文字跟着转请用离屏画布 + `fx_draw_image_rot` 自行处理，而不是 `fxtk_wm`。
- 窗口间没有内建像素级遮挡裁剪缓存：z 序低的窗口每帧仍会被绘制（随后被高 z 窗口覆盖），这是为了无离屏位图缩放、保证清晰度；窗口内容极重且大面积被遮挡时可把暂时完全不可见窗口 `fx_wm_set_visible(idx, 0)` 或在 `content` 里早退。
- `fx_wm_handle_input` 的坐标必须与 `fx_wm_set` 使用同一舞台画布局部坐标系（舞台画布铺满窗口且原点为 `(0,0)` 时即 `fx_touch_state` 客户区像素坐标）。
- 没有系统标题栏/任务栏/系统焦点/Alt+Tab；需要真系统窗口请用 [multi-window.md](multi-window.md) 的 `FXTK_MW`。

## 7. 选型：fxtk_wm vs FXTK_MW（系统真实多窗口）

| 需求 | 用 `fxtk_wm`（本文件） | 用 `FXTK_MW`（[multi-window.md](multi-window.md)） |
|---|---|---|
| 外观像桌面窗口（标题栏/边框/圆角） | ✅ 自绘，完全可控 | ✅ 由系统绘制 |
| 单窗口应用内叠放/拖动/置顶/旋转内容 | ✅ 自带 `fx_wm_handle_input` | ❌ 由 OS 窗口管理器负责 |
| 需要系统真实窗口（任务栏、Alt+Tab、独立焦点） | ❌ 画出来的 | ✅ 一个进程 N 个原生窗口（默认上限 16，可编译期配置） |
| 跨平台窗口外观一致 | ✅ 自己画，一致 | ⚠️ X11/Win32 各自实现，需对齐 |
| 链接与复杂度 | 链接 `fxtk_wm.c`，纯 fxtk 绘制 | 平台层 + GL 上下文/WGL/GLX（`-DFXTK_MW`） |
