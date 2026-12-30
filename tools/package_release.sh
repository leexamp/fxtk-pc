#!/bin/bash
# ============================================================
# package_release.sh — 打发布包 (源码 + 各形态产物 + 可选演示扩展包)
#
#   ./tools/package_release.sh [版本号]      默认取 fxtk.h 里的 FXTK_VERSION
#
# 产出 (dist/pkg/):
#   fxtk-<ver>-src.tar.gz                纯源码包(git archive, 无 .git/无构建产物)
#   fxtk-<ver>-linux-x86_64.tar.gz       sokol C 中英 demo + Lua runner/脚本 + 舞台/MW 示例 + 文档
#   fxtk-<ver>-linux-shared.tar.gz       动态库包 (exe + libfxtk.so + libfxtk_sokol.so, rpath=$ORIGIN)
#   fxtk-<ver>-win-x86_64.zip            Windows 单 exe 包 (C 中英 + Lua + MW 示例, 无第三方 DLL)
#   fxtk-<ver>-linux-rust-demos.tar.gz   Rust release 版 demo 与 gallery 可执行文件 (有预编译则打包)
#   fxtk-<ver>-win-rust-demos.zip        Rust Windows 交叉链接示例 (有 dist/win_rust/*.exe 才打包)
#   sha256sums.txt                       以上全部压缩包的 SHA-256 校验清单
# ============================================================
set -eu
cd "$(dirname "$0")/.."
VER="${1:-$(grep -oP '#define FXTK_VERSION\s+"\K[^"]+' components/fxtk/fxtk.h | head -1)}"
OUT=dist/pkg
[ -x demo-main/fxtk_sim ] || { echo "缺 demo-main/fxtk_sim, 先跑 make -C demo-main"; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT/linux" "$OUT/win" "$OUT/shared" "$OUT/rust_linux" "$OUT/rust_win"

echo "📦 源码包 (git archive HEAD)"
git archive --format=tar.gz --prefix="fxtk-$VER/" -o "$OUT/fxtk-$VER-src.tar.gz" HEAD

echo "📦 Linux 单文件演示包 (C 中英 + Lua + 舞台/MW)"
cp demo-main/fxtk_sim "$OUT/linux/"
[ -x demo-main/fxtk_sim_en ] && cp demo-main/fxtk_sim_en "$OUT/linux/" || true
if [ -e demo-main/fxtk_lua_runner ] || [ -e demo-main/fxtk_lua ]; then
    cp -f demo-main/fxtk_lua_runner "$OUT/linux/" 2>/dev/null || cp -f demo-main/fxtk_lua "$OUT/linux/fxtk_lua_runner"
    cp -f demo-main/fxtk_lua "$OUT/linux/" 2>/dev/null || true
    cp -r lua demo-lua "$OUT/linux/"
fi
for b in stage_show mw_stage mw_interactive; do
    [ -x "demo-main/$b" ] && cp "demo-main/$b" "$OUT/linux/" || true
done
cp README.md LICENSE graph.png image.png rending.png "$OUT/linux/" 2>/dev/null || true
[ -d docs ] && cp -r docs "$OUT/linux/" || true
cat > "$OUT/linux/运行说明.txt" <<EOF
fxtk $VER · Linux x86_64 演示包

主程序 (sokol/OpenGL, 无第三方 .so 依赖):
  ./fxtk_sim           中文 12 页演示 (C)
  ./fxtk_sim_en        英文 12 页演示 (C)
  ./stage_show         霓虹舞台演示 (加法发光粒子/圆环/旋转光束/图集 HUD)

Lua 5.4 演示 (内嵌 Lua, 脚本运行时加载, 改脚本不用重编译):
  ./fxtk_lua_runner ../demo-lua/app.lua     或把包内 demo-lua/app.lua 复制到当前目录后运行 ./fxtk_lua_runner
  ./fxtk_lua_runner demo-lua/app.lua        直接指定脚本路径运行 (支持 12 页 Lua 演示)

多真实窗口示例 (原生 X11/GLX 多窗口):
  ./mw_stage           12 扇原生窗口同屏粒子舞台
  ./mw_interactive     多窗口控件交互示例

依赖: 系统 X11 + OpenGL + 中文字体 (缺失时框架自动回退字体)。
详细文档见包内 README.md 与 docs/。
EOF
tar czf "$OUT/fxtk-$VER-linux-x86_64.tar.gz" -C "$OUT/linux" .

echo "📦 Linux 动态库包"
if ls demo-main/dist/shared/*.so >/dev/null 2>&1; then
    cp demo-main/dist/shared/* "$OUT/shared/"
    tar czf "$OUT/fxtk-$VER-linux-shared.tar.gz" -C "$OUT/shared" .
else
    echo "   ⚠ 跳过动态库包 (先跑 demo-main/build_shared.sh)"
fi

echo "📦 Windows 单 exe 演示包"
if [ -f demo-main/dist/win_sokol/fxtk_sokol.exe ]; then
    cp demo-main/dist/win_sokol/fxtk_sokol.exe "$OUT/win/"
    cp README.md "$OUT/win/" 2>/dev/null || true
    [ -f demo-main/dist/win_sokol/fxtk_sokol_en.exe ] && cp demo-main/dist/win_sokol/fxtk_sokol_en.exe "$OUT/win/" || true
    if [ -f demo-main/dist/win_sokol/fxtk_lua.exe ]; then
        cp demo-main/dist/win_sokol/fxtk_lua.exe "$OUT/win/"
        [ -f demo-main/dist/win_sokol/fxtk_lua_runner.exe ] && cp demo-main/dist/win_sokol/fxtk_lua_runner.exe "$OUT/win/" || true
        cp -r demo-main/dist/win_sokol/lua demo-main/dist/win_sokol/demo-lua "$OUT/win/"
    fi
    for w in mw_stage.exe mw_interactive.exe; do
        [ -f "demo-main/dist/win_sokol/$w" ] && cp "demo-main/dist/win_sokol/$w" "$OUT/win/" || true
    done
    [ -d demo-main/dist/win_sokol/docs ] || cp -r docs "$OUT/win/" 2>/dev/null || true
    cat > "$OUT/win/运行说明.txt" <<EOF
fxtk $VER · Windows x86_64 演示包 (sokol, 单 exe, 无需第三方 DLL)

双击直接运行:
  fxtk_sokol.exe      中文 12 页演示
  fxtk_sokol_en.exe   英文 12 页演示
  mw_stage.exe        12 扇原生窗口同屏粒子舞台 (多窗口 WGL)
  mw_interactive.exe  多窗口控件交互示例

Lua 5.4 (在 cmd 或资源管理器里运行; 脚本与 exe 同目录的 demo-lua/ 内):
  fxtk_lua_runner.exe                   默认/同目录 app.lua
  fxtk_lua_runner.exe demo-lua/app.lua   运行包内 12 页 Lua 演示
  fxtk_lua.exe                          与 runner 同程序的兼容名

文档见 README.md 与 docs/。
EOF
    python3 -c "
import zipfile, os
ver='$VER'; out='$OUT'; d=out+'/win'
with zipfile.ZipFile(out+'/fxtk-'+ver+'-win-x86_64.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(d):
        for f in sorted(files):
            p=os.path.join(root, f); z.write(p, os.path.relpath(p, d))
"
else
    echo "   ⚠ 跳过 Windows 包 (先跑 demo-main/build_win_sokol.sh)"
fi

echo "📦 Rust Linux release demo 包"
if [ -x bindings/rust/fxtk/target/release/examples/demo ] && [ -x bindings/rust/fxtk/target/release/examples/gallery ]; then
    cp bindings/rust/fxtk/target/release/examples/demo "$OUT/rust_linux/fxtk-rust-demo"
    cp bindings/rust/fxtk/target/release/examples/gallery "$OUT/rust_linux/fxtk-rust-gallery"
    chmod +x "$OUT/rust_linux/fxtk-rust-demo" "$OUT/rust_linux/fxtk-rust-gallery"
    [ -f bindings/rust/fxtk/README.md ] && cp bindings/rust/fxtk/README.md "$OUT/rust_linux/Rust绑定说明.md" || true
    cat > "$OUT/rust_linux/运行说明.txt" <<EOF
fxtk $VER · Rust 绑定 release 示例 (Linux x86_64)

  ./fxtk-rust-demo     Rust 安全绑定控件/画布回调/字符串生命周期示例
  ./fxtk-rust-gallery  Rust 组件与布局、图形与图片、Flex 完整示例集

两程序只依赖系统 X11 / OpenGL 动态库 (C 核心与绑定已静态链进可执行文件)。
完整 Rust crate 源码见源码包 bindings/rust/fxtk/ (cargo test --offline 离线测试)。
EOF
    tar czf "$OUT/fxtk-$VER-linux-rust-demos.tar.gz" -C "$OUT/rust_linux" .
else
    echo "   ⚠ 跳过 Rust Linux 包 (先跑 cargo build --release --offline --examples)"
fi

echo "📦 Rust Windows release demo 包 (可选交叉链接产物)"
if [ -f demo-main/dist/win_rust/fxtk-rust-demo.exe ] && [ -f demo-main/dist/win_rust/fxtk-rust-gallery.exe ]; then
    cp demo-main/dist/win_rust/fxtk-rust-demo.exe "$OUT/rust_win/"
    cp demo-main/dist/win_rust/fxtk-rust-gallery.exe "$OUT/rust_win/"
    printf 'fxtk %s · Rust 示例 Windows GNU x86_64\n\n直接双击 fxtk-rust-demo.exe 或 fxtk-rust-gallery.exe (无需第三方 DLL)。\n' "$VER" > "$OUT/rust_win/运行说明.txt"
    python3 -c "
import zipfile, os
ver='$VER'; out='$OUT'; d=out+'/rust_win'
with zipfile.ZipFile(out+'/fxtk-'+ver+'-win-rust-demos.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(d):
        for f in sorted(files):
            p=os.path.join(root, f); z.write(p, os.path.relpath(p, d))
"
else
    echo "   ⚠ 跳过 Rust Windows 包 (无 dist/win_rust/*.exe 交叉链接产物)"
fi

echo "📦 SHA-256 校验清单"
(cd "$OUT" && sha256sum ./*.tar.gz ./*.zip > sha256sums.txt)

echo "✅ 发布包 ($VER):"
ls -la --block-size=K "$OUT"/*.tar.gz "$OUT"/*.zip "$OUT/sha256sums.txt" | awk '{printf "   %-48s %8s KB\n", $9, $5}'
