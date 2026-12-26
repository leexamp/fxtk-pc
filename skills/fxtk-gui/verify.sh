#!/bin/bash
# ============================================================================
# verify.sh — fxtk skill 防幻觉与参考实现自检闸门
#
#   ./verify.sh          静态符号/参数检查 + 参考程序 0 告警编译 + 独立构建脚本验证
#   ./verify.sh --run    额外在真实 GL 环境(或自动调 xvfb-run)跑每个参考程序 2 秒帧循环
#
# 无显示且无 xvfb-run 时, 运行阶段如实报 [N/A] 跳过而不算失败; 编译/符号检查永远必过。
# ============================================================================
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/fxtk-skill-verify.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
CC="${CC:-cc}"

echo "[1/4] 检查 SKILL.md 与参考代码中的 API 符号/常量/参数个数"
python3 "$ROOT/tools/check_skill.py"

CORE="$(ls "$ROOT"/components/fxtk/fxtk*.c | grep -v '/fxtk_font\.c$')"
DRV=("$ROOT/drivers/fxtk_app_sokol.c" "$ROOT/drivers/fxtk_sokol_driver.c" "$ROOT/drivers/fxtk_font_stb.c")
INC=(-I"$ROOT/components/fxtk" -I"$ROOT/drivers" -I"$ROOT/third_party/sokol")
LIBS=(-lX11 -lXi -lXcursor -lGL -ldl -lpthread -lm)

BINS=()
for src in ref_app.c ref_layout.c; do
  echo "[2/4] 编译 $src (-O2 -Wall -Wextra, 期望整个构建 0 告警)"
  bin="$TMP/${src%.c}"
  log="$TMP/${src%.c}.log"
  # shellcheck disable=SC2086
  if ! "$CC" -O2 -Wall -Wextra "${INC[@]}" "$HERE/$src" "${DRV[@]}" $CORE \
      -o "$bin" "${LIBS[@]}" >"$log" 2>&1; then
    echo "FAIL: $src 编译/链接失败:"
    cat "$log"
    exit 1
  fi
  n=$(grep -c 'warning:' "$log" || true)
  if [ "$n" != "0" ]; then
    echo "FAIL: $src 构建产生 $n 条告警:"
    cat "$log"
    exit 1
  fi
  echo "   OK: 0 error / 0 warning -> $bin ($(stat -c%s "$bin") B)"
  BINS+=("$bin")
done

echo "[3/4] 验证 build_standalone.sh 独立构建路径"
bash "$HERE/build_standalone.sh" "$HERE/ref_app.c" "$TMP/ref_standalone" >"$TMP/standalone.log" 2>&1 || {
  echo "FAIL: build_standalone.sh 构建失败:"; cat "$TMP/standalone.log"; exit 1; }
echo "   OK: standalone binary built ($(stat -c%s "$TMP/ref_standalone") B)"

echo "[4/4] 运行验证"
if [ "${1:-}" != "--run" ]; then
  echo "   (未传 --run: 跳过帧循环运行; 可运行 verify.sh --run 做真实 GL 运行自检)"
  echo "PASS: fxtk skill 编译与静态 API 自检全部通过"
  exit 0
fi

RUN_ENV=(LIBGL_ALWAYS_SOFTWARE=1 FXTK_HIDPI=0)
if [ -n "${DISPLAY:-}" ]; then
  LAUNCH=()
elif command -v xvfb-run >/dev/null 2>&1; then
  LAUNCH=(xvfb-run -a -s "-screen 0 1280x1024x24")
else
  echo "   [N/A] 当前环境既无 DISPLAY 也无 xvfb-run —— 跳过运行测试 (如实标记, 不算已验证)"
  exit 0
fi

for bin in "${BINS[@]}"; do
  name=$(basename "$bin")
  set +e
  env "${RUN_ENV[@]}" "${LAUNCH[@]}" timeout 2s "$bin" >"$TMP/run_$name.log" 2>&1
  rc=$?
  set -e
  # 124 = timeout 到期: 程序持续跑了 2 秒真实帧循环未崩溃; 0 = 程序自行正常退出
  if [ "$rc" = "124" ] || [ "$rc" = "0" ]; then
    echo "   OK: $name 在真实 GL 环境稳定运行 ($name 退出码 $rc)"
  else
    echo "FAIL: $name 运行异常退出 (退出码 $rc, 139=段错误 134=abort):"
    tail -20 "$TMP/run_$name.log" | sed 's/^/     /'
    exit 1
  fi
done
echo "PASS: fxtk skill 静态检查、0 告警编译、独立构建与运行自检全部通过"
