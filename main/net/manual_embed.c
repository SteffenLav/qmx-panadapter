// See manual_embed.h. Reader for the manual blob linked in via EMBED_FILES.
// Format is documented in tools/pack_manual.py - keep the two in step.

#include "manual_embed.h"

#include <string.h>
#include <stdint.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "miniz.h"   // ROM tinfl: raw deflate, no code added to the image

#include "esp_log.h"

static const char *TAG = "manual";

// EMBED_FILES "manual.bin" in main/CMakeLists.txt.
extern const uint8_t manual_bin_start[] asm("_binary_manual_bin_start");
extern const uint8_t manual_bin_end[]   asm("_binary_manual_bin_end");

#define MAGIC      "QMXMAN\0\0"
#define MAGIC_LEN  8
#define HDR_LEN    (MAGIC_LEN + 4 + 4)    // magic + version + count
#define PATH_MAX_F 64
#define REC_SIZE   (PATH_MAX_F + 12)     // path, off, clen, rawlen

// Read little-endian byte-wise: index records sit at 4-byte-aligned offsets, but
// doing it explicitly keeps this correct regardless of blob alignment and costs
// nothing at this scale (18 entries, scanned once per page view).
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Validate the header once and hand back the entry count. 0 = unusable.
static int blob_count(size_t *out_size)
{
    size_t size = (size_t)(manual_bin_end - manual_bin_start);
    if (out_size) *out_size = size;
    if (size < HDR_LEN) return 0;
    if (memcmp(manual_bin_start, MAGIC, MAGIC_LEN) != 0) return 0;
    if (rd32(manual_bin_start + MAGIC_LEN) != 2) return 0;          // version (2 = deflated entries)
    uint32_t count = rd32(manual_bin_start + MAGIC_LEN + 4);
    if (count == 0 || count > 512) return 0;
    if (HDR_LEN + (size_t)count * REC_SIZE > size) return 0;        // index fits?
    return (int)count;
}

int manual_embed_count(void)
{
    return blob_count(NULL);
}

void manual_embed_log_summary(void)
{
    size_t size = 0;
    int count = blob_count(&size);
    if (count <= 0) {
        ESP_LOGE(TAG, "built-in manual MISSING or corrupt (%u bytes) - the Reader "
                      "will have no content", (unsigned)size);
        return;
    }
    int bad = 0;
    for (int i = 0; i < count; i++) {
        const uint8_t *rec = manual_bin_start + HDR_LEN + (size_t)i * REC_SIZE;
        if ((size_t)rd32(rec + PATH_MAX_F) + rd32(rec + PATH_MAX_F + 4) > size) bad++;   // off + clen
    }
    if (bad) ESP_LOGE(TAG, "built-in manual: %d of %d entries out of range", bad, count);
    else     ESP_LOGI(TAG, "built-in manual: %d entries, %u KB", count, (unsigned)(size / 1024));
}

// Find one record. Returns the record pointer or NULL; validates off+clen.
static const uint8_t *find_rec(const char *rel, uint32_t *off, uint32_t *clen, uint32_t *rawlen)
{
    if (!rel || !*rel) return NULL;
    size_t size = 0;
    int count = blob_count(&size);
    if (count <= 0) {
        ESP_LOGW(TAG, "embedded manual missing or corrupt (%u bytes)", (unsigned)size);
        return NULL;
    }
    for (int i = 0; i < count; i++) {
        const uint8_t *rec = manual_bin_start + HDR_LEN + (size_t)i * REC_SIZE;
        // NUL-padded fixed-width path field: strncmp over the width is an exact match.
        if (strncmp((const char *)rec, rel, PATH_MAX_F) != 0) continue;
        *off = rd32(rec + PATH_MAX_F);
        *clen = rd32(rec + PATH_MAX_F + 4);
        *rawlen = rd32(rec + PATH_MAX_F + 8);
        if ((size_t)*off + *clen > size) {          // truncated / bad blob
            ESP_LOGW(TAG, "entry '%s' runs past the blob (off=%u len=%u size=%u)",
                     rel, (unsigned)*off, (unsigned)*clen, (unsigned)size);
            return NULL;
        }
        return rec;
    }
    return NULL;
}

bool manual_embed_exists(const char *rel)
{
    uint32_t o, c, r;
    return find_rec(rel, &o, &c, &r) != NULL;
}

bool manual_embed_get(const char *rel, char **out_data, size_t *out_len)
{
    uint32_t off, clen, rawlen;
    if (!find_rec(rel, &off, &clen, &rawlen)) return false;

    // Output and decompressor state go to PSRAM: the decompressor is ~11 KB and
    // must not sit on a task stack (the reader fetch task has 4 KB).
    char *out = heap_caps_malloc((size_t)rawlen + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    tinfl_decompressor *d = heap_caps_malloc(sizeof(*d), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out || !d) {
        ESP_LOGW(TAG, "OOM inflating '%s' (%u bytes)", rel, (unsigned)rawlen);
        heap_caps_free(out); heap_caps_free(d);
        return false;
    }
    tinfl_init(d);
    size_t in_n = clen, out_n = rawlen;
    tinfl_status st = tinfl_decompress(d, manual_bin_start + off, &in_n, (uint8_t *)out,
                                       (uint8_t *)out, &out_n,
                                       TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    heap_caps_free(d);
    if (st != TINFL_STATUS_DONE || out_n != rawlen) {
        ESP_LOGW(TAG, "inflate '%s' failed (status %d, %u of %u bytes)", rel, (int)st,
                 (unsigned)out_n, (unsigned)rawlen);
        heap_caps_free(out);
        return false;
    }
    out[rawlen] = '\0';
    if (out_data) *out_data = out; else heap_caps_free(out);
    if (out_len)  *out_len  = rawlen;
    return true;
}

void manual_embed_free(char *data)
{
    heap_caps_free(data);
}
