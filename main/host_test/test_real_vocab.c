// 用真词库验证出题:两本书每个词都出一次四选一,查唯一正确答案。
// gcc test_real_vocab.c ../dc_logic.c ../../data/vocab_data.c -I../../data
#include "../dc_logic.h"
#include "vocab.h"

#include <stdio.h>
#include <string.h>

static const vocab_book_t *s_book;
static bool text_cb(void *ctx, int i, char *w, size_t wc, char *m, size_t mc) {
    (void)ctx;
    vocab_entry_t e;
    if (!vocab_get(s_book, (uint32_t)i, &e)) return false;
    snprintf(w, wc, "%s", e.word);
    snprintf(m, mc, "%s", e.meaning);
    return w[0] && m[0];
}

int main(void) {
    int failures = 0, long_meaning = 0, max_word = 0;
    uint32_t rng = 20261221u;
    for (uint32_t b = 0; b < vocab_book_count; b++) {
        s_book = &vocab_books[b];
        for (uint32_t i = 0; i < s_book->count; i++) {
            vocab_entry_t e;
            vocab_get(s_book, i, &e);
            if ((int)strlen(e.word) > max_word) max_word = (int)strlen(e.word);
            if (strlen(e.meaning) >= DC_MEANING_BUF) long_meaning++;
            int idx[4], pos = -1;
            if (!dc_make_choices((int)s_book->count, (int)i, text_cb, NULL,
                                 &rng, idx, &pos)) {
                printf("FAIL 出题 %s #%u %s\n", s_book->name, i, e.word);
                failures++;
                continue;
            }
            if (idx[pos] != (int)i) failures++;
            const char *ms[4];
            for (int k = 0; k < 4; k++) {
                vocab_entry_t o = {0};
                vocab_get(s_book, (uint32_t)idx[k], &o);
                ms[k] = o.meaning;
            }
            for (int x = 0; x < 4; x++)
                for (int y = x + 1; y < 4; y++)
                    if (strcmp(ms[x], ms[y]) == 0 || idx[x] == idx[y]) {
                        printf("FAIL 选项撞车 %s: %s | %s\n", e.word, ms[x], ms[y]);
                        failures++;
                    }
        }
        printf("%s: %u 词全部出题完毕\n", s_book->name, s_book->count);
    }
    printf("最长单词 %d 字符, 释义超缓冲 %d 条\n", max_word, long_meaning);
    if (failures) { printf("%d FAILURES\n", failures); return 1; }
    printf("ALL PASS (real vocab choices)\n");
    return 0;
}
