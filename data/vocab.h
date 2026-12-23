/* Vocabulary data API - see data/FORMAT.md.
 * All data is const (flash / .rodata); nothing is copied to RAM.
 * Record layout in each book blob:
 *   u8 unit, u8 lesson_lo, u8 lesson_hi, word\0, phonetic\0, meaning\0  (UTF-8)
 * offsets[i] is the byte offset of record i, so access is O(1). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;          /* UTF-8 display name */
    uint32_t count;            /* number of entries */
    const uint32_t *offsets;   /* count entries */
    const uint8_t *blob;
    uint32_t blob_size;
} vocab_book_t;

typedef struct {
    const char *word;          /* points into flash, NUL terminated */
    const char *phonetic;      /* may be ""; no slashes, add / / in UI */
    const char *meaning;       /* short Chinese gloss, quiz-option length */
    uint8_t unit;              /* IELTS: 0. Book 2: book/level 1..4 */
    uint16_t lesson;           /* IELTS/placeholder: 20-word group; NCE: lesson */
} vocab_entry_t;

extern const vocab_book_t vocab_books[];
extern const uint32_t vocab_book_count;

#define VOCAB_BOOK_IELTS 0
#define VOCAB_BOOK_2     1
/* 1 = book 2 is the frequency stand-in; do NOT label it as New Concept in UI */
#define VOCAB_BOOK2_IS_PLACEHOLDER 1

static inline bool vocab_get(const vocab_book_t *b, uint32_t i, vocab_entry_t *out)
{
    if (!b || !out || i >= b->count) return false;
    const uint8_t *p = b->blob + b->offsets[i];
    out->unit = p[0];
    out->lesson = (uint16_t)(p[1] | (p[2] << 8));
    out->word = (const char *)p + 3;
    out->phonetic = out->word + strlen(out->word) + 1;
    out->meaning = out->phonetic + strlen(out->phonetic) + 1;
    return true;
}

#ifdef __cplusplus
}
#endif
