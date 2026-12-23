// dc_logic.c —— 见 dc_logic.h。纯 C,无平台依赖。
#include "dc_logic.h"

#include <string.h>

// box:        0  1  2  3  4   5   6
const int8_t DC_INTERVAL_DAYS[DC_BOX_MAX + 1] = {0, 1, 2, 4, 7, 15, 30};

uint8_t dc_apply_answer(uint8_t state, bool correct, bool wrong_earlier_today) {
    if (!correct) return dc_state_make(1, 0);
    if (wrong_earlier_today) return dc_state_make(1, DC_INTERVAL_DAYS[1]);
    int box = dc_state_box(state) + 1;
    if (box > DC_BOX_MAX) box = DC_BOX_MAX;
    if (box < 1) box = 1;
    return dc_state_make(box, DC_INTERVAL_DAYS[box]);
}

void dc_advance_days(uint8_t *states, int count, int days) {
    if (!states || days <= 0) return;
    for (int i = 0; i < count; i++) {
        if (!dc_state_seen(states[i])) continue;
        int left = dc_state_days_left(states[i]) - days;
        states[i] = dc_state_make(dc_state_box(states[i]), left < 0 ? 0 : left);
    }
}

dc_stats_t dc_count_stats(const uint8_t *states, int count) {
    dc_stats_t st = {0, 0, 0};
    for (int i = 0; i < count; i++) {
        if (!dc_state_seen(states[i])) continue;
        st.learned++;
        if (dc_state_days_left(states[i]) == 0) st.due++;
        if (dc_state_box(states[i]) >= 5) st.mastered++;
    }
    return st;
}

int dc_days_elapsed(int64_t anchor_sec, int64_t now_sec) {
    // 锚点还没建立(首次开机)由调用方处理;这里把不可信的时钟一律打回 -1。
    // 系统时间在没校时从 0 附近起跳,断电/重刷后会比锚点小很多。
    if (anchor_sec <= 0 || now_sec <= 0) return -1;
    if (now_sec < anchor_sec) return -1;
    int64_t days = (now_sec - anchor_sec) / 86400;
    if (days > 3650) return -1;  // 十年以上多半是时钟被谁改过,不猜
    return (int)days;
}

int dc_calendar_days(int64_t anchor, int64_t now) {
    if (anchor < 1577836800 || now < anchor) return -1;
    int64_t days = (now + 28800) / 86400 - (anchor + 28800) / 86400;
    return days <= 3650 ? (int)days : -1;
}

