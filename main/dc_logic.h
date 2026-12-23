// dc_logic.h —— 单词机纯逻辑层:Leitner / 抽题 / 干扰项 / 天数。
// 不依赖 ESP-IDF、LVGL、词库实现,可在主机上用 gcc 直接测(见 host_test/)。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---------------------------------------------------------------------------
// 每词状态:1 字节
//   bits 7..5 : box。0 = 没学过,1..6 = Leitner 盒子(7 保留)
//   bits 4..0 : days_left,距下次复习还有几天,0 = 今天到期,上限 31
// 为什么存"还剩几天"而不是到期日期:不需要真实日期/时钟,推进一天就全体 -1
// (钳到 0);设备放一个月没开,过期的词也只是"今天到期",不会溢出、不会丢。
// 代价是推进天数时要重写已学词所在的块 —— 一天最多一次,可接受。
// ---------------------------------------------------------------------------
#define DC_BOX_MAX 6
#define DC_DAYS_LEFT_MAX 31

static inline int dc_state_box(uint8_t s) { return (s >> 5) & 0x7; }
static inline int dc_state_days_left(uint8_t s) { return s & 0x1F; }
static inline uint8_t dc_state_make(int box, int days_left) {
    if (box < 0) box = 0;
    if (box > 7) box = 7;
    if (days_left < 0) days_left = 0;
    if (days_left > DC_DAYS_LEFT_MAX) days_left = DC_DAYS_LEFT_MAX;
    return (uint8_t)((box << 5) | days_left);
}
static inline bool dc_state_seen(uint8_t s) { return dc_state_box(s) > 0; }
static inline bool dc_state_due(uint8_t s) {
    return dc_state_seen(s) && dc_state_days_left(s) == 0;
}

// box 1..6 答对后距下次复习的天数(box 0 不用)。
extern const int8_t DC_INTERVAL_DAYS[DC_BOX_MAX + 1];

// 答一题后更新状态。
//   correct            这次选对了
//   wrong_earlier_today 本轮里这个词之前答错过(重排回来的)
// 规则:答错 -> 掉回 box 1、今天仍到期(本轮会重排);
//       首次答对 -> box +1(新词进 box 1),按新 box 的间隔排期;
//       答错后本轮改对 -> 只进 box 1、明天再见,不许靠刚看过答案跳级。
uint8_t dc_apply_answer(uint8_t state, bool correct, bool wrong_earlier_today);

// 推进 days 天:所有已学词 days_left -= days,钳到 0。days <= 0 时什么都不做。
void dc_advance_days(uint8_t *states, int count, int days);

typedef struct {
    int learned;   // 已学(box > 0)
    int due;       // 今天到期
    int mastered;  // box >= 5
} dc_stats_t;
dc_stats_t dc_count_stats(const uint8_t *states, int count);

// ---------------------------------------------------------------------------
// 天数判定(纯函数,时钟由调用方给)
// anchor_sec:上次"学习日"起点的系统时间(秒)。now_sec:当前系统时间。
// 返回应推进的整天数(>=0);时钟明显不可信(回拨/归零,如电池耗尽或重刷)
// 时返回 -1,调用方应保持原样、等用户在设置里手动推进,绝不猜。
// ---------------------------------------------------------------------------
int dc_days_elapsed(int64_t anchor_sec, int64_t now_sec);

// ---------------------------------------------------------------------------
// 随机数:xorshift32。设备上用 esp_random() 播种,测试里给固定种子可复现。
// ---------------------------------------------------------------------------
uint32_t dc_rng_next(uint32_t *state);
int dc_rng_below(uint32_t *state, int n);  // [0, n);n <= 0 返回 0

// ---------------------------------------------------------------------------
// 一轮题目队列
//   到期复习(随机抽,最多 due_limit 个)与新词(从 cursor 起按词书顺序,
//   最多 new_quota 个)按 2 复习 : 1 新词交错;哪边先用完另一边补齐。
//   到期词用蓄水池抽样,到期几千个也不需要大数组。
// 返回写入 out 的题数(<= out_cap)。词数须 < 65536。
// ---------------------------------------------------------------------------
int dc_build_queue(const uint8_t *states, int count, int cursor,
                   int new_quota, int due_limit,
                   uint16_t *out, int out_cap, uint32_t *rng);

// ---------------------------------------------------------------------------
// 四选一干扰项
// 文本通过回调"拷贝"出来(不是借指针),所以词库实现就算内部复用静态
// 缓冲区(压缩词库解压那种)也不会让这里读到被覆盖的字符串。
// ---------------------------------------------------------------------------
#define DC_WORD_BUF 48
#define DC_MEANING_BUF 128
typedef bool (*dc_text_cb_t)(void *ctx, int index,
                             char *word, size_t word_cap,
                             char *meaning, size_t meaning_cap);

// 为 answer 生成 4 个选项下标(已洗牌),*correct_pos 是正确答案位置。
// 干扰项同词书随机抽,并尽量避开:
//   释义相同 / 释义互为子串(硬性,任何阶段都不放行);
//   拼写太像(公共前缀 >=5 或编辑距离 <=2)、释义开头两字相同(严格阶段)。
// 抽不够时逐步放宽,最后顺序扫描兜底。词书 < 4 词返回 false。
bool dc_make_choices(int count, int answer, dc_text_cb_t text, void *ctx,
                     uint32_t *rng, int out_idx[4], int *correct_pos);

int dc_calendar_days(int64_t anchor, int64_t now);
