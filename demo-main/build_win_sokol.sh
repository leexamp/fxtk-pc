#!/bin/bash
# ============================================================
# Windows 交叉编译 · sokol 后端 (单 exe, 无第三方 DLL)
#   ./build_win_sokol.sh            -> dist/win_sokol/fxtk_sokol.exe
#   ./build_win_sokol.sh app_en     -> 英文版
#   ./build_win_sokol.sh lua        -> dist/win_sokol/fxtk_lua.exe (内嵌 Lua 5.4)
# 与 SDL 版的关键差别: 不链接 SDL2/SDL2_ttf, 只链系统 opengl32 —— 产物是单个 exe,
# 不需要随包发 DLL(这是路线图 v2.4 "单 exe 无 DLL 依赖" 的达标路径)。
# ============================================================
set -e
cd "$(dirname "$0")"
TARGET=${1:-app}
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "缺 mingw, 先跑 ./setup_win_cross.sh"; exit 1; }
MAIN_SRC=main_sokol.c
EXTRA_SRC=""
EXTRA_INC=""
EXTRA_DEF=""
if [ "$TARGET" = "app" ]; then SRCS_APP="app.c app_desktop.c"; OUT=fxtk_sokol.exe
elif [ "$TARGET" = "lua" ]; then
    # Lua 演示：C 核心 + 内嵌 Lua 5.4（third_party/lua，编成 .o 直接链进 exe）+ fxtk_window
    MAIN_SRC=main_lua.c
    OUT=fxtk_lua.exe
    SRCS_APP=""
    EXTRA_INC="-I../bindings/lua -I../third_party/lua/src"
    EXTRA_DEF=""
    LUA_SRC=$(find ../third_party/lua/src -maxdepth 1 -name "*.c" ! -name "lua.c" ! -name "luac.c" | sort | tr "\n" " ")
    EXTRA_SRC="$LUA_SRC ../bindings/lua/fxtk_lua.c ../drivers/fxtk_window.c"
else SRCS_APP="app_en.c app_desktop_en.c"; OUT=fxtk_sokol_en.exe; fi
mkdir -p dist/win_sokol
# 体积: 与 Linux 侧同档, 但按 mingw 实测【不能】加 -fdata-sections(LTO 会把 PE 的 .data
# 实体化成几十 MB 零填充), 见 build_win_cross.sh 里的同一注释。
# -static/-static-libgcc: 把 winpthreads 与 libgcc 静态链进去 —— 否则 raymarch 用的线程
# 会引出 libwinpthread-1.dll, 那就又变成"要带 DLL"了(与达标目标相反)。
SZ="-Os -DNDEBUG -s -flto -ffunction-sections -static -static-libgcc -fmerge-all-constants \
    -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -fno-stack-protector -fno-ident \
    -Wl,--gc-sections -Wl,--build-id=none"
echo "🔨 [sokol/$TARGET] -> dist/win_sokol/$OUT"
x86_64-w64-mingw32-gcc $SZ -I. -I../components/fxtk -I../drivers -I../third_party/sokol $EXTRA_INC $EXTRA_DEF \
    ../components/fxtk/fxtk.c ../components/fxtk/fxtk_draw.c \
    ../components/fxtk/fxtk_widgets.c ../components/fxtk/fxtk_effects.c \
    ../components/fxtk/fxtk_extra.c ../components/fxtk/fxtk_backends.c \
    ../components/fxtk/fxtk_par.c \
    ../components/fxtk/fxtk_gesture.c \
    ../components/fxtk/fxtk_flex.c \
    ../components/fxtk/fxtk_svg.c \
    ../drivers/fxtk_sokol_driver.c ../drivers/fxtk_font_stb.c ../drivers/$MAIN_SRC \
    $SRCS_APP raymarch.c gpu_raymarch_stub.c $EXTRA_SRC \
    -o dist/win_sokol/$OUT \
    -mwindows -Wl,--exclude-all-symbols -Wl,--file-alignment=512 -Wl,--no-insert-timestamp \
    -lopengl32 -lgdi32 -luser32 -lshell32 -lole32 -lcomdlg32 -ldwmapi -lpthread -lm
if [ "$TARGET" = "lua" ]; then
    # 把脚本和语法层放到 exe 旁边：exe 会优先找 <exe目录>/demo-lua/app.lua
    # 先清旧目录再拷, 避免以前放进 dist 里的旧二进制/旧脚本残留混进发布包
    rm -rf dist/win_sokol/lua dist/win_sokol/demo-lua
    cp -r ../demo-lua ../lua dist/win_sokol/
    # 通用 runner 兼容名：同一份 exe，脚本在运行时加载，改 app.lua 不用重新编译
    cp -f dist/win_sokol/fxtk_lua.exe dist/win_sokol/fxtk_lua_runner.exe
fi
ls -la dist/win_sokol/$OUT | awk '{printf "✅ 产物: %s  (%.1f KB)\n", $9, $5/1024}'
echo "依赖(应只有 Windows 系统 DLL):"
x86_64-w64-mingw32-objdump -p dist/win_sokol/$OUT | grep "DLL Name" | sort -u | sed 's/^/   /'
