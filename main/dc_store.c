// dc_store.c —— 见 dc_store.h。
#include "dc_store.h"
#include "dc_i18n.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "dc_store";
#define DC_NS "danci"
#define DC_META_MAGIC 0x44435631u  // 'DCV1'
#define DC_META_VERSION 1

static nvs_handle_t s_nvs;
static bool s_open;
static uint8_t s_dirty[DC_MAX_CHUNKS];

typedef struct {
    uint32_t magic;
    dc_meta_t meta;
    int count;
    int book;
    size_t session_size;
} checkpoint_header_t;
#define CHECKPOINT_MAGIC 0x44435332u
static void *read_checkpoint(size_t *size) {
    *size = 0;
    if (!s_open || nvs_get_blob(s_nvs, "checkpoint", NULL, size) != ESP_OK ||
        *size < sizeof(checkpoint_header_t) || *size > 32000) return NULL;
    void *data = malloc(*size);
    if (!data) return NULL;
    if (nvs_get_blob(s_nvs, "checkpoint", data, size) != ESP_OK) { free(data); return NULL; }
    checkpoint_header_t *h = data;
    if (h->magic != CHECKPOINT_MAGIC || h->meta.magic != DC_META_MAGIC ||
        h->meta.version != DC_META_VERSION || h->meta.book < 0 ||
        h->meta.book >= DC_MAX_BOOKS || h->book < 0 || h->book >= DC_MAX_BOOKS ||
        h->meta.new_per_day < 5 || h->meta.new_per_day > 50 || h->meta.day_index < 1 ||
        h->count < 4 || h->count > 24576 ||
        (sizeof(*h) + h->count + h->session_size != *size &&
         sizeof(*h) + 2 * h->count + h->session_size != *size)) { free(data); return NULL; }
    return data;
}

esp_err_t dc_store_checkpoint_wrong(const dc_meta_t *meta, const uint8_t *states,
                              int count, const void *session, size_t length, const uint8_t *wrong) {
    if (!s_open || !states || count < 4) return ESP_ERR_INVALID_STATE;
    size_t size = sizeof(checkpoint_header_t) + count + length + (wrong ? count : 0);
    checkpoint_header_t *h = calloc(1, size);
    if (!h) return ESP_ERR_NO_MEM;
    h->magic = CHECKPOINT_MAGIC; h->meta = *meta; h->count = count;
    h->book = meta->book; h->session_size = length;
    memcpy(h + 1, states, count);
    memcpy((uint8_t *)(h + 1) + count, session, length);
    if (wrong) memcpy((uint8_t *)(h + 1) + count + length, wrong, count);
    esp_err_t err = nvs_set_blob(s_nvs, "checkpoint", h, size);
    if (err == ESP_OK) err = nvs_commit(s_nvs);
    free(h);
    if (err != ESP_OK) ESP_LOGE(TAG, "Checkpoint failed: %s", esp_err_to_name(err));
    return err;
}

esp_err_t dc_store_checkpoint(const dc_meta_t *meta, const uint8_t *states,
                              int count, const void *session, size_t length) {
    return dc_store_checkpoint_wrong(meta, states, count, session, length, NULL);
}

uint8_t *dc_store_load_wrong(int book, int count) {
    uint8_t *wrong = calloc(count, 1);
    if (!wrong) return NULL;
    if (!s_open) return wrong;
    char key[16]; snprintf(key, sizeof(key), "wrong%d", book);
    size_t length = count;
    if (nvs_get_blob(s_nvs, key, wrong, &length) != ESP_OK || length != (size_t)count)
        memset(wrong, 0, count);
    size_t size;
    checkpoint_header_t *h = read_checkpoint(&size);
    if (h && h->book == book && h->count == count &&
        size == sizeof(*h) + 2 * count + h->session_size)
        memcpy(wrong, (uint8_t *)(h + 1) + count + h->session_size, count);
    free(h);
    return wrong;
}

