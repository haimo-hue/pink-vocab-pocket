# 单词机 V1 应用层 —— 放进官方工程 main/ 时用这份替换/合并 main/CMakeLists.txt。
# ★ 未实际编译验证(本轮不编译官方工程)。合并时请对照官方 main/CMakeLists.txt:
#   - LVGL 组件名以官方工程实际依赖为准(注册表组件通常是 lvgl,
#     也可能通过 bsp 组件传递依赖,那样 REQUIRES 里可去掉);
#   - 官方 demo 的源文件(demo_*.c / ui_pixel*.c / main.c)不要再列进来,
#     入口是 dc_main.c 的 app_main,两个 app_main 会链接冲突。
# 词库与字库在 ../data/(见 data/FORMAT.md):要么把 data/ 整个拷到
# 工程里保持相对路径,要么把 vocab.h / vocab_data.c / lv_font_vocab_16.c
# 拷进 main/ 并把下面路径改成裸文件名。

idf_component_register(
    SRCS
        "dc_main.c"
        "dc_ui.c"
        "dc_mascot.c"
        "dc_logic.c"
        "dc_store.c"
        "../data/vocab_data.c"
        "../data/lv_font_vocab_16.c"
    INCLUDE_DIRS "." "../data"
    REQUIRES bsp nvs_flash esp_timer lvgl
)
