---
name: fxtk-gui
description: Build desktop GUI programs in C with the fxtk framework (single-file binary, zero third-party DLLs, sokol/OpenGL backend, optional Lua layer). Use when the user asks for a C window, panel, button, label, slider, progress bar, checkbox, text box, list, dropdown, grid or tab layout, canvas drawing, image view, animation, or small desktop tool. Provides verified templates, a standalone build script, exact API forms, and the traps that break compilation, layout, or rendering.
---

# Writing fxtk GUI programs

fxtk is a C99 GUI framework. Widgets are created with attribute macros, laid out on a **480×272 design canvas** by default, and scaled to the window. The default PC backend is **sokol (OpenGL)**; `fxtk.h` keeps `fx_widget_t` **opaque** — never access struct fields directly (`w->x1` fails to compile; use `fx_widget_rect()`).

**Golden rule: copy one of the verified templates and modify it. Do not invent API names.**
Every API in this file is checked against public headers by `tools/check_skill.py`, and both reference programs compile with `-Wall -Wextra` (zero warnings) and run for real frames in a GL context.

---

## 1. Non-negotiable rules (read first)

1. **Use the shell, do not write `main()`.** With `fxtk_app.h` (`drivers/fxtk_app_sokol.c`), implement `void fxtk_app_init(void)` to build your UI. The shell handles window creation, font init, DPI/screen size reporting, and calls `fx_poll()` every frame. Optional hooks: `void fxtk_app_frame(void)`, `const char *fxtk_app_title(void)`, `void fxtk_app_size(int *w, int *h)`.
   - `app_init()` belongs to the demo's `main_linux.c` / `main_sokol.c` harnesses — **do not** define `app_init()` when linking `fxtk_app_sokol.c`, and do not define `fxtk_app_init()` when using `main_linux.c`.
2. **Headers**: start with `#include "fxtk.h"` and `#include "fxtk_app.h"`. Add `#include "fxtk_desktop.h"` for `fx_textedit_new`, `fx_scroll_new`, `maxlen`, `fx_set_fgcolor`, `fx_widget_set_rect`; add `#include "fxtk_image.h"` for `fx_image_new` and `fx_image_*`. Including all four together is always safe. Never include `sokol_*` or `SDL*` headers in application code.
3. **Never delete a widget (or its ancestor) inside its own click callback.** The callback runs inside the event/list traversal stack. Set a flag in the callback, then delete it in `fxtk_app_frame()` (which the shell calls after `fx_poll()`) using `fx_delete(fx_wptr(w))`, and immediately set your pointer to `0` — pool slots get reused.
4. **`fx_set_title` does NOT rewrite a text box's live text.** On labels/buttons it changes the caption. On a text box created via `fx_textedit_new`, the displayed string lives in an internal buffer: read it with `fx_textedit_text(w)`; `fx_set_title` only updates the underlying `title` field and is not a text-box setter. Set initial text with `title("...")` at creation.
5. **Z-order and flex order follow sibling list order, which is reverse creation order.** New children are inserted at the head of the parent's child list and drawn first (bottom layer); earlier-created siblings are drawn later (on top). So a background panel/card must be created **last** among overlapping siblings — or call `fxtk_raise(w)` (bring to front, drawn last) / `fxtk_lower(w)` (send to back). The same reverse order applies to `fx_flex_apply` `items[]`.
6. **Grid positions use the 5-argument form.** Always write `grid("g", r1, c1, r2, c2)` with **1-based inclusive** row/column indices. Do **not** use single-argument `grid("g")` — it leaves slice bounds zero and positions the widget outside the grid.

---

## 2. Verified minimal template and build commands

Copy the clean template below (self-contained `fxtk_app_init()`; also saved in `ref_app.c`):