esp_err_t dc_store_save_wrong(int book, const uint8_t *wrong, int count) {
    if (!s_open || !wrong || count < 4) return ESP_ERR_INVALID_STATE;
    char key[16]; snprintf(key, sizeof(key), "wrong%d", book);
    esp_err_t err = nvs_set_blob(s_nvs, key, wrong, count);
    return err == ESP_OK ? nvs_commit(s_nvs) : err;
}

bool dc_store_resume(void *session, size_t length, int book, int count) {
    size_t size;
    checkpoint_header_t *h = read_checkpoint(&size);
    if (!h) return false;
    bool valid = h->book == book && h->count == count && h->session_size == length;
    if (valid) memcpy(session, (uint8_t *)(h + 1) + count, length);
    free(h);
    return valid;
}

esp_err_t dc_store_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return err;
    err = nvs_open(DC_NS, NVS_READWRITE, &s_nvs);
    s_open = (err == ESP_OK);
    return err;
}

static void meta_defaults(dc_meta_t *m) {
    memset(m, 0, sizeof *m);
    m->magic = DC_META_MAGIC;
    m->version = DC_META_VERSION;
    m->book = 0;
    m->new_per_day = 20;
    m->day_index = 1;
}

bool dc_store_load_meta(dc_meta_t *meta) {
    meta_defaults(meta);
    if (!s_open) return false;
    size_t checkpoint_size;
    checkpoint_header_t *checkpoint = read_checkpoint(&checkpoint_size);
    if (checkpoint) { *meta = checkpoint->meta; free(checkpoint); return true; }
    dc_meta_t tmp;
    size_t len = sizeof tmp;
    esp_err_t err = nvs_get_blob(s_nvs, "meta", &tmp, &len);
    if (err != ESP_OK || len != sizeof tmp ||
        tmp.magic != DC_META_MAGIC || tmp.version != DC_META_VERSION) {
        ESP_LOGI(TAG, DC_TEXT("无有效进度元数据,按首次开机处理", "No valid progress metadata; starting fresh"));
        return false;
    }
    // 钳住可能被改坏/词库换版后越界的字段,别让 UI 拿着野值跑。
    if (tmp.book < 0 || tmp.book >= DC_MAX_BOOKS) tmp.book = 0;
    if (tmp.new_per_day < 5 || tmp.new_per_day > 50) tmp.new_per_day = 20;
    if (tmp.day_index < 1) tmp.day_index = 1;
    *meta = tmp;
    return true;
}

void dc_store_save_meta(const dc_meta_t *meta) {
    if (!s_open) return;
    size_t size;
    checkpoint_header_t *h = read_checkpoint(&size);
    esp_err_t err;
    if (h) {
        if (h->meta.book != meta->book || h->meta.day_index != meta->day_index)
            memset((uint8_t *)(h + 1) + h->count, 0, h->session_size);
        h->meta = *meta;
        err = nvs_set_blob(s_nvs, "checkpoint", h, size);
        free(h);
    } else err = nvs_set_blob(s_nvs, "meta", meta, sizeof *meta);
    if (err == ESP_OK) err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGE(TAG, DC_TEXT("存元数据失败: %s", "Metadata write failed: %s"), esp_err_to_name(err));
}

static void chunk_key(char key[16], int book, int chunk) {
    snprintf(key, 16, "b%dc%03d", book, chunk);  // NVS 键上限 15 字符
}

