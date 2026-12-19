# ============================================================
# your_app/Makefile —— 最小起步工程
#   make        构建 ./your_app
#   make run    构建并运行
#   make clean
# 只需要两样东西：框架核心(components/fxtk) + 你要用的驱动(drivers/)
# ============================================================
# 核心源自动发现 (与 tools/golden.sh 同一套路): 手抄清单已漂移过一次 ——
# v2.5 新增 par/gesture/flex/svg 后这里漏链, fx_gesture_feed 未定义直接链接失败。
# 只排除 fxtk_font.c (SDL/ttf 文本后端; sokol 路径用 drivers/fxtk_font_stb.c, 同链会符号重复)。
CORE = $(filter-out ../components/fxtk/fxtk_font.c,$(wildcard ../components/fxtk/fxtk*.c))
DRV  = ../drivers/fxtk_app_sokol.c ../drivers/fxtk_sokol_driver.c ../drivers/fxtk_font_stb.c
INC  = -I. -I../components/fxtk -I../third_party/sokol -I../drivers -I../demo-main
CFLAGS = -Os -s -flto -ffunction-sections -fdata-sections -DNDEBUG
LIBS   = -lX11 -lXi -lXcursor -lGL -ldl -lpthread -lm

all: your_app
your_app: main.c $(CORE) $(DRV)
	gcc $(CFLAGS) $(INC) main.c $(DRV) $(CORE) -o $@ $(LIBS)
run: your_app
	./your_app
clean:
	rm -f your_app
.PHONY: all run clean
