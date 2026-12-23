// dc_main.c —— 单词机 V1 入口(替代官方 demo 的 main.c)。
//
// 初始化顺序按 BSP 头文件要求:显示 -> LVGL -> 背光;电量(内部带 I2C);
// 按键回调只入队,活儿在自己的任务里干,动 LVGL 前加锁。
// 音频整体不初始化(V1 不要发音),ES8311 保持未配置状态。
//
// 省电:45 秒无按键降亮度,3 分钟无按键进 deep sleep(任一键低电平唤醒,
// 唤醒即重启,进度已落盘所以直接回主页)。主页长按确定手动息屏。
// ★ 深睡序列按 BSP 头文件注释拼的,未上真机验证,见 README 未验证项。
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_pins.h"
#include "dc_store.h"
#include "dc_ui.h"
#include "dc_i18n.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"

static const char *TAG = "danci";

#define DIM_AFTER_US   (45LL * 1000 * 1000)
#define SLEEP_AFTER_US (180LL * 1000 * 1000)
#define BACKLIGHT_NORMAL 80
#define BACKLIGHT_DIM 20

typedef struct { bsp_btn_t btn; bsp_btn_ev_t ev; } key_event_t;

static QueueHandle_t s_keys;
static volatile bool s_wake_guard;     // 深睡唤醒后那颗键还按着,先吞掉
static int64_t s_wake_guard_until;

RTC_DATA_ATTR static uint32_t s_time_magic;
bool dc_clock_is_valid(void) { return s_time_magic == 0x54494d45u && time(NULL) >= 1577836800; }

static void usb_clock_task(void *arg) {
    (void)arg;
    usb_serial_jtag_driver_config_t config = { .tx_buffer_size = 512, .rx_buffer_size = 512 };
    if (usb_serial_jtag_driver_install(&config) != ESP_OK) { vTaskDelete(NULL); return; }
    char line[64]; size_t used = 0; bool overflow = false;
    for (;;) {
        char ch;
        int n = usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(200));
        if (n <= 0) continue;
        if (ch == '\n' || ch == '\r') {
            line[used] = 0; used = 0;
            if (overflow) { overflow = false; continue; }
            if (!strcmp(line, "TIME?")) {
                ESP_LOGI(TAG, "USB_TIME_STATUS epoch=%lld valid=%d", (long long)time(NULL), dc_clock_is_valid());
                continue;
            }
            if (strncmp(line, "SET_TIME ", 9)) continue;
            char *end; long long epoch = strtoll(line + 9, &end, 10);
            if (*end || epoch < 1577836800 || epoch > 4102444800LL) continue;
            if (!bsp_lvgl_lock(2000)) continue;
            struct timeval tv = {.tv_sec = epoch, .tv_usec = 0};
            if (settimeofday(&tv, NULL) == 0) {
                s_time_magic = 0x54494d45u;
                dc_ui_time_update();
                ESP_LOGI(TAG, "USB_TIME_OK epoch=%lld", epoch);
            }
            bsp_lvgl_unlock();
        } else if (!overflow && used < sizeof(line) - 1) line[used++] = ch;
        else overflow = true;
    }
}

static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user) {
    (void)user;
    if (s_wake_guard) {
        if (ev == BSP_BTN_RELEASE || esp_timer_get_time() > s_wake_guard_until)
            s_wake_guard = false;
        return;   // 守卫期间的事件一律丢,避免醒来就误触长按
    }
    if (!s_keys) return;
    key_event_t e = {btn, ev};
    (void)xQueueSend(s_keys, &e, 0);
}