```c
#include "fxtk.h"
#include "fxtk_desktop.h"
#include "fxtk_app.h"
#include <stdio.h>

static fx_widget_t *s_info = 0;
static int s_n = 0;

static void on_ok(fx_widget_t *w, void *ud)
{
    (void)w; (void)ud;
    char b[64];
    snprintf(b, sizeof b, "ok count = %d", ++s_n);
    if (s_info) fx_set_title(s_info, b);
}

void fxtk_app_init(void)
{
    fx_set_bg(FX_RGB(245, 245, 247));
    fx_label_new(pixel("16,12", "300,36"), title("Hello fxtk"));
    s_info = fx_label_new(pixel("16,42", "300,66"), title("not clicked yet"));
    fx_button_new(pixel("16,80", "160,114"), name("ok"), title("OK"), call(on_ok));
    fx_slider_new(pixel("16,128", "300,144"), value(50));
}
```

### Build method A (recommended): `your_app` starter folder
The repo already has `your_app/Makefile` which auto-discovers all core sources and links the sokol shell. Replace `your_app/main.c` with your file, then:
```bash
cd your_app && make && ./your_app
```

### Build method B: standalone helper script (auto-discovers core sources)
From the repository root, run `bash` on the skill's `build_standalone.sh` script (works on any single-file shell app, produces a binary with no SDL/3rd-party DLLs):
```bash
bash skills/fxtk-gui/build_standalone.sh my_app.c
```
Its exact equivalent one-line command (note how core `.c` files are auto-discovered — **never hand-list a partial core set**, omitting `fxtk_par.c`/`fxtk_gesture.c`/`fxtk_flex.c`/`fxtk_svg.c` fails at link time):
```bash
cc -Os -DNDEBUG -Icomponents/fxtk -Idrivers -Ithird_party/sokol \
   my_app.c drivers/fxtk_app_sokol.c drivers/fxtk_sokol_driver.c drivers/fxtk_font_stb.c \
   $(ls components/fxtk/fxtk*.c | grep -v '/fxtk_font\.c$') \
   -o my_app -lX11 -lXi -lXcursor -lGL -ldl -lpthread -lm
```
Why exclude `fxtk_font.c`? That is the legacy SDL_ttf text backend; the sokol backend uses `drivers/fxtk_font_stb.c` and linking both duplicates text symbols. Linux build deps if missing: `sudo apt install libx11-dev libxcursor-dev libxi-dev libgl1-mesa-dev`.

---

## 3. Widgets: exact constructors, values, and callbacks

All widget callbacks have signature `void cb(fx_widget_t *w, void *ud)`. On buttons, checkboxes, and sliders, clicking/dragging fires `call(cb)`. Read the new state with `fx_get_value(w)`.

| Widget | Constructor (inside `fxtk_app_init` or parent block) | Notes |
|---|---|---|
| Label | `fx_label_new(pixel("16,10","300,34"), title("Hi"))` | `fgcolor(c)` for text color; `row(0/1/2)` left/center/right align; `line(n)` font size |
| Button | `fx_button_new(pixel("16,50","150,86"), title("Go"), name("b1"), call(on_ok))` | `fx_find("b1")` finds it later |
| Checkbox | `fx_checkbox_new(pixel("16,92","200,118"), title("Enable"), value(1), call(on_chk))` | `fx_get_value(w)` returns 0 or 1 |
| Slider | `fx_slider_new(pixel("16,126","300,144"), value(50), call(on_sld))` | `value` is 0..100 (`fx_set_value` clamps to 0..100) |
| Progress | `fx_progress_new(pixel("16,152","300,168"), value(30))` | Update via `fx_set_value(w, v)` |
| Text box | `fx_textedit_new(pixel("16,176","300,202"), title("abc"), maxlen(64))` | Requires `fxtk_desktop.h`; read via `fx_textedit_text(w)`; `fx_textedit_set_readonly(w, 1)` |
| Canvas | `fx_canvas_new(pixel("320,10","464,262"), name("cv"), anim(1), call(on_draw))` | `anim(1)` redraws callback every frame; omit for static canvas |
| Panel | `fx_panel_new(pixel("10,40","200,200"), color(FX_RGB(250,250,250)), border(1))` | Container by parenting children to it, not via `grid("...")` attribute |
| Tab group | `fx_tab_new(pixel("10,40","464,262"), title("Tab A,Tab B"), name("tab"))` | Tab names separated by ASCII commas; children get `page(0)`/`page(1)` |
| Grid manager | `fx_grid_map(pixel("16,50","300,240"), line(4), row(3), name("g"))` | `line(n)` = number of **rows**, `row(n)` = number of **columns** |
| List | `fx_list_new("16,50","200,240")` | Two coordinate strings directly (NOT `pixel(...)` attrs); add with `fx_list_add(w, "text")` |
| Dropdown | `fx_drop_new("220,50","420,80")` | Two coordinate strings directly; add items with `fx_drop_add(w, "text")` |

