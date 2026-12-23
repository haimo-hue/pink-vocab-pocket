// dc_ui.c —— 单词机 V1 界面:主页 / 四选一 / 设置 / 结算。
//
// 内存克制(ESP32-C3 无 PSRAM,LVGL 用系统堆):单屏复用,换页/换题整屏
// clean 后重建,动画对象(撒花/对勾)随之删除,不缓存页面、不存图片,
// 小猫和对勾全用 LVGL 对象与线条画。常驻大块只有当前词书状态数组
// (每词 1 字节,1 万词 = 10KB)和题目队列(<1KB)。
#include "dc_ui.h"
#include "dc_i18n.h"

#include "bsp_battery.h"
#include "dc_fonts.h"
#include "dc_logic.h"
#include "dc_store.h"
#include "esp_log.h"
#include "esp_random.h"
#include "lvgl.h"
#include "vocab.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *TAG = "dc_ui";

#define COL_BG     0xFFF3F7
#define COL_CARD   0xFFFFFF
#define COL_INK    0x573747
#define COL_MUTED  0x957585
#define COL_ACCENT 0xC95083
#define COL_SEL    0xFCE0EC
#define COL_GREEN  0x2E9E5B
#define COL_GREEN_BG 0xDDF2E4
#define COL_RED    0xD64545
#define COL_RED_BG 0xFBE0E0

#define SESSION_DUE_LIMIT 80
#define SESSION_WORD_LIMIT 20
#define SESSION_CAP 200          // 含答错重排
#define FLUSH_EVERY_N_ANSWERS 1

typedef enum { PAGE_HOME, PAGE_QUIZ, PAGE_SETTINGS, PAGE_DONE, PAGE_WRONG, PAGE_ERROR } page_t;

typedef struct { uint16_t idx; uint8_t wrongs; } qitem_t;

static dc_meta_t s_meta;
static uint8_t *s_states;
static uint8_t *s_wrong;
static bool s_wrong_mode;
static int s_count;
static uint32_t s_rng;
static page_t s_page = PAGE_HOME;
static bool s_clock_uncertain;

static int s_sel;                // 当前页选中项
static lv_obj_t *s_rows[4];      // 可选行(主页3/设置3/选项4)
static lv_obj_t *s_content;
static lv_obj_t *s_nav_hint;
static lv_obj_t *s_home_clock;

static qitem_t s_queue[SESSION_CAP];
static int s_q_len, s_q_pos;
static int s_correct_pos;
static char s_word[DC_WORD_BUF];
static char s_phonetic[64];
static char s_meanings[4][DC_MEANING_BUF];
static bool s_busy;              // 动画中,吞按键
static bool s_wait_continue;     // 答错后等确定
static int s_sess_answered, s_sess_correct, s_sess_new, s_since_flush;

typedef struct {
    uint32_t magic;
    qitem_t queue[SESSION_CAP];
    int length, position, answered, correct, new_words;
} saved_session_t;
static bool s_ready;
static bool s_resumed;
static saved_session_t s_saved;
typedef struct {
    uint32_t magic, active;
    saved_session_t rounds[2];
} session_bundle_t;
static session_bundle_t s_sessions;
#define SESSION_BUNDLE_MAGIC 0x44534232u
#define RETRY_FLAG 0x80u
#define WRONG_ROUND_LIMIT 10

static void show_home(void);
static void show_wrong(void);
static void show_question(bool slide);
static void show_done(void);

// --- 小工具 ----------------------------------------------------------------

static lv_obj_t *plain(lv_obj_t *parent, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h,
                     uint32_t color, int radius) {
    lv_obj_t *o = plain(parent, x, y, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    if (color == COL_CARD) {
        lv_obj_set_style_border_width(o, 1, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(0xF0DCE5), 0);
    }
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       uint32_t color, int x, int y, int w, lv_text_align_t align) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    return l;
}

static void anim_exec_x(void *o, int32_t v) { lv_obj_set_x((lv_obj_t *)o, v); }
static void anim_exec_y(void *o, int32_t v) { lv_obj_set_y((lv_obj_t *)o, v); }
static void anim_exec_opa(void *o, int32_t v) {
    lv_obj_set_style_opa((lv_obj_t *)o, (lv_opa_t)v, 0);
}

static void animate(lv_obj_t *o, lv_anim_exec_xcb_t cb, int from, int to,
                    int ms, lv_anim_path_cb_t path) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, (uint32_t)ms);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

extern const lv_image_dsc_t mascot_kuromi;
extern const lv_image_dsc_t mascot_hello_kitty;

static void mascot_carousel(void *object, int32_t elapsed) {
    const lv_image_dsc_t *frame = elapsed < 6000 ? &mascot_kuromi : &mascot_hello_kitty;
    if (lv_image_get_src(object) != frame) lv_image_set_src(object, frame);
    int phase = elapsed % 6000;
    int opacity = LV_OPA_COVER;
    if (phase < 350) opacity = phase * LV_OPA_COVER / 350;
    else if (phase > 5650) opacity = (6000 - phase) * LV_OPA_COVER / 350;
    lv_obj_set_style_opa(object, (lv_opa_t)opacity, 0);
}

