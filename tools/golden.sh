#!/bin/bash
# ============================================================
# golden.sh — 金图回归 (无头, 可进 CI)
#
#   ./tools/golden.sh                回归: 渲染并与 test/golden/ 参考图逐像素比对
#   ./tools/golden.sh --update       重新生成参考图(仅在"刻意改动"后使用, 并在提交信息里说明)
#   ./tools/golden.sh --tol 4        容忍每个通道 4 级差(跨驱动/跨编码时用)
#   GOLDEN_SKIP_DEMO=1 ./tools/golden.sh    只跑画布示例(最快, CI 即此模式)
#
# 为什么能进 CI: 画布示例走纯软件假驱动, 不依赖显示器/GPU, 输出确定;
# 演示页走 SDL dummy 驱动 + 固定帧数, 但依赖本机 SDL_ttf/字体渲染, 因此 CI 只跑画布部分。
# ============================================================
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
GOLD="$ROOT/test/golden"
BASE_TMP="$(cd "${TMPDIR:-/tmp}" && pwd)"
TMP="$BASE_TMP/fxtk-golden.$$"
TOL=0; UPDATE=0

while [ $# -gt 0 ]; do
  case "$1" in
    --update) UPDATE=1; shift ;;
    --tol)    [ $# -ge 2 ] || { echo "--tol 需要一个数值参数" >&2; exit 2; }; TOL="$2"; shift 2 ;;
    --tol=*)  TOL="${1#--tol=}"; shift ;;
    *) echo "未知参数: $1" >&2; exit 2 ;;
  esac
done
TOL=${GOLDEN_TOL:-$TOL}
case "$TOL" in ''|*[!0-9]*) echo "容差 TOL 必须是非负整数: $TOL" >&2; exit 2 ;; esac

mkdir -p "$TMP/obj" "$GOLD"
fail=0
trap 'if [ $? -ne 0 ]; then echo "差异/中间产物保留在: $TMP"; else rm -rf "$TMP"; fi' EXIT

# 每个运行实例使用独立的 imgdiff 与临时文件, 不再共享 /tmp/imgdiff 导致并发冲突或旧二进制残留
gcc -O2 -I. tools/imgdiff.c -o "$TMP/imgdiff" -lm

# 核心源码自动发现(排除 fxtk_font.c: render_canvas.c 自带文字桩), 预编译成 .o 一次供全部画布示例复用,
# 不再每个示例都把整套核心重新编译一遍。路径统一用绝对路径, 方便在 demo-main 子 shell 里链接。
CORE_SRCS=$(ls components/fxtk/fxtk*.c | grep -v '/fxtk_font\.c$')
[ -n "$CORE_SRCS" ] || { echo "核心源码清单为空 (glob 失效)"; exit 1; }
OBJS=""
for src in $CORE_SRCS; do
  obj="$TMP/obj/$(basename "$src" .c).o"
  gcc -O2 -I"$ROOT/components/fxtk" -c "$src" -o "$obj"
  OBJS="$OBJS $obj"
done

n=0
echo "画布示例 (480x272, 纯软件驱动)"
for src in examples/canvas/canvas_*.c; do
  name=$(basename "$src" .c)
  if ! ( cd demo-main && gcc -O2 -I. -I../components/fxtk \
      test/render_canvas.c "../$src" $OBJS -o "$TMP/rc_$name" -lm -lpthread 2>"$TMP/${name}_cc.log" ); then
    echo "  编译失败 $name"; cat "$TMP/${name}_cc.log"; fail=1; continue
  fi
  "$TMP/rc_$name" 480 272 "$TMP/$name.png" >/dev/null 2>&1 || { echo "  渲染失败 $name"; fail=1; continue; }
  n=$((n+1))
  if [ "$UPDATE" = "1" ]; then cp "$TMP/$name.png" "$GOLD/$name.png"; echo "  更新 $name.png"; continue; fi
  if [ ! -f "$GOLD/$name.png" ]; then echo "  缺参考图 $name.png (先跑 --update)"; fail=1; continue; fi
  # 不写成 `imgdiff ... | sed ... || fail=1`: 管道退出码是 sed 的, 会吞掉差异失败。
  if "$TMP/imgdiff" "$TMP/$name.png" "$GOLD/$name.png" "$TMP/${name}_diff.png" "$TOL" >"$TMP/$name.diff.txt" 2>&1; then
    sed "s/^/  $name:/" "$TMP/$name.diff.txt"
  else
    sed "s/^/  $name:/" "$TMP/$name.diff.txt"
    fail=1
  fi
done

if [ "${GOLDEN_SKIP_DEMO:-0}" != "1" ]; then
  echo "演示页 (1280x720, SDL dummy; 非确定的 p4/p11 已排除; 依赖本机 SDL_ttf/字体)"
  ( cd demo-main && make -s test/bench >/dev/null 2>&1 || make test/bench >/dev/null )
  for p in 0 1 2 3 5 6 7 8 9 10; do
    ( cd demo-main && SDL_VIDEODRIVER=dummy ./test/bench 30 "$p" 1000 1280 720 "$TMP/demo_p$p.png" >/dev/null 2>&1 ) || { echo "  渲染失败 demo_p$p"; fail=1; continue; }
    n=$((n+1))
    if [ "$UPDATE" = "1" ]; then cp "$TMP/demo_p$p.png" "$GOLD/demo_p$p.png"; echo "  更新 demo_p$p.png"; continue; fi
    if [ ! -f "$GOLD/demo_p$p.png" ]; then echo "  缺参考图 demo_p$p.png"; fail=1; continue; fi
    if "$TMP/imgdiff" "$TMP/demo_p$p.png" "$GOLD/demo_p$p.png" "$TMP/demo_p${p}_diff.png" "$TOL" >"$TMP/demo_p$p.diff.txt" 2>&1; then
      sed "s/^/  demo_p$p:/" "$TMP/demo_p$p.diff.txt"
    else
      sed "s/^/  demo_p$p:/" "$TMP/demo_p$p.diff.txt"
      fail=1
    fi
  done
fi

if [ "$UPDATE" = "1" ]; then
  echo "参考图已更新: $n 张 -> test/golden/"
  exit 0
fi
if [ "$fail" = "0" ]; then
  echo "金图回归通过: $n 张全部一致 (容差 $TOL)"
else
  echo "金图回归失败: 有图不一致"
fi
exit $fail
