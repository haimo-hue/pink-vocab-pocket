// 主机测试:只测我们自己的 dc_logic.c。gcc test_dc_logic.c ../dc_logic.c
#include "../dc_logic.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(cond, ...) do { \
    if (!(cond)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); \
                   printf(__VA_ARGS__); printf("\n"); } \
} while (0)

// --- 假词书:含故意埋的坑(同释义、释义子串、拼写近、近义开头) ---
static const char *WORDS[] = {
    "abandon", "abandons", "abandoned", "ability", "absorb", "abstract",
    "academic", "accept", "access", "accident", "achieve", "acquire",
    "adapt", "adequate", "adjust", "admit", "adopt", "advance",
    "affect", "afford", "agenda", "agent", "agriculture", "aid",
    "allocate", "allow", "alter", "alternative", "amazing", "amount",
    "analysis", "ancient", "annual", "anticipate", "anxiety", "apparent",
    "appeal", "apply", "appoint", "approach", "appropriate", "approve",
    "architect", "argue", "arise", "arrange", "arrest", "article",
};
static const char *MEANINGS[] = {
    "放弃", "放弃;抛弃", "被抛弃的", "能力", "吸收", "抽象的",
    "学术的", "接受", "入口", "事故", "实现", "获得",
    "适应", "足够的", "调整", "承认", "采用", "前进",
    "影响", "负担得起", "议程", "代理人", "农业", "援助",
    "分配", "允许", "改变", "替代方案", "惊人的", "数量",
    "分析", "古老的", "每年的", "预料", "焦虑", "明显的",
    "呼吁", "申请", "任命", "方法", "合适的", "批准",
    "建筑师", "争论", "出现", "安排", "逮捕", "文章",
};
#define NWORDS (int)(sizeof(WORDS) / sizeof(WORDS[0]))

static bool fake_text(void *ctx, int i, char *w, size_t wc, char *m, size_t mc) {
    (void)ctx;
    if (i < 0 || i >= NWORDS) return false;
    snprintf(w, wc, "%s", WORDS[i]);
    snprintf(m, mc, "%s", MEANINGS[i]);
    return true;
}

static void test_leitner(void) {
    uint8_t s = 0;
    s = dc_apply_answer(s, true, false);
    CHECK(dc_state_box(s) == 1 && dc_state_days_left(s) == 1, "新词答对进 box1/1天");
    const int expect_box[] = {2, 3, 4, 5, 6, 6};
    const int expect_days[] = {2, 4, 7, 15, 30, 30};
    for (int i = 0; i < 6; i++) {
        s = dc_apply_answer(s, true, false);
        CHECK(dc_state_box(s) == expect_box[i] &&
              dc_state_days_left(s) == expect_days[i],
              "连对第%d步 box=%d days=%d", i, dc_state_box(s), dc_state_days_left(s));
    }
    s = dc_apply_answer(s, false, false);
    CHECK(dc_state_box(s) == 1 && dc_state_days_left(s) == 0, "答错掉回 box1 且今天到期");
    s = dc_apply_answer(s, true, true);
    CHECK(dc_state_box(s) == 1 && dc_state_days_left(s) == 1, "本轮改对不跳级");
    CHECK(dc_state_box(dc_apply_answer(0, false, false)) == 1, "新词答错也算学过");
}