uint32_t dc_rng_next(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

int dc_rng_below(uint32_t *state, int n) {
    if (n <= 0) return 0;
    return (int)(dc_rng_next(state) % (uint32_t)n);
}

// The source books are ordered by frequency. Mix three relative frequency bands.
static int mixed_new_word(const uint8_t *states, int count, int cursor,
                          const uint16_t *selected, int selected_count,
                          int preferred, uint32_t *rng) {
    for (int offset = 0; offset < 3; offset++) {
        int band = (preferred + offset) % 3;
        int lo = band * count / 3;
        int hi = (band + 1) * count / 3;
        if (lo < cursor) lo = cursor;
        int chosen = -1, eligible = 0;
        for (int i = lo; i < hi; i++) {
            if (dc_state_seen(states[i])) continue;
            bool duplicate = false;
            for (int j = 0; j < selected_count; j++)
                if (selected[j] == i) { duplicate = true; break; }
            if (duplicate) continue;
            if (dc_rng_below(rng, ++eligible) == 0) chosen = i;
        }
        if (chosen >= 0) return chosen;
    }
    return -1;
}

int dc_build_queue(const uint8_t *states, int count, int cursor,
                   int new_quota, int due_limit,
                   uint16_t *out, int out_cap, uint32_t *rng) {
    if (!states || !out || out_cap <= 0 || count <= 0) return 0;
    if (cursor < 0) cursor = 0;
    if (cursor > count) cursor = count;
    if (new_quota < 0) new_quota = 0;
    if (due_limit < 0) due_limit = 0;
    if (due_limit > out_cap) due_limit = out_cap;

    // 到期词蓄水池抽样:直接抽进 out 的后段?不 —— 用栈上固定上限太浪费,
    // 调用方的 out 本来就是这一轮的队列,先把到期词抽到 out 头部,
    // 再原地与新词交错需要第二块缓冲。这里选简单做法:到期词抽到 out,
    // 交错时从尾部往前写不安全,所以限制 due_limit 并用一个小静态上限。
    // 实际调用 due_limit<=80、out_cap<=160;超出部分按上限截断。
    enum { DUE_MAX = 128 };
    if (due_limit > DUE_MAX) due_limit = DUE_MAX;
    uint16_t due[DUE_MAX];
    int n_due = 0;
    int seen_due = 0;
    for (int i = 0; i < count && due_limit > 0; i++) {
        if (!dc_state_due(states[i])) continue;
        seen_due++;
        if (n_due < due_limit) {
            due[n_due++] = (uint16_t)i;
        } else {
            int j = dc_rng_below(rng, seen_due);
            if (j < due_limit) due[j] = (uint16_t)i;
        }
    }
    // 蓄水池内部顺序仍带词书顺序的影子,洗一下。
    for (int i = n_due - 1; i > 0; i--) {
        int j = dc_rng_below(rng, i + 1);
        uint16_t t = due[i]; due[i] = due[j]; due[j] = t;
    }

    int n_new = 0;
    for (int i = cursor; i < count; i++) if (!dc_state_seen(states[i])) n_new++;
    if (n_new > new_quota) n_new = new_quota;

    int n = 0, di = 0, ni = 0;
    while (n < out_cap && (di < n_due || ni < n_new)) {
        for (int k = 0; k < 2 && di < n_due && n < out_cap; k++)
            out[n++] = due[di++];
        if (ni < n_new && n < out_cap) {
            static const uint8_t bands[10] = {0, 1, 2, 1, 0, 2, 1, 0, 2, 1};
            int picked = mixed_new_word(states, count, cursor, out, n, bands[ni % 10], rng);
            if (picked < 0) ni = n_new;
            else { out[n++] = (uint16_t)picked; ni++; }
        }
        // 复习用完后上面 for 不再产出,循环靠新词推进;反之亦然。
        if (di >= n_due && ni >= n_new) break;
    }
    return n;
}

// --- 干扰项 ---------------------------------------------------------------

static int common_prefix(const char *a, const char *b) {
    int n = 0;
    while (a[n] && b[n] && a[n] == b[n]) n++;
    return n;
}

// 编辑距离,超过 limit 就提前返回 limit+1(只关心"太像没有")。
static int edit_distance_capped(const char *a, const char *b, int limit) {
    int la = (int)strlen(a), lb = (int)strlen(b);
    if (la - lb > limit || lb - la > limit) return limit + 1;
    if (la > 31 || lb > 31) return limit + 1;
    int prev[32], cur[32];
    for (int j = 0; j <= lb; j++) prev[j] = j;
    for (int i = 1; i <= la; i++) {
        cur[0] = i;
        int row_min = cur[0];
        for (int j = 1; j <= lb; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = prev[j] + 1;
            if (cur[j - 1] + 1 < v) v = cur[j - 1] + 1;
            if (prev[j - 1] + cost < v) v = prev[j - 1] + cost;
            cur[j] = v;
            if (v < row_min) row_min = v;
        }
        if (row_min > limit) return limit + 1;
        memcpy(prev, cur, sizeof(int) * (size_t)(lb + 1));
    }
    return prev[lb];
}

// 释义"撞车":相同,或一个包含另一个(如 "放弃" 与 "放弃;抛弃")。
// 这种选项同屏会让题目没有唯一正确答案,任何阶段都拒绝。
static bool meaning_clash(const char *a, const char *b) {
    if (!a[0] || !b[0]) return true;
    if (strcmp(a, b) == 0) return true;
    return strstr(a, b) != NULL || strstr(b, a) != NULL;
}

bool dc_make_choices(int count, int answer, dc_text_cb_t text, void *ctx,
                     uint32_t *rng, int out_idx[4], int *correct_pos) {
    if (count < 4 || answer < 0 || answer >= count || !text) return false;

    char ans_word[DC_WORD_BUF], ans_meaning[DC_MEANING_BUF];
    if (!text(ctx, answer, ans_word, sizeof ans_word,
              ans_meaning, sizeof ans_meaning))
        return false;

    int picked[3];
    char picked_meaning[3][DC_MEANING_BUF];
    int n = 0;

    // phase 0 邻近段严格(词书按词频排,±600 内难度/长度接近,选项
    // 不会一眼假),1 全书严格,2 只守硬性规则,3 顺序扫描兜底(仍守
    // 硬性规则;连这都凑不齐是数据问题,4 才允许释义子串)。
    for (int phase = 0; phase < 5 && n < 3; phase++) {
        int tries = (phase < 3) ? 240 : count;
        for (int t = 0; t < tries && n < 3; t++) {
            int idx;
            if (phase == 0) {
                int lo = answer - 600 < 0 ? 0 : answer - 600;
                int hi = answer + 600 > count ? count : answer + 600;
                idx = lo + dc_rng_below(rng, hi - lo);
            } else if (phase < 3) {
                idx = dc_rng_below(rng, count);
            } else {
                idx = t;
            }
            if (idx == answer) continue;
            bool dup = false;
            for (int i = 0; i < n; i++) if (picked[i] == idx) dup = true;
            if (dup) continue;

            char w[DC_WORD_BUF], m[DC_MEANING_BUF];
            if (!text(ctx, idx, w, sizeof w, m, sizeof m)) continue;
            if (phase < 4) {
                if (meaning_clash(m, ans_meaning)) continue;
                bool clash = false;
                for (int i = 0; i < n; i++)
                    if (meaning_clash(m, picked_meaning[i])) clash = true;
                if (clash) continue;
            } else if (strcmp(m, ans_meaning) == 0) {
                continue;  // 最后一道:至少不能和正确答案一模一样
            }
            if (phase < 2) {
                if (common_prefix(w, ans_word) >= 5) continue;
                if (edit_distance_capped(w, ans_word, 2) <= 2) continue;
                // 释义头两个汉字(UTF-8 常见 3 字节/字)相同,多半近义。
                if (strlen(m) >= 6 && strlen(ans_meaning) >= 6 &&
                    memcmp(m, ans_meaning, 6) == 0)
                    continue;
            }
            picked[n] = idx;
            // m 保证 NUL 结尾(回调契约),按缓冲区上限拷贝。
            size_t len = strlen(m);
            if (len >= DC_MEANING_BUF) len = DC_MEANING_BUF - 1;
            memcpy(picked_meaning[n], m, len);
            picked_meaning[n][len] = '\0';
            n++;
        }
    }
    if (n < 3) return false;

    out_idx[0] = answer;
    out_idx[1] = picked[0];
    out_idx[2] = picked[1];
    out_idx[3] = picked[2];
    for (int i = 3; i > 0; i--) {
        int j = dc_rng_below(rng, i + 1);
        int t = out_idx[i]; out_idx[i] = out_idx[j]; out_idx[j] = t;
    }
    for (int i = 0; i < 4; i++)
        if (out_idx[i] == answer) *correct_pos = i;
    return true;
}
