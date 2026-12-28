#!/usr/bin/env bash
# 交叉编译 Windows 原生 FXTK_MW 多窗口测试并在 Wine + Xvfb(WGL 软件 OpenGL) 下实跑
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT/demo-main"
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "win-mw-wine: [SKIP] no mingw"; exit 0; }
command -v wine >/dev/null 2>&1 || { echo "win-mw-wine: [SKIP] no wine"; exit 0; }
command -v xvfb-run >/dev/null 2>&1 || { echo "win-mw-wine: [SKIP] no xvfb-run"; exit 0; }

OUT="$(mktemp -d "$ROOT/demo-main/build/wine-mw-XXXXXX")"
PREFIX="$OUT/prefix"
mkdir -p "$PREFIX"
WSBIN="$(command -v wineserver || echo /usr/lib/wine/wineserver)"
cleanup() {
    if [ -x "$WSBIN" ]; then WINEPREFIX="$PREFIX" "$WSBIN" -k >/dev/null 2>&1 || true; fi
    rm -rf "$OUT"
}
trap cleanup EXIT

CORE_W="../components/fxtk/fxtk.c ../components/fxtk/fxtk_draw.c ../components/fxtk/fxtk_widgets.c \
../components/fxtk/fxtk_effects.c ../components/fxtk/fxtk_extra.c ../components/fxtk/fxtk_backends.c \
../components/fxtk/fxtk_par.c ../components/fxtk/fxtk_gesture.c ../components/fxtk/fxtk_flex.c \
../components/fxtk/fxtk_svg.c"
LIBS_W="-static -static-libgcc -lopengl32 -lgdi32 -luser32 -lole32 -loleaut32 -luuid -lshell32 -lwinmm -lcomdlg32 -ldwmapi -lpthread -lm"

x86_64-w64-mingw32-gcc -O2 -DNDEBUG -Wall -Wextra -DFXTK_MW -I. -I../components/fxtk -I../drivers -isystem ../third_party/sokol \
    $CORE_W ../drivers/fxtk_sokol_mw.c ../drivers/fxtk_sokol_driver.c ../drivers/fxtk_font_stb.c ../drivers/fxtk_win.c \
    test/mw_canvas_test.c -o "$OUT/mw_canvas_test.exe" $LIBS_W

cat > "$OUT/run.sh" <<EOF
#!/usr/bin/env bash
unset WAYLAND_DISPLAY
export EGL_PLATFORM=x11 LIBGL_ALWAYS_SOFTWARE=1 WINEDEBUG=-all WINEDLLOVERRIDES="mscoree=d;mshtml=d"
export WINEPREFIX="$PREFIX"
exec timeout 90 wine "$OUT/mw_canvas_test.exe"
EOF
chmod +x "$OUT/run.sh"
log="$OUT/run.log"
timeout 120 xvfb-run -a -s "-screen 0 1920x1080x24" bash "$OUT/run.sh" > "$log" 2>&1 || { cat "$log"; exit 1; }
grep -q 'MW canvas isolation: PASS' "$log" || { cat "$log"; echo "FAIL win-mw-wine: MW pixel assertions failed"; exit 1; }
echo "win-mw-wine OK: Windows FXTK_MW pixel test PASS under Wine"
