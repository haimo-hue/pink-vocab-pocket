// dc_ui.h —— 界面与学习流程。所有函数都须在持有 LVGL 锁时调用
// (lv_timer 回调本身就在 LVGL 任务里,是例外且已在内部处理)。
#pragma once

#include "bsp_button.h"

#include <stdbool.h>

typedef enum {
    DC_UI_NONE = 0,
    DC_UI_WANT_SLEEP,   // 主页长按确定:请 main 走深睡流程
} dc_ui_action_t;

// 加载进度、判定天数、画主页。词库/内存不可用时画错误页并返回 false。
bool dc_ui_init(void);

dc_ui_action_t dc_ui_key(bsp_btn_t btn, bsp_btn_ev_t ev);

// 把脏进度与元数据落盘(深睡前、退轮时调用)。
bool dc_ui_flush(void);

void dc_ui_time_update(void);
bool dc_clock_is_valid(void);
