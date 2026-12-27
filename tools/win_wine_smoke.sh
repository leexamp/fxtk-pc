#!/usr/bin/env bash
# 在 Wine + Xvfb(软件 OpenGL) 下实跑交叉编译的 Windows fxtk_sokol.exe 并回读帧缓冲截图。
# 每次使用独立的新 WINEPREFIX, 不复用宿主常驻 wineserver(避免其缓存旧 DISPLAY/Wayland 会话)。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT/demo-main"
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "win-wine-gui: [SKIP] no x86_64-w64-mingw32-gcc"; exit 0; }
command -v wine >/dev/null 2>&1 || { echo "win-wine-gui: [SKIP] no wine"; exit 0; }
command -v xvfb-run >/dev/null 2>&1 || { echo "win-wine-gui: [SKIP] no xvfb-run"; exit 0; }
mkdir -p build
[ -f dist/win_sokol/fxtk_sokol.exe ] || bash ./build_win_sokol.sh

SHOT_DIR="$(mktemp -d "$ROOT/demo-main/build/wine-gui-XXXXXX")"
PREFIX="$SHOT_DIR/prefix"
mkdir -p "$PREFIX"
WSBIN="$(command -v wineserver || echo /usr/lib/wine/wineserver)"
cleanup() {
    if [ -x "$WSBIN" ]; then WINEPREFIX="$PREFIX" "$WSBIN" -k >/dev/null 2>&1 || true; fi
    rm -rf "$SHOT_DIR"
}
trap cleanup EXIT

cat > "$SHOT_DIR/run.sh" <<EOF
#!/usr/bin/env bash
unset WAYLAND_DISPLAY
export EGL_PLATFORM=x11 LIBGL_ALWAYS_SOFTWARE=1 WINEDEBUG=-all WINEDLLOVERRIDES="mscoree=d;mshtml=d"
export WINEPREFIX="$PREFIX"
export FXTK_NOANIM=1 FXTK_SHOT=win_gui_shot.png FXTK_SHOT_AT=45 FXTK_QUIT_AFTER=90
cd "$SHOT_DIR"
exec wine "$ROOT/demo-main/dist/win_sokol/fxtk_sokol.exe"
EOF
chmod +x "$SHOT_DIR/run.sh"
if ! timeout 120 xvfb-run -a -s "-screen 0 1280x800x24" bash "$SHOT_DIR/run.sh" > "$SHOT_DIR/run.log" 2>&1; then
    cat "$SHOT_DIR/run.log"
    exit 1
fi
if [ ! -s "$SHOT_DIR/win_gui_shot.png" ]; then
    cat "$SHOT_DIR/run.log"
    echo "FAIL win-wine-gui: no internal screenshot produced"
    exit 1
fi
sz=$(wc -c < "$SHOT_DIR/win_gui_shot.png")
if [ "$sz" -lt 10000 ]; then
    echo "FAIL win-wine-gui: screenshot suspiciously small (${sz}B, likely blank)"
    exit 1
fi
echo "win-wine-gui OK: fxtk_sokol.exe ran under Wine, internal GL readback screenshot ${sz} bytes"