static void test_days(void) {
    uint8_t st[4] = {0, dc_state_make(2, 2), dc_state_make(6, 30), dc_state_make(1, 0)};
    dc_advance_days(st, 4, 5);
    CHECK(st[0] == 0, "没学过的不动");
    CHECK(dc_state_days_left(st[1]) == 0 && dc_state_box(st[1]) == 2, "过期钳到0不掉盒");
    CHECK(dc_state_days_left(st[2]) == 25, "30-5=25");
    CHECK(dc_state_days_left(st[3]) == 0, "已到期保持0");
    dc_advance_days(st, 4, 1000);
    CHECK(dc_state_days_left(st[2]) == 0, "放三年也只是今天到期");

    CHECK(dc_days_elapsed(100000, 100000 + 86399) == 0, "不足24h不推进");
    CHECK(dc_days_elapsed(100000, 100000 + 86400) == 1, "整1天");
    CHECK(dc_days_elapsed(100000, 100000 + 86400 * 9 + 5) == 9, "9天");
    CHECK(dc_days_elapsed(100000, 50) == -1, "时钟归零不可信");
    CHECK(dc_days_elapsed(0, 100000) == -1, "无锚点不可信");
    CHECK(dc_days_elapsed(100000, 100000 + 86400LL * 4000) == -1, "离谱跳变不可信");
}

static void test_queue(void) {
    static uint8_t st[10000];
    memset(st, 0, sizeof st);
    for (int i = 0; i < 500; i++) st[i] = dc_state_make(2, 0);      // 到期500
    for (int i = 500; i < 600; i++) st[i] = dc_state_make(3, 4);    // 没到期
    uint32_t rng = 42;
    uint16_t q[160];
    int n = dc_build_queue(st, 10000, 600, 20, 80, q, 160, &rng);
    CHECK(n == 100, "80复习+20新词=%d", n);
    int n_new = 0, seen[10000] = {0};
    int bands[3] = {0};
    for (int i = 0; i < n; i++) {
        CHECK(!seen[q[i]], "队列不重复 %d", q[i]);
        seen[q[i]] = 1;
        if (q[i] >= 600) {
            n_new++;
            bands[q[i] < 3333 ? 0 : q[i] < 6666 ? 1 : 2]++;
            CHECK(!dc_state_seen(st[q[i]]), "新词必须尚未学过");
        } else {
            CHECK(q[i] < 500, "复习只抽到期词,抽到了 %d", q[i]);
        }
    }
    CHECK(n_new == 20, "新词配额 %d", n_new);
    CHECK(bands[0] == 6 && bands[1] == 8 && bands[2] == 6, "混合比例6/8/6: %d/%d/%d", bands[0], bands[1], bands[2]);
    CHECK(q[2] >= 600, "2复习:1新词交错");

    // A backlog of 80 due words plus 20 new words must fit one 20-word round.
    n = dc_build_queue(st, 1000, 600, 20, 80, q, 20, &rng);
    CHECK(n == 20, "mixed round capped at 20");
    int reviews = 0, fresh = 0;
    for (int i = 0; i < n; i++) {
        if (dc_state_seen(st[q[i]])) reviews++; else fresh++;
        for (int j = 0; j < i; j++) CHECK(q[j] != q[i], "round has no duplicates");
    }
    CHECK(reviews > 0 && fresh > 0, "review and new words both included");
    // 没有复习 / 词书学完 / 配额为0
    memset(st, 0, sizeof st);
    CHECK(dc_build_queue(st, 100, 0, 10, 80, q, 160, &rng) == 10, "纯新词");
    for (int i = 0; i < 100; i++) st[i] = dc_state_make(6, 30);
    CHECK(dc_build_queue(st, 100, 100, 20, 80, q, 160, &rng) == 0, "学完且没到期=空");
    CHECK(dc_build_queue(st, 100, 0, 0, 0, q, 160, &rng) == 0, "配额0=空");
    memset(st, 0, sizeof st);
    for (int i = 0; i < 80; i++) st[i] = dc_state_make(2, 3);
    n = dc_build_queue(st, 100, 0, 20, 0, q, 160, &rng);
    CHECK(n == 20, "耗尽词频段自动补足");
    for (int i = 0; i < n; i++) CHECK(q[i] >= 80, "不重复学已学词");
    // 新词不够时不越界
    memset(st, 0, sizeof st);
    CHECK(dc_build_queue(st, 100, 95, 50, 80, q, 160, &rng) == 5, "只剩5个新词");
}