**List and dropdown selection callbacks**: register with `fx_list_set_cb(widget, on_pick)` (yes, this same setter also works for dropdowns — there is no separate dropdown callback setter). The callback receives the selected row index in `ud` as `(void *)(intptr_t)idx` and also updates `fx_list_sel(w)`. Read it with `int idx = (int)(intptr_t)ud;` (include `<stdint.h>`). Clear/rebuild items with `fx_list_clear(w)` then `fx_list_add` (list) — for dropdown rebuild, create or use its items via `fx_drop_add`.

**Tabs**:
- Children of a tab must be created **after** `fx_parent(tab)` and carry `page(n)` where `n` is the 0-based tab index.
- Only direct children of `fx_tab_new` are filtered by `page(n)`. Remember their `pixel`/`PIXEL` coords are local offsets from the tab corner (rule in section 4). Widgets belonging to an outer tab stay visible across pages unless they are direct tab children.
- Call `fx_parent(NULL)` after building a tab's children to avoid accidentally parenting the rest of the UI into it.
- Switch page programmatically with `fx_set_value(tab, page_index)`.

### Attribute macros
`pixel("x1,y1","x2,y2")` `PIXEL(x1,y1,x2,y2)` `percent("0.05,0.1","0.5,0.3")` `PCT(0.05f,0.1f,0.5f,0.3f)` `grid("g",r1,c1,r2,c2)` `title("s")` `text("s")` `name("s")` `call(fn)` `color(c)` `fgcolor(c)` `border(n)` `radius(n)` `value(n)` `page(n)` `anim(0|1)` `dense()` `line(n)` `row(n)` `sidebar(FX_TAB_LEFT|RIGHT|TOP|BOTTOM)` `image(img)` `maxlen(n)`

Rules:
- Attributes are applied left to right; later duplicate attributes overwrite earlier ones. Never mix `pixel` and `percent` on one widget — last one wins.
- `PCT(x1,y1,x2,y2)` takes **floats in 0.0–1.0**, not percentages 0–100 (`PCT(0.05f, 0.1f, 0.95f, 0.3f)`). `percent("0.05,0.1","0.95,0.3")` string values are also 0–1 fractions relative to the parent rectangle.
- Colors: `FX_RGB(r,g,b)` or `FX_WHITE FX_BLACK FX_RED FX_GREEN FX_BLUE FX_YELLOW FX_GRAY FX_LGRAY`. Note `FX_BLACK` on labels/textedit is a "transparent default background" sentinel; for an actual black fill use `FX_RGB(0,0,0)`.

---

## 4. Layout, coordinates, sizing, and z-order

