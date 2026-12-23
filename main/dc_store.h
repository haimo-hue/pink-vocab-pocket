// dc_store.h —— 进度持久化(NVS)。
//
// 存储设计(账算在 README-代码说明.md):
//   每词 1 字节(见 dc_logic.h),按 256 词一块存 NVS blob,键 "b<书>c<块>"。
//   只写脏块,绝不整本重写 —— 24KB 的 NVS 里更新一个 10KB blob 需要
//   新旧两份同时存在,基本必爆;256B 一块则绰绰有余,还顺带均衡磨损。
//   没学到的块根本不建键,进度是随着学习慢慢长出来的。
//   元数据(当前词书/游标/天数/连对/设置)一个小 blob。
#pragma once

#include "esp_err.h"

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define DC_MAX_BOOKS 4
#define DC_CHUNK_WORDS 256
#define DC_MAX_CHUNKS 96   // 96*256 = 24576 词/本的记账上限

typedef struct {
    uint32_t magic;        // 'DCV1'
    uint16_t version;
    int8_t book;           // 当前词书
    uint8_t new_per_day;   // 每天新词数
    int32_t day_index;     // 学习日计数(从 1 起),不是真实日期
    int64_t day_anchor;    // 本学习日起点的系统时间(秒);0 = 还没锚定
    uint16_t cursor[DC_MAX_BOOKS];        // 每本下一个新词下标
    uint8_t new_done_today[DC_MAX_BOOKS]; // 每本今天已学新词
    int32_t book_day[DC_MAX_BOOKS];       // 每本状态已推进到第几天;
                                             // 没加载的词书靠它在下次
                                             // 打开时补推进,不漏天
    uint16_t streak;       // 当前连对(跨轮累计,答错清零)
    uint16_t best_streak;
} dc_meta_t;

esp_err_t dc_store_init(void);

// 读元数据;没有/损坏时填默认值并返回 false(首次开机走这条)。
bool dc_store_load_meta(dc_meta_t *meta);
void dc_store_save_meta(const dc_meta_t *meta);

// 为一本词书分配状态数组(count 字节,调用方 free)并读入已存的块,
// 没存过的块为 0。分配失败返回 NULL。
uint8_t *dc_store_load_book(int book, int count);

void dc_store_mark_dirty(int word_index);
void dc_store_mark_all_dirty(int count);
// 把脏块写回 NVS 并清脏标记。返回实际写的块数。
int dc_store_flush(int book, const uint8_t *states, int count);
void dc_store_clear_dirty(void);

// Atomic checkpoint includes metadata, word states and the pending session.
esp_err_t dc_store_checkpoint(const dc_meta_t *meta, const uint8_t *states,
                              int count, const void *session, size_t length);
bool dc_store_resume(void *session, size_t length, int book, int count);

bool dc_store_calendar_ready(void);
esp_err_t dc_store_calendar_enable(void);

// Optional wrong-word state tail; legacy checkpoints remain readable.
esp_err_t dc_store_checkpoint_wrong(const dc_meta_t *meta, const uint8_t *states,
    int count, const void *session, size_t length, const uint8_t *wrong);
uint8_t *dc_store_load_wrong(int book, int count);
esp_err_t dc_store_save_wrong(int book, const uint8_t *wrong, int count);