static void enter_deep_sleep(void) {
    // 长按息屏时键还按着;低电平唤醒条件当场成立就会立刻醒回来,
    // 所以先等松手(最多 5 秒,一直不松就放弃这次息屏)。
    for (int i = 0; i < 50; i++) {
        if (bsp_button_read_mv() >= BSP_BTN_MV_RELEASED_MIN) break;
        if (i == 49) { ESP_LOGW(TAG, DC_TEXT("按键一直按着,取消息屏", "Key held; sleep cancelled")); return; }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (bsp_lvgl_lock(1000)) {
        dc_ui_flush();          // 在锁内落盘,和 LVGL 定时器里的切题串行
        // 锁不放了:阻止 LVGL 在关屏过程中刷屏(BSP 头文件要求)。
        esp_deep_sleep_enable_gpio_wakeup(1ULL << BSP_BTN_GPIO,
                                          ESP_GPIO_WAKEUP_GPIO_LOW);
        bsp_battery_sleep();
        bsp_display_prepare_deep_sleep();
        int level = 1;
        bsp_button_prepare_deep_sleep(&level);
        if (level == 0) esp_restart();  // 最后一刻又被按住:重启比秒醒干净
        ESP_LOGI(TAG, DC_TEXT("深睡,任一键唤醒", "Deep sleep; press a study key to wake"));
        esp_deep_sleep_start();         // 不返回
    }
}

static void input_task(void *arg) {
    (void)arg;
    int64_t last_key = esp_timer_get_time();
    bool dimmed = false;
    for (;;) {
        key_event_t e;
        if (xQueueReceive(s_keys, &e, pdMS_TO_TICKS(1000)) == pdTRUE) {
            last_key = esp_timer_get_time();
            if (dimmed) {       // 降亮后的第一下只负责点亮,不误答题
                bsp_display_backlight(BACKLIGHT_NORMAL);
                dimmed = false;
                continue;
            }
            dc_ui_action_t action = DC_UI_NONE;
            if (bsp_lvgl_lock(500)) {
                action = dc_ui_key(e.btn, e.ev);
                bsp_lvgl_unlock();
            }
            if (action == DC_UI_WANT_SLEEP) enter_deep_sleep();
            continue;
        }
        if (dc_clock_is_valid() && bsp_lvgl_lock(500)) {
            dc_ui_time_update();
            bsp_lvgl_unlock();
        }
        int64_t idle = esp_timer_get_time() - last_key;
        if (idle > SLEEP_AFTER_US) {
            enter_deep_sleep();
            last_key = esp_timer_get_time();   // 息屏被取消时别忙等重试
        } else if (idle > DIM_AFTER_US && !dimmed) {
            bsp_display_backlight(BACKLIGHT_DIM);
            dimmed = true;
        }
    }
}

void app_main(void) {
    if (esp_reset_reason() == ESP_RST_POWERON) s_time_magic = 0;
    setenv("TZ", "CST-8", 1); tzset();
    ESP_LOGI(TAG, "Clock epoch=%lld valid=%d reset=%d", (long long)time(NULL), dc_clock_is_valid(), esp_reset_reason());
    ESP_LOGI(TAG, DC_TEXT("单词机 V1 启动", "Pink Vocab Pocket starting"));
    if (esp_sleep_get_wakeup_causes() & (1u << ESP_SLEEP_WAKEUP_GPIO)) {
        s_wake_guard = true;
        s_wake_guard_until = esp_timer_get_time() + 10LL * 1000 * 1000;
    }

    esp_err_t err = dc_store_init();
    if (err != ESP_OK)
        ESP_LOGE(TAG, DC_TEXT("NVS 初始化失败(%s),进度将无法保存", "NVS initialization failed (%s); progress cannot be saved"), esp_err_to_name(err));

    if (bsp_display_init() != ESP_OK || !bsp_lvgl_init()) {
        ESP_LOGE(TAG, DC_TEXT("显示/LVGL 初始化失败,无法继续", "Display initialization failed; cannot continue"));
        return;
    }
    bsp_display_backlight(BACKLIGHT_NORMAL);

    if (bsp_battery_init() != ESP_OK)
        ESP_LOGW(TAG, DC_TEXT("电量计不可用,主页电量显示 --", "Battery gauge unavailable; showing --"));

    s_keys = xQueueCreate(8, sizeof(key_event_t));
    if (!s_keys || bsp_button_init(on_key, NULL) != ESP_OK) {
        ESP_LOGE(TAG, DC_TEXT("按键初始化失败", "Button initialization failed"));
        return;
    }
    if (s_wake_guard && bsp_button_read_mv() >= BSP_BTN_MV_RELEASED_MIN)
        s_wake_guard = false;   // 唤醒键在驱动起来前就松了

    if (bsp_lvgl_lock(1000)) {
        dc_ui_init();
        bsp_lvgl_unlock();
    }
    // 栈给足:出题/干扰项在栈上放几组释义缓冲。
    xTaskCreate(input_task, "dc_input", 8192, NULL, 5, NULL);
    xTaskCreate(usb_clock_task, "dc_usb_clock", 6144, NULL, 4, NULL);
}