static void test_choices(void) {
    uint32_t rng = 12345;
    int pos_count[4] = {0, 0, 0, 0};
    for (int round = 0; round < 3000; round++) {
        int answer = round % NWORDS;
        int idx[4], pos = -1;
        CHECK(dc_make_choices(NWORDS, answer, fake_text, NULL, &rng, idx, &pos),
              "出题失败 answer=%d", answer);
        if (failures > 5) return;
        CHECK(pos >= 0 && idx[pos] == answer, "正确答案位置对");
        pos_count[pos]++;
        for (int i = 0; i < 4; i++)
            for (int j = i + 1; j < 4; j++) {
                CHECK(idx[i] != idx[j], "选项不重复");
                CHECK(strcmp(MEANINGS[idx[i]], MEANINGS[idx[j]]) != 0, "释义不重复");
                CHECK(strstr(MEANINGS[idx[i]], MEANINGS[idx[j]]) == NULL &&
                      strstr(MEANINGS[idx[j]], MEANINGS[idx[i]]) == NULL,
                      "释义不互为子串: %s / %s", MEANINGS[idx[i]], MEANINGS[idx[j]]);
            }
        // abandon 的坑:abandons(释义子串+拼写近)绝不能同屏
        if (answer == 0)
            for (int i = 0; i < 4; i++)
                CHECK(idx[i] != 1, "abandons 不能做 abandon 的干扰项");
    }
    for (int i = 0; i < 4; i++)
        CHECK(pos_count[i] > 500, "答案位置大致均匀 pos%d=%d", i, pos_count[i]);
    int idx[4], pos;
    CHECK(!dc_make_choices(3, 0, fake_text, NULL, &rng, idx, &pos), "词书太小拒绝");
}

static void test_stats_and_size(void) {
    uint8_t st[5] = {0, dc_state_make(1, 0), dc_state_make(5, 0),
                     dc_state_make(6, 30), dc_state_make(2, 2)};
    dc_stats_t s = dc_count_stats(st, 5);
    CHECK(s.learned == 4 && s.due == 2 && s.mastered == 2, "统计 %d/%d/%d",
          s.learned, s.due, s.mastered);
    CHECK(sizeof(uint8_t) == 1, "每词1字节");
}

int main(void) {
    test_leitner();
    uint8_t mistake=dc_apply_answer(0,false,false);
    CHECK(dc_state_due(mistake), "wrong answer due immediately");
    mistake=dc_apply_answer(mistake,true,true);
    CHECK(dc_state_box(mistake)==1 && dc_state_days_left(mistake)==1,"same-round retry does not skip stage");
    for (int stage=2;stage<=6;stage++) {
        dc_advance_days(&mistake,1,DC_INTERVAL_DAYS[stage-1]);
        CHECK(dc_state_due(mistake),"wrong-word schedule reaches due day");
        mistake=dc_apply_answer(mistake,true,false);
        CHECK(dc_state_box(mistake)==stage && dc_state_days_left(mistake)==DC_INTERVAL_DAYS[stage],"successful scheduled review advances one interval");
    }
    mistake=dc_apply_answer(mistake,false,false);
    CHECK(dc_state_box(mistake)==1 && dc_state_due(mistake),"later failure restarts schedule");
    test_days();
    CHECK(dc_calendar_days(1735747200, 1735747201) == 0, "same day");
    CHECK(dc_calendar_days(1735747200, 1735833599) == 0, "before Beijing midnight");
    CHECK(dc_calendar_days(1735747200, 1735833600) == 1, "Beijing midnight");
    CHECK(dc_calendar_days(1735747200, 12) == -1, "power loss clock invalid");
    CHECK(dc_calendar_days(1735747200, 1735747199) == -1, "backwards clock");
    test_queue();
    test_choices();
    test_stats_and_size();
    if (failures) { printf("%d FAILURES\n", failures); return 1; }
    printf("ALL PASS (leitner/days/queue/choices x3000/stats)\n");
    return 0;
}
