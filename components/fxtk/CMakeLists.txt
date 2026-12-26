# ⚠️ 已停用 (v2.5.3): ESP32 路径不再维护, 本文件仅作历史存档; CI / make 都不再用它。
#    SRCS 清单已补齐当前核心模块, 但 ESP-IDF 组件依赖未经验证 —— 不代表支持 ESP32。
#
# fxtk 库组件: 被 demo (根工程 main) 和 examples/* 共同引用
# v2.3.1: 补齐 fxtk_effects/fxtk_extra/fxtk_fs — 旧清单缺源, 组件链接必败 (undefined fx_draw_image_rot 等)
idf_component_register(
    SRCS "fxtk.c" "fxtk_draw.c" "fxtk_font.c" "fxtk_widgets.c"
         "fxtk_effects.c" "fxtk_extra.c" "fxtk_backends.c"
         "fxtk_gesture.c" "fxtk_flex.c" "fxtk_svg.c" "fxtk_par.c"
    INCLUDE_DIRS "."
    REQUIRES driver)