uint8_t *dc_store_load_book(int book, int count) {
    if (count <= 0) return NULL;
    uint8_t *states = calloc((size_t)count, 1);
    if (!states) return NULL;
    dc_store_clear_dirty();
    if (!s_open) return states;
    int chunks = (count + DC_CHUNK_WORDS - 1) / DC_CHUNK_WORDS;
    for (int c = 0; c < chunks; c++) {
        char key[16];
        chunk_key(key, book, c);
        int off = c * DC_CHUNK_WORDS;
        size_t want = (size_t)(count - off < DC_CHUNK_WORDS
                                   ? count - off : DC_CHUNK_WORDS);
        size_t len = want;
        esp_err_t err = nvs_get_blob(s_nvs, key, states + off, &len);
        if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
            // 长度对不上多半是词库换了版(词数变了)。这一块按没学过处理,
            // 并大声记日志 —— 静默错位比丢一块进度糟糕得多。
            ESP_LOGE(TAG, DC_TEXT("读 %s 失败(%s),该块按未学处理", "Read %s failed (%s); treating this block as unseen"), key, esp_err_to_name(err));
            memset(states + off, 0, want);
        }
    }
    size_t snapshot_size;
    checkpoint_header_t *h = read_checkpoint(&snapshot_size);
    if (h && h->book == book && h->count == count) memcpy(states, h + 1, count);
    free(h);
    return states;
}

void dc_store_mark_dirty(int word_index) {
    int c = word_index / DC_CHUNK_WORDS;
    if (c >= 0 && c < DC_MAX_CHUNKS) s_dirty[c] = 1;
}

void dc_store_mark_all_dirty(int count) {
    int chunks = (count + DC_CHUNK_WORDS - 1) / DC_CHUNK_WORDS;
    if (chunks > DC_MAX_CHUNKS) chunks = DC_MAX_CHUNKS;
    for (int c = 0; c < chunks; c++) s_dirty[c] = 1;
}

void dc_store_clear_dirty(void) { memset(s_dirty, 0, sizeof s_dirty); }

int dc_store_flush(int book, const uint8_t *states, int count) {
    if (!s_open || !states) return 0;
    int chunks = (count + DC_CHUNK_WORDS - 1) / DC_CHUNK_WORDS;
    if (chunks > DC_MAX_CHUNKS) chunks = DC_MAX_CHUNKS;
    int written = 0;
    uint8_t pending[DC_MAX_CHUNKS] = {0};
    for (int c = 0; c < chunks; c++) {
        if (!s_dirty[c]) continue;
        int off = c * DC_CHUNK_WORDS;
        size_t len = (size_t)(count - off < DC_CHUNK_WORDS
                                  ? count - off : DC_CHUNK_WORDS);
        // 全 0 的块不建键(还没学到的区域不占 NVS)。
        bool any = false;
        for (size_t i = 0; i < len; i++) if (states[off + i]) { any = true; break; }
        (void)any; // Persist zero blocks too, replacing old progress.
        char key[16];
        chunk_key(key, book, c);
        esp_err_t err = nvs_set_blob(s_nvs, key, states + off, len);
        if (err != ESP_OK) {
            // 最可能 ESP_ERR_NVS_NOT_ENOUGH_SPACE:词书总量超出 24KB NVS
            // 的承载(见 README 的账和扩分区方案)。保留脏标记,下次再试,
            // 并把问题喊出来,不要假装存上了。
            ESP_LOGE(TAG, DC_TEXT("写 %s 失败: %s", "Write %s failed: %s"), key, esp_err_to_name(err));
            continue;
        }
        pending[c] = 1;
        written++;
    }
    if (written) {
        esp_err_t err = nvs_commit(s_nvs);
        if (err != ESP_OK) { ESP_LOGE(TAG, "NVS commit failed: %s", esp_err_to_name(err)); return 0; }
        for (int c = 0; c < chunks; c++) if (pending[c]) s_dirty[c] = 0;
    }
    return written;
}

bool dc_store_calendar_ready(void) {
    uint32_t value = 0; size_t size = sizeof(value);
    return s_open && nvs_get_blob(s_nvs, "calendar", &value, &size) == ESP_OK && value == 1;
}
esp_err_t dc_store_calendar_enable(void) {
    if (!s_open) return ESP_ERR_INVALID_STATE;
    uint32_t value = 1;
    esp_err_t err = nvs_set_blob(s_nvs, "calendar", &value, sizeof(value));
    return err == ESP_OK ? nvs_commit(s_nvs) : err;
}
