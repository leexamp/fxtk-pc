#!/bin/bash
# build_standalone.sh — 用 sokol 外壳把单个 app.c 编成独立单文件 GUI 程序 (不依赖 SDL/第三方 DLL)
# 用法:
#   ./build_standalone.sh my_app.c            # 生成同目录同名可执行文件 my_app
#   ./build_standalone.sh my_app.c /tmp/mybin # 指定输出路径
set -eu
[ $# -ge 1 ] || { echo "usage: $0 <app.c> [output_binary]" >&2; exit 2; }
SRC="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUT="${2:-${SRC%.*}}"
CC="${CC:-cc}"

# 核心源自动发现, 只排除 SDL_ttf 文本后端 fxtk_font.c (sokol 用 fxtk_font_stb.c)。
# 不要手抄 6 个 .c 的清单: 漏掉 fxtk_gesture/fxtk_par/fxtk_flex/fxtk_svg 会在链接期报未定义符号。
CORE="$(ls "$ROOT"/components/fxtk/fxtk*.c | grep -v '/fxtk_font\.c$')"
DRV="$ROOT/drivers/fxtk_app_sokol.c $ROOT/drivers/fxtk_sokol_driver.c $ROOT/drivers/fxtk_font_stb.c"

# shellcheck disable=SC2086
"$CC" -Os -DNDEBUG -Wall -Wextra \
    -I"$ROOT/components/fxtk" -I"$ROOT/drivers" -I"$ROOT/third_party/sokol" \
    "$SRC" $DRV $CORE \
    -o "$OUT" -lX11 -lXi -lXcursor -lGL -ldl -lpthread -lm
echo "built: $OUT"