- **Design coordinates, not device pixels**: default design canvas is **480×272**, stretched horizontally and vertically to the window (non-16:9 windows scale X and Y differently — avoid narrow non-proportional stretches by matching `fxtk_app_size` aspect ratio to the design aspect ratio).
- **Different design mockup**: call `fx_set_design_pixel(1280, 720)` at the very top of `fxtk_app_init()` (valid range 16..8192), then `pixel(...)`/`PIXEL(...)` use that 1280×720 grid and `fx_set_design_pixel` scales everything to the window.
- **Child `pixel()`/`PIXEL()` coordinates are parent-relative offsets.** When a widget is parented to a non-root container (`fx_parent(panel_or_tab)`), its `pixel` origin adds `parent->x1, parent->y1` (and `percent` scales against the parent rect). Example: for a tab at design rect `(640,216)` to `(940,470)`, place tab children at local `pixel("10,44","280,76")` (lands at screen design `(650,260)`), NOT `pixel("650,260",...)` — the latter adds the tab origin and lands off-screen. Only root-level widgets (default parent before any `fx_parent(...)`, or after `fx_parent(NULL)`) have `(0,0)` design coordinates.
- **Grid layout**: create the manager with `fx_grid_map(pixel(...), line(rows), row(cols), name("g"))`. Children use `grid("g", r1, c1, r2, c2)` — row/column indices are **1-based inclusive** (`grid("g", 1, 1, 1, 1)` = first row, first column cell). Pass a string literal or other string whose lifetime outlives the program run for `name("g")` and `grid("g", ...)`.
- **Scroll container**: create `fx_scroll_new(pixel("10,40","460,260"), name("sc"))` from `fxtk_desktop.h`, parent children into it with `fx_parent(sc)` and give them coordinates inside a taller content area; call `fx_scroll_content(sc, content_height)` if children alone don't describe the extent. Restore `fx_parent(NULL)` afterwards.
- **Moving widgets at runtime**: `fx_widget_set_rect(w, x1, y1, x2, y2)` moves/resizes immediately (from `fxtk_desktop.h`). If `fx_layout()` (e.g. on window resize) keeps snapping a dynamically placed widget back to its original design coordinates, call `fx_widget_fix(w, x, y)` once to put it into fixed coordinate mode (`FX_POS_FIXED`), then `fx_widget_set_rect` on subsequent frames. Read current rectangle with `fx_widget_rect(w, &x1, &y1, &x2, &y2)`.
- **Simple flex row/column**: parent children into a container and call `fx_flex_apply_simple(container, FX_FLEX_ROW, gap, pad, FX_FLEX_START, FX_FLEX_ALIGN_CENTER)` (direction `FX_FLEX_ROW` or `FX_FLEX_COL`; justify `FX_FLEX_START`/`FX_FLEX_CENTER`/`FX_FLEX_SPACE_BETWEEN`; align `FX_FLEX_ALIGN_START`/`FX_FLEX_ALIGN_CENTER`/`FX_FLEX_ALIGN_STRETCH`). `items[i]` matches sibling traversal order = **reverse creation order**, so create children in reverse visual order if you also assign `items[]` manually. Flex supports at most 64 direct children per call and does not do `flex-wrap` or `flex-shrink`.
- **Stacking order**: first-created children are drawn on top of later-created siblings. Call `fxtk_raise(w)` or `fxtk_lower(w)` to change stacking without recreating widgets.

---

## 5. Canvas drawing, images, and SVG

Inside a canvas callback, draw in **local coordinates** `(0, 0)` = canvas top-left. Always clear or fill the background first if you don't want trails.

```c
static void on_draw(fx_widget_t *w, void *ud)
{
    (void)ud;
    int cw = 0, ch = 0;
    fx_canvas_size(w, &cw, &ch);
    fx_canvas_clear(w, FX_RGB(250, 250, 252));

    fx_set_color(FX_RGB(33, 150, 243));
    fx_fill_circle(cw / 2, ch / 2, ch / 5);
    fx_draw_rect(2, 2, cw - 3, ch - 3);

    /* Transparent-background text uses FX_TEXT_NOBG; otherwise bg color is painted behind text. */
    fx_draw_text_c(8, 8, "Frame text", FX_RGB(20, 20, 20), FX_TEXT_NOBG);
}
```

