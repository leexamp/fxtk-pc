//! 纯 std 构建脚本 (零 crates.io 依赖, 离线可构建)。
//! 按 Cargo 的目标平台环境变量选择编译器/链接库, 串行调用系统 C 编译器与 ar, 内存开销有界。

use std::env;
use std::fs;
use std::path::PathBuf;
use std::process::Command;

const SHIM_C: &str = r#"
#ifndef SOKOL_GLCORE
#define SOKOL_GLCORE
#endif
#include "fxtk.h"
#include "fxtk_internal.h"
#include "fxtk_image.h"
#include "fxtk_sokol.h"
#include "sokol_app.h"
#include <stddef.h>
#include <string.h>

extern const char *fxtk_rs_title(void);
extern void fxtk_rs_size(int *w, int *h);
extern void fxtk_app_init(void);
extern void fxtk_app_frame(void);
extern void fxtk_rs_post_frame(void);
extern void fxtk_sokol_handle_event(const sapp_event *e);
extern void fxtk_font_init(const char *path, int size);

static void rs_init_cb(void)
{
    fxtk_sokol_sync_screen();
    fx_sokol_driver.width = (uint16_t)sapp_width();
    fx_sokol_driver.height = (uint16_t)sapp_height();
    fx_sokol_driver.init();
    fxtk_font_init(NULL, 18);
    fx_init(&fx_sokol_driver);
    fxtk_app_init();
}
static void rs_frame_cb(void)
{
    fx_poll();
    fxtk_app_frame();
    fxtk_sokol_frame(sapp_width(), sapp_height());
    fxtk_rs_post_frame();
}
static void rs_event_cb(const sapp_event *e)
{
    fxtk_sokol_handle_event(e);
    if (e->type == SAPP_EVENTTYPE_KEY_DOWN && e->key_code == SAPP_KEYCODE_ESCAPE)
        sapp_request_quit();
}

static sapp_desc fxtk_rs_build_desc(void)
{
    int w = 800, h = 480;
    fxtk_rs_size(&w, &h);
    sapp_desc d;
    memset(&d, 0, sizeof d);
    d.init_cb = rs_init_cb;
    d.frame_cb = rs_frame_cb;
    d.event_cb = rs_event_cb;
    d.width = w > 0 ? w : 800;
    d.height = h > 0 ? h : 480;
    d.window_title = fxtk_rs_title();
    d.depth_format = SAPP_PIXELFORMAT_NONE;
    d.swap_interval = 1;
    d.high_dpi = true;
    return d;
}

void fxtk_rs_run(void)
{
    sapp_desc d = fxtk_rs_build_desc();
    sapp_run(&d);
}

int fxtk_rs_sizeof_attr(void) { return (int)sizeof(fx_attr_t); }
int fxtk_rs_alignof_attr(void) { return (int)_Alignof(fx_attr_t); }
uint32_t fxtk_rs_text_nobg(void) { return (uint32_t)FX_TEXT_NOBG; }
uint32_t fxtk_rs_attr_tag(int which) { return which == 0 ? (uint32_t)FX_A_PIXEL : (uint32_t)FX_A_PERCENT; }

int fxtk_rs_wtype(int kind)
{
    switch (kind) {
    case 0: return FX_W_BUTTON;
    case 1: return FX_W_LABEL;
    case 2: return FX_W_GRID;
    case 3: return FX_W_CANVAS;
    case 4: return FX_W_SLIDER;
    case 5: return FX_W_PROGRESS;
    case 6: return FX_W_CHECKBOX;
    case 7: return FX_W_PANEL;
    case 8: return FX_W_TAB;
    case 9: return FX_W_IMAGE;
    case 10: return FX_W_TEXTEDIT;
    case 11: return FX_W_SCROLL;
    default: return FX_W_NONE;
    }
}


int fxtk_rs_widget_alive(const fx_widget_t *w) { return (w && fx_widget_type(w) != FX_W_NONE) ? 1 : 0; }

static int subtree_cnt(fx_widget_t *w)
{
    int n = 0;
    for (fx_widget_t *c = w; c; c = c->sibling) n += 1 + subtree_cnt(c->child);
    return n;
}
static int subtree_fill(fx_widget_t *w, fx_widget_t **out, int cap, int idx)
{
    for (fx_widget_t *c = w; c && idx < cap; c = c->sibling) {
        out[idx++] = c;
        idx = subtree_fill(c->child, out, cap, idx);
    }
    return idx;
}
int fxtk_rs_subtree_count(fx_widget_t *w) { return w ? subtree_cnt(w) : 0; }
int fxtk_rs_subtree_fill(fx_widget_t *w, fx_widget_t **out, int cap) {
    return w ? subtree_fill(w, out, cap, 0) : 0;
}
const char *fxtk_rs_grid_name(const fx_widget_t *w) { return w ? w->gname : NULL; }

void fxtk_rs_image_size(const fx_image_t *im, int *w, int *h) {
    if (w) *w = im ? im->w : 0;
    if (h) *h = im ? im->h : 0;
}
int fxtk_rs_image_get_px(const fx_image_t *im, int x, int y, uint32_t *out) {
    if (!im || !im->px || x < 0 || y < 0 || x >= im->w || y >= im->h || !out) return 0;
    *out = im->px[y * im->w + x];
    return 1;
}
"#;

fn run(cmd: &mut Command, what: &str) {
    let status = cmd.status().unwrap_or_else(|e| panic!("failed to spawn {what}: {e}"));
    assert!(status.success(), "{what} exited with status {status}");
}