static lv_obj_t *make_cat(lv_obj_t *parent, int x, int y) {
    lv_obj_t *image = lv_image_create(parent);
    lv_image_set_src(image, &mascot_kuromi);
    lv_obj_set_pos(image, x - 3, y);
    lv_anim_t carousel;
    lv_anim_init(&carousel);
    lv_anim_set_var(&carousel, image);
    lv_anim_set_values(&carousel, 0, 11999);
    lv_anim_set_duration(&carousel, 12000);
    lv_anim_set_repeat_count(&carousel, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&carousel, mascot_carousel);
    lv_anim_set_path_cb(&carousel, lv_anim_path_linear);
    lv_anim_start(&carousel);
    return image;
}

static void cat_bob(lv_obj_t *cat, int y) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, cat);
    lv_anim_set_values(&a, y, y - 3);
    lv_anim_set_duration(&a, 1300);
    lv_anim_set_playback_duration(&a, 1300);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&a, anim_exec_y);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

// 撒花:16 个小色块从顶部落下。挂在当前页上,换题 clean 时一起删。
static void confetti(lv_obj_t *parent) {
    static const uint32_t colors[] = {COL_ACCENT, 0xF4ABC8, 0xCDB7E9,
                                      0xF0D199, 0xB9DBCB};
    for (int i = 0; i < 16; i++) {
        int x = 14 + dc_rng_below(&s_rng, 212);
        lv_obj_t *p = box(parent, x, -12, 6, 9, colors[i % 5], 2);
        lv_obj_set_style_transform_rotation(p, dc_rng_below(&s_rng, 900), 0);
        animate(p, anim_exec_y, -12, 150 + dc_rng_below(&s_rng, 150),
                 620 + dc_rng_below(&s_rng, 300), lv_anim_path_ease_in);
    }
}

