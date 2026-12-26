//! 纯 std 构建脚本 (不依赖 crates.io 的 cc 包, 离线可构建):
//! 用系统 C 编译器【串行】编译 fxtk 核心与 sokol 驱动, 打包成静态库交给 cargo 链接。
//! C 端定义了 SOKOL_NO_ENTRY, 所以程序入口 main() 完全由 Rust 侧提供。

use std::env;
use std::fs;
use std::path::PathBuf;
use std::process::Command;

const SHIM_C: &str = r#"
#include "fxtk.h"
#include "fxtk_sokol.h"
#include "sokol_app.h"
#include <stddef.h>
#include <string.h>

extern const char *fxtk_rs_title(void);
extern void fxtk_rs_size(int *w, int *h);
extern void fxtk_app_init(void);
extern void fxtk_app_frame(void);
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
    extern void fxtk_rs_post_frame(void);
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

/* 用 C 枚举本身给出控件类型值: Rust 端不硬编码非连续枚举数字 (FX_W_IMAGE=16 等) */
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
"#;

fn run(cmd: &mut Command, what: &str) {
    let status = cmd.status().unwrap_or_else(|e| panic!("failed to spawn {what}: {e}"));
    assert!(status.success(), "{what} exited with status {status}");
}

fn main() {
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let root = env::var("FXTK_ROOT")
        .map(PathBuf::from)
        .unwrap_or_else(|_| manifest.ancestors().nth(3).expect("repo root").to_path_buf());
    assert!(root.join("components/fxtk/fxtk.h").is_file(), "fxtk root not found: {}", root.display());

    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let build_dir = out.join("fxtk_c_obj");
    fs::create_dir_all(&build_dir).unwrap();

    let core_dir = root.join("components/fxtk");
    let mut sources: Vec<PathBuf> = Vec::new();
    for entry in fs::read_dir(&core_dir).unwrap() {
        let p = entry.unwrap().path();
        if p.extension().and_then(|s| s.to_str()) != Some("c") {
            continue;
        }
        let name = p.file_name().unwrap().to_str().unwrap().to_string();
        if name.starts_with("fxtk") && name != "fxtk_font.c" {
            sources.push(p);
        }
    }
    sources.sort();
    for drv in [
        "drivers/fxtk_sokol_driver.c",
        "drivers/fxtk_font_stb.c",
        "drivers/fxtk_window.c",
    ] {
        sources.push(root.join(drv));
    }

    let shim_path = build_dir.join("rust_shim.c");
    fs::write(&shim_path, SHIM_C).unwrap();
    sources.push(shim_path.clone());

    println!("cargo:rerun-if-changed={}", manifest.join("build.rs").display());
    println!("cargo:rerun-if-env-changed=FXTK_ROOT");
    println!("cargo:rerun-if-env-changed=CC");
    for h in ["third_party/sokol/sokol_app.h", "third_party/sokol/sokol_gfx.h"] {
        println!("cargo:rerun-if-changed={}", root.join(h).display());
    }

    let cc = env::var("CC").unwrap_or_else(|_| "cc".to_string());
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
            &format!("cc compile {}", src.display()),
        );
        objs.push(obj);
    }
    // 核心头文件改动也触发重编
    for h in fs::read_dir(&core_dir).unwrap() {
        let p = h.unwrap().path();
        if p.extension().and_then(|s| s.to_str()) == Some("h") {
            println!("cargo:rerun-if-changed={}", p.display());
        }
    }

    let lib_a = out.join("libfxtk_rust.a");
    let _ = fs::remove_file(&lib_a);
    let mut ar_cmd = Command::new(env::var("AR").unwrap_or_else(|_| "ar".to_string()));
    ar_cmd.arg("rcs").arg(&lib_a);
    for o in &objs {
        ar_cmd.arg(o);
    }
    run(&mut ar_cmd, "ar archive libfxtk_rust.a");

    println!("cargo:rustc-link-search=native={}", out.display());
    println!("cargo:rustc-link-lib=static=fxtk_rust");
    for lib in ["X11", "Xi", "Xcursor", "GL", "dl", "pthread", "m"] {
        println!("cargo:rustc-link-lib=dylib={lib}");
    }
}