Verified primitives in `fxtk.h`:
- Setup: `fx_set_color(c)` `fx_set_clip(x1,y1,x2,y2)` `fx_reset_clip()` (reset clip before leaving canvas if you changed it)
- Rectangles/lines: `fx_draw_pixel(x,y)` `fx_draw_hline(x1,x2,y)` `fx_draw_vline(x,y1,y2)` `fx_draw_line(x1,y1,x2,y2)` `fx_draw_rect(x1,y1,x2,y2)` `fx_fill_rect(x1,y1,x2,y2)` `fx_fill_rect_round(x1,y1,x2,y2,r)` `fx_draw_rect_round(x1,y1,x2,y2,r)` `fx_fill_rect_gradient(x1,y1,x2,y2,c1,c2,vertical)`
- Shapes: `fx_draw_circle(cx,cy,r)` `fx_fill_circle(cx,cy,r)` `fx_draw_ellipse(cx,cy,rx,ry)` `fx_fill_ellipse(cx,cy,rx,ry)` `fx_draw_arc(cx,cy,r,a1,a2)` `fx_fill_arc(cx,cy,r,a1,a2)` `fx_draw_triangle(x1,y1,x2,y2,x3,y3)` `fx_fill_triangle(x1,y1,x2,y2,x3,y3)` `fx_draw_polygon(pts,n)` `fx_fill_polygon(pts,n)` (`pts` is `const int16_t *` of x,y pairs, `n` is vertex count)
- Text: `fx_draw_text(x,y,s)` `fx_draw_text_c(x,y,s,fg,bg)` — for `bg` pass `FX_TEXT_NOBG` for transparent background or a color like `FX_RGB(255,255,255)` to paint a solid backing box
- Transform stack (2D affine): `fx_canvas_push_affine(a,b,c,d,e,f)` and `fx_canvas_pop_affine()` — push/pop pairs must be balanced inside the frame
- Glow / alpha / blend (v2.5.8, sokol GPU direct canvas): `fx_canvas_set_blend(mode)` with `FX_BLEND_NORMAL` (0), `FX_BLEND_ADD` (1, additive glow for particles/lights), `FX_BLEND_MUL` (2, multiply) and `fx_draw_set_alpha(alpha)` (`0..255`, 255 default). Check `fx_canvas_blend_supported()` before relying on additive/mul (SDL/headless drivers return 0). `fx_canvas_end()` automatically resets blend to `FX_BLEND_NORMAL` and alpha to 255; `fx_canvas_clear(cv,color)` always clears opaquely. `fx_draw_set_alpha` affects geometric primitives, not text blits.
- Thick lines: `fx_draw_line_width(x1,y1,x2,y2,w)` (`w` in pixels) draws GPU capsule SDF lines on sokol in the same batch family as other SDF shapes.
- High-throughput canvas tips: on sokol, `fx_fill_circle`/`fx_draw_circle`/`fx_fill_ellipse`/`fx_draw_ellipse` and `fx_fill_arc` (true sector fan) emit merged SDF/triangle batches, and `fx_fill_rect_gradient` uses a single GPU vertex-color quad. Transparent text (`fx_draw_text(x,y,s)` or `fx_draw_text_c(x,y,s,fg,bg)` with `bg = FX_TEXT_NOBG`) goes through the shared glyph atlas and merges into very few draw calls — prefer transparent text for live counters/telemetry HUDs; solid-background text (`bg != FX_TEXT_NOBG`) uses the string texture cache and should not be regenerated in huge counts every frame.
- Real multi-window shows (`-DFXTK_MW`): window limit macro `FXTK_MW_MAX` defaults to 16 (override with `-DFXTK_MW_MAX=N` consistently on all units; `fxtk_win.h` is in `drivers/`). Persistent canvases are isolated per window id (same-size windows do not share textures), and idle windows skip buffer swaps. For in-canvas windows (`fx_wm_draw` declared in `fxtk_wm.h`, link `components/fxtk/fxtk_wm.c`) use `fx_wm_handle_input(x,y,pressed)` for title-bar drag/focus and `fx_wm_remove`/`fx_wm_clear_all` for slot reuse.