// 绿色对勾徽章:圆 + lv_line 折线,从上方弹入。
static void check_badge(lv_obj_t *parent, int x, int y) {
    static const lv_point_precise_t pts[] = {{10, 24}, {20, 34}, {38, 12}};
    lv_obj_t *badge = box(parent, x, y - 18, 48, 48, COL_GREEN, 24);
    lv_obj_t *line = lv_line_create(badge);
    lv_line_set_points(line, pts, 3);
    lv_obj_set_style_line_width(line, 6, 0);
    lv_obj_set_style_line_color(line, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    animate(badge, anim_exec_y, y - 18, y, 260, lv_anim_path_overshoot);
}

static lv_obj_t *new_page(void) {
    lv_obj_t *scr = lv_screen_active();
    s_home_clock = NULL;
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    memset(s_rows, 0, sizeof s_rows);
    s_nav_hint = NULL;
    s_content = plain(scr, 0, 0, 240, 320);
    return s_content;
}

static void style_row(int i, bool selected) {
    if (!s_rows[i]) return;
    lv_obj_set_style_bg_color(s_rows[i],
        lv_color_hex(selected ? COL_SEL : COL_CARD), 0);
    lv_obj_set_style_border_width(s_rows[i], selected ? 2 : 1, 0);
    lv_obj_set_style_border_color(s_rows[i], lv_color_hex(selected ? COL_ACCENT : 0xF0DCE5), 0);
}

static void refresh_rows(int n) {
    for (int i = 0; i < n; i++) style_row(i, i == s_sel);
}

static lv_obj_t *menu_row(lv_obj_t *parent, int i, int y, const char *text) {
    lv_obj_t *row = box(parent, 20, y, 200, 38, COL_CARD, 12);
    label(row, text, DC_FONT_UI, COL_INK, 14, 9, 176, LV_TEXT_ALIGN_LEFT);
    s_rows[i] = row;
    return row;
}

// --- 词书与天数 ------------------------------------------------------------

bool dc_ui_flush(void) {
    if (s_states) dc_store_flush(s_meta.book, s_states, s_count);
    if (s_ready) {
        memset(&s_saved, 0, sizeof(s_saved));
        if (s_q_len > 0 && s_q_pos < s_q_len) {
            s_saved.magic = 0x5155495au;
            memcpy(s_saved.queue, s_queue, sizeof(s_queue));
            s_saved.length = s_q_len; s_saved.position = s_q_pos;
            s_saved.answered = s_sess_answered; s_saved.correct = s_sess_correct;
            s_saved.new_words = s_sess_new;
        }
        s_sessions.magic = SESSION_BUNDLE_MAGIC;
        s_sessions.active = s_wrong_mode ? 1 : 0;
        s_sessions.rounds[s_sessions.active] = s_saved;
        if (dc_store_checkpoint_wrong(&s_meta, s_states, s_count, &s_sessions, sizeof(s_sessions), s_wrong) != ESP_OK) return false;
        ESP_LOGI(TAG, "Checkpoint saved book=%d next=%d/%d answered=%d", s_meta.book, s_q_pos, s_q_len, s_sess_answered);
    }
    s_since_flush = 0;
    return true;
}

// 把当前词书补推进到 meta.day_index(换书期间漏掉的天在这里补上)。
static void catch_up_book(void) {
    int b = s_meta.book;
    if (s_meta.book_day[b] <= 0) s_meta.book_day[b] = s_meta.day_index;
    int diff = (int)(s_meta.day_index - s_meta.book_day[b]);
    if (diff <= 0) return;
    dc_advance_days(s_states, s_count, diff);
    dc_advance_days(s_wrong, s_count, diff);
    dc_store_mark_all_dirty(s_count);   // 全 0 的块 flush 时自动跳过
    s_meta.new_done_today[b] = 0;
    s_meta.book_day[b] = s_meta.day_index;
    dc_ui_flush();
}

static bool load_book(int book) {
    int nbooks = (int)vocab_book_count;
    if (nbooks > DC_MAX_BOOKS) nbooks = DC_MAX_BOOKS;
    if (nbooks < 1) return false;
    if (book < 0 || book >= nbooks) book = 0;
    int count = (int)vocab_books[book].count;
    if (count < 4 || count >= 65536) {
        ESP_LOGE(TAG, DC_TEXT("词书 %d 词数异常: %d", "Book %d has invalid word count: %d"), book, count);
        return false;
    }
    if (s_wrong && dc_store_save_wrong(s_meta.book, s_wrong, s_count) != ESP_OK) return false;
    uint8_t *states = dc_store_load_book(book, count);
    uint8_t *wrong = dc_store_load_wrong(book, count);
    if (!states || !wrong) { free(states); free(wrong); return false; }
    free(s_states); free(s_wrong);
    s_states = states; s_wrong = wrong;
    s_count = count;
    s_meta.book = (int8_t)book;
    if (s_meta.cursor[book] > count) s_meta.cursor[book] = (uint16_t)count;
    catch_up_book();
    return true;
}

// USB 校时后按北京时间零点推进；未校时或断电时保留现有学习日。
static void check_new_day(void) {
    int64_t now = (int64_t)time(NULL);
    if (!dc_clock_is_valid()) { s_clock_uncertain = true; return; }
    if (!dc_store_calendar_ready()) return;
    if (s_meta.day_anchor <= 0) {
        s_meta.day_anchor = now > 0 ? now : 1;
        dc_store_save_meta(&s_meta);
        return;
    }
    int days = dc_calendar_days(s_meta.day_anchor, now);
    if (days < 0) {
        s_clock_uncertain = true;
        ESP_LOGW(TAG, DC_TEXT("时钟不可信(anchor=%lld now=%lld),等用户手动推进", "Clock invalid (anchor=%lld now=%lld); waiting for synchronization"),
                 (long long)s_meta.day_anchor, (long long)now);
        return;
    }
    if (days > 0) {
        s_meta.day_index += days;
        s_meta.day_anchor += (int64_t)days * 86400;
        dc_store_save_meta(&s_meta);
    }
}

static int new_remaining_today(void) {
    int left = (int)s_meta.new_per_day - s_meta.new_done_today[s_meta.book];
    int unlearned = s_count - dc_count_stats(s_states, s_count).learned;
    if (left > unlearned) left = unlearned;
    return left < 0 ? 0 : left;
}

// --- 主页 / 设置 -----------------------------------------------------------

// Update only the existing header label: keep selection and carousel running.
static const char *book_title(int book) {
#if DC_IS_ENGLISH
    return book == 0 ? "IELTS" : "High Freq";
#else
    return vocab_books[book].name;
#endif
}

static void refresh_home_clock(void) {
    if (s_page != PAGE_HOME || !s_home_clock) return;
    char date[24] = "--/-- --:--", battery[12], text[96];
    if (dc_clock_is_valid()) {
        time_t now = time(NULL);
        struct tm local;
        if (localtime_r(&now, &local)) strftime(date, sizeof(date), "%m/%d %H:%M", &local);
    }
    int soc = bsp_battery_soc();
    if (soc >= 0) snprintf(battery, sizeof(battery), "%d%%", soc);
    else snprintf(battery, sizeof(battery), "--%%");
    snprintf(text, sizeof(text), DC_TEXT("%s 第%d天 %s", "%s Day%d %s"), date, (int)s_meta.day_index, battery);
    if (strcmp(lv_label_get_text(s_home_clock), text)) lv_label_set_text(s_home_clock, text);
}

static void show_home(void) {
    s_wait_continue = false;
    s_page = PAGE_HOME;
    s_sel = 0;
    lv_obj_t *c = new_page();
    dc_stats_t st = dc_count_stats(s_states, s_count);
    char buf[96];

    s_home_clock = label(c, "", DC_FONT_UI, COL_MUTED, 10, 14, 220, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(s_home_clock, LV_LABEL_LONG_CLIP);
    refresh_home_clock();

    lv_obj_t *cat = make_cat(c, 91, 36);
    cat_bob(cat, 36);

    box(c, 16, 104, 208, 44, COL_CARD, 14);
    snprintf(buf, sizeof buf, DC_TEXT("今日  复习 %d · 新词 %d", "Today: review %d | new %d"),
             st.due, new_remaining_today());
    label(c, buf, DC_FONT_UI, COL_INK, 10, 106, 220, LV_TEXT_ALIGN_CENTER);
    snprintf(buf, sizeof buf, DC_TEXT("已学 %d/%d · 连对 %d", "Seen %d/%d | Run %d"),
             st.learned, s_count, s_meta.streak);
    label(c, buf, DC_FONT_UI, COL_MUTED, 10, 128, 220, LV_TEXT_ALIGN_CENTER);

    // 总进度条
    box(c, 30, 154, 180, 8, 0xF0DCE5, 4);
    int w = s_count ? (int)(180LL * st.learned / s_count) : 0;
    if (w > 0) box(c, 30, 154, w < 8 ? 8 : w, 8, COL_ACCENT, 4);

    menu_row(c, 0, 166, (st.due || new_remaining_today())
                             ? DC_TEXT("开始学习", "Study") : DC_TEXT("今日完成 · 再来 10 个", "Done | 10 more"));
    dc_stats_t errors = dc_count_stats(s_wrong, s_count);
    snprintf(buf, sizeof buf, DC_TEXT("错题集 · 到期 %d", "Mistakes | due %d"), errors.due);
    menu_row(c, 1, 198, buf);
    snprintf(buf, sizeof buf, DC_TEXT("词书:%s", "Book: %s"), book_title(s_meta.book));
    menu_row(c, 2, 230, buf);
    menu_row(c, 3, 262, DC_TEXT("设置", "Settings"));
    for (int i = 0; i < 4; i++) {
        lv_obj_set_height(s_rows[i], 30);
        lv_obj_set_y(lv_obj_get_child(s_rows[i], 0), 5);
    }
    refresh_rows(4);

    if (!s_clock_uncertain)
        label(c, DC_TEXT("长按 OK 息屏", "Hold OK: sleep"), DC_FONT_UI, COL_MUTED, 10, 298, 220, LV_TEXT_ALIGN_CENTER);
    if (s_clock_uncertain)
        label(c, DC_TEXT("日期不确定,去设置里推进一天", "Clock unset: sync via USB"), DC_FONT_UI, COL_RED,
              10, 300, 220, LV_TEXT_ALIGN_CENTER);
}

static void show_wrong(void) {
    s_wait_continue = false;
    s_page = PAGE_WRONG; s_sel = 0;
    lv_obj_t *c = new_page();
    char buf[96];
    dc_stats_t st = dc_count_stats(s_wrong, s_count);
    label(c, DC_TEXT("错题集", "Mistake notebook"), DC_FONT_UI, COL_INK, 20, 20, 200, LV_TEXT_ALIGN_CENTER);
    snprintf(buf, sizeof(buf), DC_TEXT("共 %d 个 · 到期 %d 个", "Total %d | Due %d"), st.learned, st.due);
    label(c, buf, DC_FONT_UI, COL_MUTED, 10, 72, 220, LV_TEXT_ALIGN_CENTER);
    label(c, DC_TEXT("间隔复习:1/2/4/7/15/30天", "Review: 1/2/4/7/15/30d"), DC_FONT_UI, COL_MUTED, 10, 108, 220, LV_TEXT_ALIGN_CENTER);
    menu_row(c, 0, 166, st.due ? DC_TEXT("开始复习 · 最多10个", "Review | up to 10") : DC_TEXT("暂无到期错题", "No mistakes due"));
    menu_row(c, 1, 212, DC_TEXT("返回", "Back"));
    refresh_rows(2);
    label(c, DC_TEXT("答错后重记 · 答对后延长间隔", "Miss: reset | Pass: space out"), DC_FONT_UI, COL_MUTED, 10, 268, 220, LV_TEXT_ALIGN_CENTER);
}

static void show_settings(void) {
    s_page = PAGE_SETTINGS;
    lv_obj_t *c = new_page();
    char buf[96];
    label(c, DC_TEXT("设置", "Settings"), DC_FONT_UI, COL_INK, 20, 20, 200, LV_TEXT_ALIGN_CENTER);
    snprintf(buf, sizeof buf, DC_TEXT("每天新词:%d 个", "Daily new: %d"), s_meta.new_per_day);
    menu_row(c, 0, 70, buf);
    snprintf(buf, sizeof buf, DC_TEXT("推进一天(现在第 %d 天)", "Next day (now %d)"), (int)s_meta.day_index);
    menu_row(c, 1, 118, buf);
    menu_row(c, 2, 166, DC_TEXT("返回", "Back"));
    refresh_rows(3);
    label(c, DC_TEXT("确定键切换/执行 · 长按确定返回", "OK: select | Hold: back"), DC_FONT_UI, COL_MUTED,
          10, 230, 220, LV_TEXT_ALIGN_CENTER);
    label(c, DC_TEXT("主页长按确定 = 息屏", "Home: hold OK to sleep"), DC_FONT_UI, COL_MUTED,
          10, 256, 220, LV_TEXT_ALIGN_CENTER);
}

static void show_done(void) {
    s_page = PAGE_DONE;
    lv_obj_t *c = new_page();
    char buf[96];
    confetti(c);
    lv_obj_t *cat = make_cat(c, 91, 46);
    cat_bob(cat, 46);
    label(c, DC_TEXT("本轮完成!", "Round complete!"), DC_FONT_UI, COL_INK, 10, 112, 220, LV_TEXT_ALIGN_CENTER);
    snprintf(buf, sizeof buf, DC_TEXT("答了 %d 题 · 答对 %d", "Answered %d | Right %d"), s_sess_answered, s_sess_correct);
    label(c, buf, DC_FONT_UI, COL_INK, 10, 148, 220, LV_TEXT_ALIGN_CENTER);
    snprintf(buf, sizeof buf, DC_TEXT("新词 %d · 连对 %d(最佳 %d)", "New %d | Run %d/%d"),
             s_sess_new, s_meta.streak, s_meta.best_streak);
    label(c, buf, DC_FONT_UI, COL_MUTED, 10, 176, 220, LV_TEXT_ALIGN_CENTER);
    label(c, DC_TEXT("按确定回主页", "OK: home"), DC_FONT_UI, COL_MUTED, 10, 250, 220, LV_TEXT_ALIGN_CENTER);
    dc_ui_flush();
}

// --- 答题 ------------------------------------------------------------------

static bool vocab_text_cb(void *ctx, int index, char *word, size_t wc,
                          char *meaning, size_t mc) {
    (void)ctx;
    vocab_entry_t e;
    if (!vocab_get(&vocab_books[s_meta.book], index, &e)) return false;
    snprintf(word, wc, "%s", e.word ? e.word : "");
    snprintf(meaning, mc, "%s", e.meaning ? e.meaning : "");
    return word[0] && meaning[0];
}

static bool restore_session(const saved_session_t *saved) {
    s_q_len = s_q_pos = 0;
    s_sess_answered = s_sess_correct = s_sess_new = 0;
    if (saved->magic != 0x5155495au || saved->length <= 0 ||
        saved->length > SESSION_CAP || saved->position < 0 || saved->position >= saved->length) return false;
    for (int i = 0; i < saved->length; i++) if (saved->queue[i].idx >= s_count) return false;
    memcpy(s_queue, saved->queue, sizeof(s_queue));
    s_q_len = saved->length; s_q_pos = saved->position;
    s_sess_answered = saved->answered; s_sess_correct = saved->correct;
    s_sess_new = saved->new_words;
    return true;
}

static bool switch_session(bool wrong_mode) {
    if (s_wrong_mode == wrong_mode) return true;
    if (!dc_ui_flush()) return false;
    s_wrong_mode = wrong_mode;
    s_resumed = restore_session(&s_sessions.rounds[wrong_mode ? 1 : 0]);
    return true;
}

static void start_session(void) {
    if (s_resumed && s_q_pos < s_q_len) {
        s_resumed = false;
        show_question(false);
        return;
    }
    uint16_t idxs[SESSION_CAP];
    int n = s_wrong_mode
        ? dc_build_queue(s_wrong, s_count, 0, 0, WRONG_ROUND_LIMIT, idxs, WRONG_ROUND_LIMIT, &s_rng)
        : dc_build_queue(s_states, s_count, s_meta.cursor[s_meta.book],
                           new_remaining_today(), SESSION_DUE_LIMIT,
                           idxs, SESSION_WORD_LIMIT, &s_rng);
    if (n == 0 && s_wrong_mode) { show_wrong(); return; }
    if (n == 0 && s_meta.cursor[s_meta.book] < s_count) {
        // 今日任务做完了还按开始:加餐 10 个新词(不占明天配额的账,
        // new_done_today 会超,但明天清零,无所谓)。
        n = dc_build_queue(s_states, s_count, s_meta.cursor[s_meta.book],
                           10, 0, idxs, SESSION_WORD_LIMIT, &s_rng);
    }
    if (n == 0) {   // 整本学完且无到期
        s_sess_answered = s_sess_correct = s_sess_new = 0;
        show_done();
        return;
    }
    for (int i = 0; i < n; i++) s_queue[i] = (qitem_t){idxs[i], 0};
    s_q_len = n;
    s_q_pos = 0;
    s_sess_answered = s_sess_correct = s_sess_new = 0;
    dc_ui_flush();
    show_question(false);
}

static void show_question(bool slide) {
    s_busy = false;
    s_wait_continue = false;
    if (s_q_pos >= s_q_len) { show_done(); return; }
    s_page = PAGE_QUIZ;
    s_sel = 0;
    int answer = s_queue[s_q_pos].idx;

    vocab_entry_t e;
    if (!vocab_get(&vocab_books[s_meta.book], answer, &e)) { s_q_pos++; show_question(slide); return; }
    snprintf(s_word, sizeof s_word, "%s", e.word ? e.word : "?");
    // 数据层音标不带斜杠、可能为空(雅思 246 词无音标),UI 自己加 / /
    if (e.phonetic && e.phonetic[0])
        snprintf(s_phonetic, sizeof s_phonetic, "/%s/", e.phonetic);
    else
        s_phonetic[0] = '\0';

#if DC_IS_ENGLISH
    // A complete first pronunciation fits where a long list of variants would wrap.
    lv_point_t ipa_size;
    lv_text_get_size(&ipa_size, s_phonetic, DC_FONT_IPA, 0, 0, 10000, LV_TEXT_FLAG_NONE);
    if (ipa_size.x > 224) {
        size_t first = strcspn(e.phonetic, ",;");
        snprintf(s_phonetic, sizeof(s_phonetic), "/%.*s/", (int)first, e.phonetic);
    }
#endif
    int idx[4];
    if (!dc_make_choices(s_count, answer, vocab_text_cb, NULL, &s_rng,
                         idx, &s_correct_pos)) {
        s_q_pos++; show_question(slide); return;
    }
    for (int i = 0; i < 4; i++) {
        vocab_entry_t o;
        s_meanings[i][0] = '\0';
        if (vocab_get(&vocab_books[s_meta.book], idx[i], &o) && o.meaning)
            snprintf(s_meanings[i], DC_MEANING_BUF, "%s", o.meaning);
    }

    lv_obj_t *c = new_page();
    char buf[64];
    int base = s_q_len;
    for (int i = 0; i < s_q_len; i++) if (s_queue[i].wrongs & RETRY_FLAG) { base = i; break; }
    bool retry = s_q_pos >= base;
    int phase_pos = retry ? s_q_pos - base : s_q_pos;
    int phase_len = retry ? s_q_len - base : base;
    snprintf(buf, sizeof buf, "%s %d/%d", retry ? DC_TEXT("错题", "Retry") : (s_wrong_mode ? DC_TEXT("复习", "Review") : DC_TEXT("学习", "Study")), phase_pos + 1, phase_len);
    label(c, buf, DC_FONT_UI, COL_MUTED, 20, 12, 110, LV_TEXT_ALIGN_LEFT);
    snprintf(buf, sizeof buf, DC_TEXT("连对 %d", "Run %d"), s_meta.streak);
    label(c, buf, DC_FONT_UI, COL_ACCENT, 140, 12, 80, LV_TEXT_ALIGN_RIGHT);
    box(c, 20, 36, 200, 5, 0xF0DCE5, 3);
    int w = phase_len ? 200 * phase_pos / phase_len : 0;
    if (w > 0) box(c, 20, 36, w < 5 ? 5 : w, 5, COL_GREEN, 3);

    // 长单词降字号,宁可小一点也不要截断
    const lv_font_t *wf = strlen(s_word) > 14 ? DC_FONT_WORD_SMALL : DC_FONT_WORD;
#if DC_IS_ENGLISH
    lv_point_t word_size;
    lv_text_get_size(&word_size, s_word, wf, 0, 0, 10000, LV_TEXT_FLAG_NONE);
    if (word_size.x > 224) wf = DC_FONT_WORD_SMALL;
#endif
    label(c, s_word, wf, COL_INK, 8, 44, 224, LV_TEXT_ALIGN_CENTER);
    if (s_phonetic[0])
        label(c, s_phonetic, DC_FONT_IPA, COL_MUTED, 8, 80, 224, LV_TEXT_ALIGN_CENTER);

    for (int i = 0; i < 4; i++) {
        lv_obj_t *row = box(c, 18, 104 + i * 45, 204, 42, COL_CARD, 12);
        lv_obj_t *l = label(row, s_meanings[i], DC_FONT_CJK, COL_INK,
                            10, 1, 186, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_height(l, 40);
        s_rows[i] = row;
    }
    refresh_rows(4);
    s_nav_hint = label(c, DC_TEXT("长按 OK 返回主页", "Hold OK: home"), DC_FONT_UI, COL_MUTED,
                       10, 290, 220, LV_TEXT_ALIGN_CENTER);

    if (slide) {   // 切题:整页从右侧滑入
        lv_obj_set_x(c, 240);
        animate(c, anim_exec_x, 240, 0, 220, lv_anim_path_ease_out);
    }
}

static void shake_done_cb(lv_anim_t *a) { lv_obj_set_x((lv_obj_t *)a->var, 0); }

static void next_question_cb(lv_timer_t *t) {
    (void)t;   // 在 LVGL 任务里跑,不用加锁
    if (s_page == PAGE_QUIZ) show_question(true);
}

static void requeue_current(void) {
    if (s_q_len >= SESSION_CAP) return;
    qitem_t item = s_queue[s_q_pos];
    if (item.wrongs & RETRY_FLAG) return; // One retry per wrong word at the end.
    for (int i = s_q_pos + 1; i < s_q_len; i++)
        if (s_queue[i].idx == item.idx && (s_queue[i].wrongs & RETRY_FLAG)) return;
    item.wrongs = RETRY_FLAG | 1;
    s_queue[s_q_len++] = item;
}

static void answer_current(void) {
    if (s_nav_hint) lv_obj_add_flag(s_nav_hint, LV_OBJ_FLAG_HIDDEN);
    qitem_t *item = &s_queue[s_q_pos];
    int idx = item->idx;
    bool correct = (s_sel == s_correct_pos);
    bool was_new = !dc_state_seen(s_states[idx]);

    s_states[idx] = dc_apply_answer(s_states[idx], correct, item->wrongs > 0);
    if (!correct || dc_state_due(s_wrong[idx]))
        s_wrong[idx] = dc_apply_answer(s_wrong[idx], correct, (item->wrongs & RETRY_FLAG) != 0);
    dc_store_mark_dirty(idx);
    s_sess_answered++;
    if (was_new) {
        s_sess_new++;
        if (s_meta.new_done_today[s_meta.book] < 250)
            s_meta.new_done_today[s_meta.book]++;
        while (s_meta.cursor[s_meta.book] < s_count &&
               dc_state_seen(s_states[s_meta.cursor[s_meta.book]]))
            s_meta.cursor[s_meta.book]++;
    }

    // 选项上色:正确项绿,选错的那项红
    lv_obj_set_style_bg_color(s_rows[s_correct_pos], lv_color_hex(COL_GREEN_BG), 0);
    lv_obj_set_style_border_width(s_rows[s_correct_pos], 2, 0);
    lv_obj_set_style_border_color(s_rows[s_correct_pos], lv_color_hex(COL_GREEN), 0);

    if (correct) {
        s_sess_correct++;
        s_meta.streak++;
        if (s_meta.streak > s_meta.best_streak) s_meta.best_streak = s_meta.streak;
        s_busy = true;
        check_badge(s_content, 178, 44);
        // 撒花只在连对里程碑放,每题都放既腻又费电
        if (s_meta.streak % 5 == 0) confetti(s_content);
        if (s_meta.streak >= 3) {
            char buf[32];
            snprintf(buf, sizeof buf, DC_TEXT("连对 %d!", "Run %d!"), s_meta.streak);
            lv_obj_t *l = label(s_content, buf, DC_FONT_UI, COL_GREEN,
                                10, 290, 220, LV_TEXT_ALIGN_CENTER);
            animate(l, anim_exec_opa, 0, LV_OPA_COVER, 180, lv_anim_path_ease_out);
        }
        s_q_pos++;
        lv_timer_t *t = lv_timer_create(next_question_cb, 780, NULL);
        lv_timer_set_repeat_count(t, 1);
    } else {
        s_meta.streak = 0;
        item->wrongs++;
        lv_obj_set_style_bg_color(s_rows[s_sel], lv_color_hex(COL_RED_BG), 0);
        lv_obj_set_style_border_width(s_rows[s_sel], 2, 0);
        lv_obj_set_style_border_color(s_rows[s_sel], lv_color_hex(COL_RED), 0);
        // 抖一下:整页左右小幅往返,结束必须回到 0
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_content);
        lv_anim_set_values(&a, -7, 7);
        lv_anim_set_duration(&a, 55);
        lv_anim_set_playback_duration(&a, 55);
        lv_anim_set_repeat_count(&a, 3);
        lv_anim_set_exec_cb(&a, anim_exec_x);
        lv_anim_set_path_cb(&a, lv_anim_path_linear);
        lv_anim_set_completed_cb(&a, shake_done_cb);  // 往返终点在 -7,归位
        lv_anim_start(&a);
        s_wait_continue = true;
        char buf[DC_WORD_BUF + DC_MEANING_BUF + 4];
        snprintf(buf, sizeof buf, "%s = %s", s_word, s_meanings[s_correct_pos]);
#if DC_IS_ENGLISH
        label(s_content, "Correct in green. OK: next", DC_FONT_UI, COL_RED, 6, 290, 228, LV_TEXT_ALIGN_CENTER);
#else
        label(s_content, buf, DC_FONT_CJK, COL_RED, 6, 290, 228, LV_TEXT_ALIGN_CENTER);
#endif
        requeue_current();
        s_q_pos++;   // 按确定时直接画下一题(重排的已在队列里)
    }

    if (++s_since_flush >= FLUSH_EVERY_N_ANSWERS) dc_ui_flush();
}

// --- 按键 ------------------------------------------------------------------
// 上/下用 PRESS(按下即动,手感跟手),确定用 CLICK,长按确定返回/息屏。
// 三键共用一个 ADC 脚,硬件上无法组合键,所有操作都是单键。

static void move_sel(int delta, int n) {
    s_sel = (s_sel + delta + n) % n;
    refresh_rows(n);
}

dc_ui_action_t dc_ui_key(bsp_btn_t btn, bsp_btn_ev_t ev) {
    if (s_busy || s_page == PAGE_ERROR) return DC_UI_NONE;

    if (ev == BSP_BTN_LONG && btn == BSP_BTN_OK) {
        if (s_page == PAGE_HOME) return DC_UI_WANT_SLEEP;
        dc_ui_flush();
        s_resumed = s_q_pos < s_q_len;
        show_home();
        return DC_UI_NONE;
    }

    int n = (s_page == PAGE_QUIZ || s_page == PAGE_HOME) ? 4 : (s_page == PAGE_WRONG ? 2 : 3);
    if (ev == BSP_BTN_PRESS && btn == BSP_BTN_UP && !s_wait_continue &&
        s_page != PAGE_DONE) { move_sel(-1, n); return DC_UI_NONE; }
    if (ev == BSP_BTN_PRESS && btn == BSP_BTN_DOWN && !s_wait_continue &&
        s_page != PAGE_DONE) { move_sel(+1, n); return DC_UI_NONE; }
    if (!(ev == BSP_BTN_CLICK && btn == BSP_BTN_OK)) return DC_UI_NONE;

    switch (s_page) {
    case PAGE_HOME:
        if (s_sel == 0) {
            if (switch_session(false)) start_session();
        } else if (s_sel == 1) {
            show_wrong();
        } else if (s_sel == 2) {
            int nbooks = (int)vocab_book_count;
            if (nbooks > 1) {
                dc_ui_flush();                    // 先存旧书再换
                s_q_len = s_q_pos = 0;
                s_resumed = false;
                memset(&s_sessions, 0, sizeof(s_sessions)); s_wrong_mode = false;
                if (!load_book((s_meta.book + 1) % nbooks)) load_book(0);
                dc_store_save_meta(&s_meta);
            }
            show_home();
            s_sel = 2; refresh_rows(4);
        } else {
            s_sel = 0;
            show_settings();
        }
        break;
    case PAGE_WRONG:
        if (s_sel == 0) {
            if (switch_session(true)) start_session();
        } else show_home();
        break;
    case PAGE_SETTINGS:
        if (s_sel == 0) {
            static const uint8_t steps[] = {5, 10, 15, 20, 30, 50};
            int i = 0;
            while (i < 6 && steps[i] != s_meta.new_per_day) i++;
            s_meta.new_per_day = steps[(i + 1) % 6];
            dc_store_save_meta(&s_meta);
            show_settings();
        } else if (s_sel == 1) {
            s_meta.day_index++;
            int64_t now = (int64_t)time(NULL);
            s_meta.day_anchor = now > 0 ? now : 1;   // 手动推进同时重新锚定
            s_clock_uncertain = false;
            catch_up_book();                          // 推进状态+清今日新词
            dc_store_save_meta(&s_meta);
            show_settings();
            s_sel = 1; refresh_rows(3);
        } else {
            show_home();
        }
        break;
    case PAGE_QUIZ:
        if (s_wait_continue) show_question(true);
        else answer_current();
        break;
    case PAGE_DONE:
        show_home();
        break;
    default:
        break;
    }
    return DC_UI_NONE;
}

bool dc_ui_init(void) {
    s_rng = esp_random();
    dc_store_load_meta(&s_meta);
    check_new_day();
    if (!load_book(s_meta.book)) {
        s_page = PAGE_ERROR;
        lv_obj_t *c = new_page();
        label(c, DC_TEXT("词库不可用", "Vocabulary unavailable"), DC_FONT_UI, COL_RED, 10, 130, 220, LV_TEXT_ALIGN_CENTER);
        label(c, DC_TEXT("检查 vocab_data.c 是否已加入工程", "Check the vocabulary data"), DC_FONT_UI, COL_MUTED,
              10, 164, 220, LV_TEXT_ALIGN_CENTER);
        return false;
    }
    ESP_LOGI(TAG, DC_TEXT("词书 %s 共 %d 词,第 %d 天,游标 %d", "Book %s, %d words, day %d, cursor %d"),
             book_title(s_meta.book), s_count,
             (int)s_meta.day_index, s_meta.cursor[s_meta.book]);
    bool restored_bundle = dc_store_resume(&s_sessions, sizeof(s_sessions), s_meta.book, s_count)
        && s_sessions.magic == SESSION_BUNDLE_MAGIC && s_sessions.active < 2;
    if (restored_bundle) {
        s_wrong_mode = s_sessions.active != 0;
        s_saved = s_sessions.rounds[s_sessions.active];
    } else {
        memset(&s_sessions, 0, sizeof(s_sessions));
        memset(&s_saved, 0, sizeof(s_saved));
        dc_store_resume(&s_saved, sizeof(s_saved), s_meta.book, s_count);
        s_wrong_mode = false;
    }
    s_resumed = restore_session(&s_saved);
    if (s_resumed) ESP_LOGI(TAG, "Resumed session mode=%d position=%d/%d answered=%d", s_wrong_mode, s_q_pos, s_q_len, s_sess_answered);
    // Recover identifiable pending mistakes from older saved queues.
    if (!restored_bundle) for (int i = 0; i < s_q_len; i++)
        if (s_queue[i].wrongs && !s_wrong[s_queue[i].idx]) s_wrong[s_queue[i].idx] = dc_state_make(1, 0);
    bool split_round = !restored_bundle && s_q_len > SESSION_WORD_LIMIT;
    if (split_round) {
        // Answers are already persisted in word states/meta. Keep the next
        // pending words; omitted unseen/due words remain eligible next round.
        int remaining = s_q_len - s_q_pos;
        if (remaining > SESSION_WORD_LIMIT) remaining = SESSION_WORD_LIMIT;
        memmove(s_queue, s_queue + s_q_pos, remaining * sizeof(s_queue[0]));
        s_q_len = remaining; s_q_pos = 0;
        s_sess_answered = s_sess_correct = s_sess_new = 0;
        ESP_LOGI(TAG, "Split pending round: next=%d, learning progress retained", remaining);
    }
    s_ready = true;
    if (split_round || !restored_bundle) dc_ui_flush();
    show_home();
    return true;
}

void dc_ui_time_update(void) {
    if (!s_ready || !dc_clock_is_valid()) return;
    bool first_sync = !dc_store_calendar_ready();
    bool was_uncertain = s_clock_uncertain;
    int old_day = s_meta.day_index;
    if (first_sync) {
        int64_t now = time(NULL);
        s_meta.day_anchor = ((now + 28800) / 86400) * 86400 - 28800;
        if (!dc_ui_flush() || dc_store_calendar_enable() != ESP_OK) return;
    }
    s_clock_uncertain = false;
    check_new_day();
    if (s_meta.day_index != old_day) {
        catch_up_book();
        dc_ui_flush();
    }
    if ((first_sync || was_uncertain || s_meta.day_index != old_day) && s_page == PAGE_HOME) show_home();
    if (s_meta.day_index != old_day && s_page == PAGE_WRONG) show_wrong();
    refresh_home_clock();
}