fn env_tool(prefix: &str, target: &str, default_cmd: &str) -> String {
    for key in [format!("{prefix}_{target}"), format!("{prefix}_{}", target.replace('-', "_")), prefix.to_string()] {
        if let Ok(v) = env::var(&key) {
            if !v.is_empty() { return v; }
        }
    }
    default_cmd.to_string()
}

fn main() {
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let root = env::var("FXTK_ROOT")
        .map(PathBuf::from)
        .unwrap_or_else(|_| manifest.ancestors().nth(3).expect("repo root").to_path_buf());
    assert!(root.join("components/fxtk/fxtk.h").is_file(), "fxtk root not found: {}", root.display());

    let target = env::var("TARGET").unwrap_or_else(|_| "x86_64-unknown-linux-gnu".into());
    let host = env::var("HOST").unwrap_or_else(|_| target.clone());
    let target_os = env::var("CARGO_CFG_TARGET_OS").unwrap_or_else(|_| "linux".into());
    let target_env = env::var("CARGO_CFG_TARGET_ENV").unwrap_or_default();

    if target_os == "macos" {
        panic!(
            "fxtk-rs: macOS build is not enabled yet: fxtk's custom sokol driver uses OpenGL GLSL 330 (SOKOL_GLCORE), \
             which sokol does not support on modern macOS (Metal backend is kept in vendored sokol, but fxtk needs a Metal shader backend before linking Rust on macOS)."
        );
    }
    if target_env == "msvc" {
        panic!(
            "fxtk-rs: MSVC build.rs flags are not configured; use the x86_64-pc-windows-gnu toolchain (MinGW), matching build_win_sokol.sh."
        );
    }

    let default_cc = if target != host && target.contains("windows-gnu") {
        format!("{}-w64-mingw32-gcc", target.split('-').next().unwrap_or("x86_64"))
    } else { "cc".to_string() };
    let default_ar = if target != host && target.contains("windows-gnu") {
        format!("{}-w64-mingw32-ar", target.split('-').next().unwrap_or("x86_64"))
    } else { "ar".to_string() };
    let cc = env_tool("CC", &target, &default_cc);
    let ar = env_tool("AR", &target, &default_ar);

    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let build_dir = out.join("fxtk_c_obj");
    fs::create_dir_all(&build_dir).unwrap();

    let core_dir = root.join("components/fxtk");
    let mut sources: Vec<PathBuf> = Vec::new();
    for entry in fs::read_dir(&core_dir).unwrap() {
        let p = entry.unwrap().path();
        if p.extension().and_then(|s| s.to_str()) != Some("c") { continue; }
        let name = p.file_name().unwrap().to_str().unwrap().to_string();
        if name.starts_with("fxtk") && name != "fxtk_font.c" { sources.push(p); }
    }
    sources.sort();
    for drv in ["drivers/fxtk_sokol_driver.c", "drivers/fxtk_font_stb.c", "drivers/fxtk_window.c"] {
        sources.push(root.join(drv));
    }

    let shim_path = build_dir.join("rust_shim.c");
    fs::write(&shim_path, SHIM_C).unwrap();
    sources.push(shim_path);

    println!("cargo:rerun-if-changed={}", manifest.join("build.rs").display());
    println!("cargo:rerun-if-env-changed=FXTK_ROOT");
    println!("cargo:rerun-if-env-changed=CC");
    println!("cargo:rerun-if-env-changed=AR");
    println!("cargo:rerun-if-changed={}", root.join("third_party/sokol/sokol_app.h").display());
    println!("cargo:rerun-if-changed={}", root.join("third_party/sokol/sokol_gfx.h").display());

    for h in fs::read_dir(&core_dir).unwrap() {
        let p = h.unwrap().path();
        if p.extension().and_then(|s| s.to_str()) == Some("h") {
            println!("cargo:rerun-if-changed={}", p.display());
        }
    }

    let inc_core = root.join("components/fxtk");
    let inc_drv = root.join("drivers");
    let inc_sok = root.join("third_party/sokol");
    let mut objs: Vec<PathBuf> = Vec::new();

    for (i, src) in sources.iter().enumerate() {
        println!("cargo:rerun-if-changed={}", src.display());
        let obj = build_dir.join(format!("obj_{i}.o"));
        run(
            Command::new(&cc)
                .arg("-O2").arg("-DNDEBUG").arg("-DSOKOL_NO_ENTRY").arg("-fPIC")
                .arg(format!("-I{}", inc_core.display()))
                .arg(format!("-I{}", inc_drv.display()))
                .arg(format!("-I{}", inc_sok.display()))
                .arg("-c").arg(src)
                .arg("-o").arg(&obj),
            &format!("{cc} compile {}", src.display()),
        );
        objs.push(obj);
    }

    let lib_a = out.join("libfxtk_rust.a");
    let _ = fs::remove_file(&lib_a);
    let mut ar_cmd = Command::new(&ar);
    ar_cmd.arg("rcs").arg(&lib_a);
    for o in &objs { ar_cmd.arg(o); }
    run(&mut ar_cmd, &format!("{ar} archive libfxtk_rust.a"));

    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static=fxtk_rust");
    let sys_libs: &[&str] = match target_os.as_str() {
        "windows" if target_env == "gnu" => &["opengl32", "gdi32", "user32", "shell32", "ole32", "comdlg32", "dwmapi", "pthread", "m"],
        "windows" => &["opengl32", "gdi32", "user32", "shell32", "ole32", "comdlg32", "dwmapi"],
        _ => &["X11", "Xi", "Xcursor", "GL", "dl", "pthread", "m"],
    };
    for lib in sys_libs { println!("cargo:rustc-link-lib=dylib={lib}"); }
}