**Canvas animation vs static canvas**:
- With `anim(1)`, the canvas callback runs every frame (and its dirty rectangle is marked each frame).
- Without `anim(1)`, the canvas is cached on screen and only redrawn on dirty regions. After changing what a static canvas should show, request repaint with `fx_repaint_rect(x1, y1, x2, y2)` (screen rectangle from `fx_widget_rect`) or `fx_repaint()` for a full redraw. `fx_set_title`/`fx_set_value`/`fx_set_color_w` already trigger repaint for those widgets — you do **not** need to call `fx_repaint()` after setters.
- Anti-aliasing: `fx_set_aa(1)` enables CPU canvas anti-aliasing (forces offscreen canvas buffer — higher memory and CPU cost); `fx_set_widget_aa(0/1/2)` controls GPU widget SDF anti-aliasing level (default 1). `fx_canvas_enable_buf(cv)` enables an offscreen pixel buffer on a specific canvas.

**Images** (include `fxtk_image.h`):
- Load from file: `fx_image_t *im = fx_image_load(path);` (built-in decoder, no external image library needed on PC; returns `NULL` on failure — always check).
- Create procedurally: `fx_image_create(w, h)`, draw pixels with `fx_image_set_px(im, x, y, color)` (direct `im->px` access is not allowed outside image internals — `fx_image_t` fields are visible in `fxtk_image.h` for `w`/`h`, but prefer `fx_image_set_px`).
- Display in a widget: `fx_image_new(pixel("20,40","140,160"), image(im))`; update later with `fx_set_image(widget, im)` and `fx_image_set_zoom(widget, 100)`.
- Immediate-mode blit inside a canvas callback: `fx_draw_image(im, x, y, dw, dh)` or `fx_draw_image_ex(im, x, y, dw, dh, 0)`.
- **Ownership**: `fx_image_t` is NOT freed when an image widget or canvas is deleted. Free it yourself with `fx_image_free(im)` once no widget or canvas draws it anymore.

**SVG subset** (verified API):
- Load once with `fx_svg_load(path)` or `fx_svg_parse(text)`, draw in a canvas callback with `fx_svg_draw(svg, x, y, w, h)` (auto aspect-preserving scale and centering), release with `fx_svg_free(svg)`. Unsupported SVG elements are skipped and counted by `fx_svg_skipped(svg)`.

---

## 6. Runtime state, input, and safe lifetime

- **Lookup**: `name("ok")` lets you retrieve a widget later with `fx_find("ok")`. `fx_find` scans the whole pool linearly and returns the first match — keep names globally unique (use prefixes like `set_btn`/`about_btn` across tabs/windows). Saving a returned `fx_widget_t *` pointer is faster than repeated `fx_find` inside per-frame callbacks.
- **Setters that repaint automatically**: `fx_set_title(w, s)`, `fx_set_value(w, v)` (0..100), `fx_set_color_w(w, c)` (background), `fx_set_fgcolor(w, c)` (foreground), `fx_set_image(w, im)`. Visibility and layout changes use `fx_set_visible(w, 0|1)`. Call `fx_set_focus(w)` to focus a text box from code.
- **Mouse/touch state** (from `fxtk_desktop.h`): `fx_touch_state(&x, &y, &pressed)` gives current pointer position and button state; `fx_pressed()` returns the widget currently pressed. Do not poll `fx_touch_state` to implement ordinary button clicks — use `call(cb)`; use touch state only for custom drag/draw canvases.
- **Deleting widgets**: `fx_delete(fx_wptr(w))` (the macro takes attribute tokens, so wrap a pointer in `fx_wptr(w)`; deleting by name also works as `fx_delete(name("old_btn"))`). Delete outside the target's callback (e.g. deferred flag handled in `fxtk_app_frame()`), and never reuse a saved pointer to a deleted widget.
- **Per-frame logic**: implement `void fxtk_app_frame(void)` in your file — the shell calls it once per frame right after `fx_poll()`. It is a weak symbol with an empty default, so you may omit it. Frame-count timers (`static int tick; if (++tick >= 120) ...`) are deterministic and need no timer API.
- **Widget pool limit**: PC pool is 8192 slots (`8192` includes internal helper canvases). Creating widgets in an unbounded loop eventually returns `NULL` — always guard pointers (`if (!w) return;`) and delete unneeded dynamically created widgets.
- **Window chrome** (`fxtk_desktop.h`): `fx_win_set_borderless(1)`, `fx_win_set_always_on_top(1)` request X11/Win32 window-manager flags — on X11 some requests depend on the window manager, so do not rely on them in headless environments.

---

## 7. Nonexistent APIs — never use these

<!-- nonexistent-apis: fx_rect, fx_new_button, fx_create_widget, fx_add_widget, fx_widget_create, fx_set_text, fx_draw_string, fx_textedit_set_text, fx_drop_set_cb, fx_button_create -->

| Do NOT write (does not exist) | Write instead |
|---|---|
| Your own `main()` when using `fxtk_app.h` | `void fxtk_app_init(void)` — shell provides `main` |
| `app_init()` with `fxtk_app_sokol.c` | `fxtk_app_init()` (`app_init` is for demo `main_*.c` harnesses) |
| `fx_rect` / `fx_new_button` / `fx_create_widget` | `pixel(...)` or `PIXEL(...)` + `fx_button_new(...)` |
| `fx_add_widget` / `fx_widget_create` / `fx_button_create` | `fx_<kind>_new(...)` constructors from section 3 |
| `pixel(10,10,150,40)` (four ints) | `pixel("10,10","150,40")` (two strings) or `PIXEL(10,10,150,40)` (four ints) |
| `fx_set_text(w, s)` | `fx_set_title(w, s)` (labels/buttons) |
| `fx_textedit_set_text(w, s)` | Does not exist — set initial text via `title("...")` and read user input via `fx_textedit_text(w)` |
| `fx_draw_string(x,y,s)` | `fx_draw_text(x, y, s)` or `fx_draw_text_c(x, y, s, fg, bg)` |
| `fx_drop_set_cb(drop, cb)` | `fx_list_set_cb(drop, cb)` for dropdown selection |
| Calling `fx_repaint()` after every setter | Setters repaint themselves; reserve `fx_repaint_rect`/`fx_repaint` for custom canvas content changes |

---

## 8. Verification loop (use this instead of "it compiled, ship it")

1. **Compile and static-check skill references** (from repo root):
   ```bash
   bash skills/fxtk-gui/verify.sh
   ```
   This runs `tools/check_skill.py` (API existence, call arity, `FX_*` constants), compiles `ref_app.c` and `ref_layout.c` with `-Wall -Wextra` requiring zero warnings, and runs `build_standalone.sh` to prove the standalone build path links.
2. **Runtime smoke test** (real GL frame loop; uses current display or `xvfb-run` automatically):
   ```bash
   LIBGL_ALWAYS_SOFTWARE=1 bash skills/fxtk-gui/verify.sh --run
   ```
   Reports `[N/A]` honestly if no display or `xvfb-run` exists — it never pretends a skipped run passed.
3. **Headless render of custom canvases**: if you are building a custom canvas/UI layout and want to check pixels without a GPU display, `make -C demo-main headless-canvas` renders tutorial canvases headlessly, and calling `fx_screenshot("ui.png")` in your app writes a PNG you can open and inspect.

## 9. Reference files in this directory

- `ref_app.c` — minimal single-column controls + live canvas (uses default 480×272 design canvas). Best starting point for small tools and dialogs.
- `ref_layout.c` — custom `fx_set_design_pixel(960, 600)` canvas, typed `PIXEL`/`grid` positions, tabs with `page()`, list and dropdown callbacks, procedural `fx_image` widget, and safe deferred deletion via `fxtk_app_frame()`.
- `build_standalone.sh` — compile any single `.c` app (defining `fxtk_app_init`) into a standalone sokol binary without hand-maintained source lists.
