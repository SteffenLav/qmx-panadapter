// ADIF QSO log backed by SPIFFS (/spiffs/qso.adi).
//
// Appends one ADIF record per completed FT8 QSO. Each record is on its own
// line for easy parsing. Keeps an in-memory worked-call cache (loaded from
// the file at boot) so adif_log_contains_call() never touches SPIFFS at
// query time.
//
// Thread safety: s_lock covers only the in-memory state (s_count, s_worked).
// SPIFFS's own VFS lock covers concurrent file access; we don't need to hold
// s_lock during I/O.

#include "adif_log.h"
#include "adif_check.h"
#include "wsjtx_udp.h"

#include "esp_log.h"
#include "esp_spiffs.h"
#include "esp_heap_caps.h"
#include "sd_archive.h"
#include "settings.h"   // upload-cursor adjustment in adif_log_delete_record()
#include "ui.h"         // ui_toast - a failed log write must reach the operator
#include <unistd.h>     // fsync
#include <dirent.h>     // the boot-time /spiffs listing
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <ctype.h>      // isspace
#include <strings.h>    // strncasecmp
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "panic_hook.h"   // T138: mark the cache-off stretches
#include "file_commit.h"  // the ONLY honest "did it land" on SPIFFS
#include "spiffs_guard.h"  // every write to qso.adi is admitted first
#include "adif_rotate.h"   // older records move to the card
#include "esp_timer.h"
#include "diag_log.h"       // diag_log_persist_drop(): rotation at the wall
#include "lotw_upload.h"   // lotw_cert_present(): is LoTW upload configured

static const char *TAG      = "adif";
static const char *FILE_PATH = "/spiffs/qso.adi";

static long file_size(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0) ? (long)st.st_size : -1;
}

static SemaphoreHandle_t s_lock;
// Defined with their explanation at append_record(); declared here because the
// boot repair, which comes first in this file, sets them too.
static long s_fragment_at;
static bool s_fragment_nl;   // the cut must be followed by a newline
static bool cut_pending_fragment(int *err);
static int               s_count   = 0;
static bool              s_mounted = false;

// Rotation state, from the device log's header line (adif_rotate.h): records
// on the card, and the archive size this log last committed.
static uint32_t s_archived  = 0;
static uint32_t s_arc_bytes = 0;
static bool     s_rot_mismatch = false;   // this boot's rotation said the card's archive is not ours
// The log was missing at boot on a unit that had one: SPIFFS power-cut damage
// (tools/spiffs_host BASELINE: boot check deletes the file in ~9 % of cuts
// that land in a write). The SD task restores it from the card.
static bool     s_log_lost  = false;
// Merge the card copy back in: s_log_lost, or a qso.tmp promoted at boot.
static bool     s_repair_from_card = false;
static bool     s_cursors_zeroed = false;
static uint32_t s_lost_cursors[4];   // qrz, eqsl, lotw, cloudlog before the loss
// Held by the web upload task for a whole batch. Rotation shifts every record
// index, so it never runs while an upload is between reading its cursor and
// writing it back.
static SemaphoreHandle_t s_upload_mx;

// Worked-call cache: unique (callsign, band) pairs from every logged QSO.
// Band-aware so the same station on a new band counts as NOT worked before
// (a fresh band-slot). ADIF_BAND_MAX fits "160M" + NUL.
//
// ⚠ 2026-10-17, Gyula HA3HZ: this was a FIXED 1024 entries and cache_add()
// dropped everything past it in silence. With ~1000 QSOs logged (a 200 KB
// ADIF) the table was full at boot, so every NEW QSO was written to the file
// but never entered the cache - the decode row stayed green for a station
// just worked, and "Never auto-call worked-before" stopped filtering it.
// Deleting the log made it work again, which is how he found it. The table
// now grows, and the ceiling is loud instead of silent.
//
// ADIF_WORKED_MAX was 8192, sized from a 1 MB partition. With older records on
// the card (rotation) the log has no such bound: 65,536 pairs is 1.8 MB of
// PSRAM, grown in chunks only as needed. Measured on the host
// (tools/spiffs_host/workedbench.c): 40,000 pairs scan in well under 1 ms.
//
// Layout: s_worked[0 .. s_idx_count) are the pairs from the card's index
// (archived records, unique among themselves); the rest come from the device
// log. Every reload of the device log keeps the first segment.
#define ADIF_WORKED_CHUNK 1024
#define ADIF_WORKED_MAX   65536
#define ADIF_CALL_MAX     16
#define ADIF_BAND_MAX     6
typedef struct {
    uint32_t hash;                  // of call only; a prefilter, never a match
    char call[ADIF_CALL_MAX];
    char band[ADIF_BAND_MAX];
    // The roster's State/province (#25): the record's STATE and the first 4
    // characters of its GRIDSQUARE, from the FIRST record of the pair. 9 bytes
    // per pair; award.c turns them into a subdivision.
    char state[4];
    char grid[5];
} worked_entry_t;

// FNV-1a over the callsign. The scan runs per decode row and per spot row
// (see the note at spots_lane.c), so growing the table 8x would have cost 8x
// in strcmp. Comparing one uint32 first rejects almost every entry before a
// string is touched, which keeps the longer scan cheaper than the short one
// used to be. A collision only costs the strcmp that was there before.
static uint32_t call_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}
// PSRAM, allocated in adif_log_init(). As a static array this was 22.5 KB of
// internal .bss - the single largest consumer in the whole firmware - and every
// byte of it was pointless: the cache is scanned linearly, on demand, from the
// UI and the QSO machine. Nothing here is latency-critical or DMA-adjacent.
// Indexing is unchanged (s_worked[i] reads the same on a pointer); only the
// declaration, the allocation and the NULL guards differ. See the internal-RAM
// audit note at the top of this file's history: internal free sat at 23 KB with
// a 0 KB watermark, which is what turned esp_hosted allocation failures into
// reboots.
static worked_entry_t *s_worked;
static int            s_worked_count = 0;
static int            s_idx_count    = 0;   // card-index segment at the front
static int            s_worked_cap   = 0;
static bool           s_worked_full  = false;  // ceiling hit; say so once
// Bumped on every change to s_worked that is NOT an append at the end (a
// reset, or an insert into the card-index segment). award.c reads the table
// incrementally and starts again when this changes - see
// adif_log_worked_snapshot().
static uint32_t       s_worked_epoch = 0;

// ---------------------------------------------------------------------------

// Exposed as adif_log_band_for_freq() below - callers that need to compare two
// frequencies "by band" must use the same table this file logs BAND from, or the
// comparison can disagree with the log it is reasoning about.
static const char *freq_to_band(uint32_t hz)
{
    if (hz >= 1800000  && hz < 2000000)  return "160M";
    if (hz >= 3500000  && hz < 4000000)  return "80M";
    if (hz >= 5330000  && hz < 5410000)  return "60M";
    if (hz >= 7000000  && hz < 7300000)  return "40M";
    if (hz >= 10100000 && hz < 10150000) return "30M";
    if (hz >= 14000000 && hz < 14350000) return "20M";
    if (hz >= 18068000 && hz < 18168000) return "17M";
    if (hz >= 21000000 && hz < 21450000) return "15M";
    if (hz >= 24890000 && hz < 24990000) return "12M";
    if (hz >= 28000000 && hz < 29700000) return "10M";
    if (hz >= 50000000 && hz < 54000000) return "6M";
    return "";
}

// Write <FIELDNAME:N>value to f. Skips if value is NULL or empty.
static void write_field(FILE *f, const char *name, const char *value)
{
    if (!value || !value[0]) return;
    fprintf(f, "<%s:%zu>%s", name, strlen(value), value);
}

// Grow the cache by one chunk. Returns false at the ceiling or on allocation
// failure, and says which - a full cache is a correctness fault (stations
// silently read as not worked), so it must never be inferred from behaviour
// again.
static bool cache_grow(void)
{
    if (s_worked_cap >= ADIF_WORKED_MAX) {
        if (!s_worked_full) {
            s_worked_full = true;
            ESP_LOGE(TAG, "worked-call cache full at %d pairs - stations beyond "
                          "this read as NOT worked before", s_worked_cap);
        }
        return false;
    }
    int want = s_worked_cap + ADIF_WORKED_CHUNK;
    if (want > ADIF_WORKED_MAX) want = ADIF_WORKED_MAX;
    worked_entry_t *p = heap_caps_realloc(s_worked, (size_t)want * sizeof(worked_entry_t),
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        if (!s_worked_full) {
            s_worked_full = true;
            ESP_LOGE(TAG, "no PSRAM to grow the worked-call cache past %d pairs - "
                          "stations beyond this read as NOT worked before", s_worked_cap);
        }
        return false;
    }
    s_worked     = p;
    s_worked_cap = want;
    return true;
}

// Add a (callsign, band) pair to the worked cache (deduplicates on the pair,
// grows on demand). band may be NULL/"" (e.g. an out-of-band log entry).
// state and grid may be NULL: the record had none.
static adif_state_fn s_state_hook;
void adif_log_set_state_hook(adif_state_fn fn) { s_state_hook = fn; }

static void copy_short(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    if (src) for (; src[n] && n < cap - 1; n++) dst[n] = src[n];
    dst[n] = '\0';
}

static void cache_add(const char *call, const char *band, const char *state, const char *grid)
{
    if (!call || !call[0]) return;
    if (!band) band = "";
    uint32_t h = call_hash(call);
    for (int i = 0; i < s_worked_count; i++) {
        if (s_worked[i].hash != h) continue;
        if (strcmp(s_worked[i].call, call) == 0 &&
            strcmp(s_worked[i].band, band) == 0) return;  // already present
    }
    if (s_worked_count == s_worked_cap && !cache_grow()) return;
    s_worked[s_worked_count].hash = h;
    strncpy(s_worked[s_worked_count].call, call, ADIF_CALL_MAX - 1);
    s_worked[s_worked_count].call[ADIF_CALL_MAX - 1] = '\0';
    strncpy(s_worked[s_worked_count].band, band, ADIF_BAND_MAX - 1);
    s_worked[s_worked_count].band[ADIF_BAND_MAX - 1] = '\0';
    copy_short(s_worked[s_worked_count].state, sizeof s_worked[0].state, state);
    copy_short(s_worked[s_worked_count].grid, sizeof s_worked[0].grid, grid);
    s_worked_count++;
}

// Extract an ADIF field value (<FIELD:len>value) from a single record line.
// Returns false if the field is absent or doesn't fit. The "<FIELD:" tag is
// '<'-anchored, so "CALL" never matches inside "STATION_CALLSIGN", etc.
bool adif_log_extract_field(const char *line, const char *field,
                            char *out, size_t out_sz)
{
    char tag[24];
    int  tl = snprintf(tag, sizeof(tag), "<%s:", field);
    const char *p = strstr(line, tag);
    if (!p) return false;
    p += tl;
    int len = atoi(p);
    const char *close = strchr(p, '>');
    if (!close || len <= 0 || (size_t)len >= out_sz) return false;
    int copy = (len < (int)out_sz - 1) ? len : (int)out_sz - 1;
    memcpy(out, close + 1, copy);
    out[copy] = '\0';
    return true;
}

// Scan the ADIF file and populate s_count + s_worked cache.
static void load_from_file(void)
{
    FILE *f = fopen(FILE_PATH, "r");
    if (!f) return;

    char line[512];
    int  count = 0;
    bool first = true;

    // One record per line, terminated by <EOR>. Extract CALL + BAND together
    // and cache the pair (the header line has no <EOR> and is skipped).
    while (fgets(line, sizeof(line), f)) {
        if (first) {
            // The header line says how much of this log is on the card.
            first = false;
            rot_hdr_t h;
            rot_hdr_parse(line, strlen(line), &h);
            s_archived = h.archived;
            s_arc_bytes = h.arc_bytes;
        }
        if (!strstr(line, "<EOR>")) continue;
        count++;
        char call[ADIF_CALL_MAX], band[ADIF_BAND_MAX], st[8], gr[12];
        if (adif_log_extract_field(line, "CALL", call, sizeof(call))) {
            if (!adif_log_extract_field(line, "BAND", band, sizeof(band))) band[0] = '\0';
            if (!adif_log_extract_field(line, "STATE", st, sizeof st)) st[0] = '\0';
            if (!adif_log_extract_field(line, "GRIDSQUARE", gr, sizeof gr)) gr[0] = '\0';
            cache_add(call, band, st, gr);
        }
    }

    fclose(f);
    s_count = count;
    ESP_LOGI(TAG, "Loaded %d QSOs from ADIF log", s_count);
}

// Write the ADIF file header to an open file (assumed empty / newly created).
// It carries the rotation fields, so a clear keeps the link to the card's
// archive: the archived records were not cleared, only the device's.
static void write_header(FILE *f)
{
    char hdr[160];
    rot_hdr_t h = { s_archived, s_arc_bytes };
    rot_hdr_format(hdr, sizeof hdr, &h);
    fputs(hdr, f);
}

// One-time migration (2026-06-30): a prior version wrote a redundant
// SUBMODE field duplicating MODE for every FT8/FT4 QSO (see the write_field
// call site below) - QRZ's logbook import rejects records with that pairing
// ("Undefined message or mode"). Fixing the write side alone isn't enough:
// the QRZ upload always resumes from the first not-yet-uploaded record, so
// one already-logged bad record permanently blocks every future upload
// attempt at that exact same QSO, no matter how many newer records are
// clean. Strips the bad field from any existing record still carrying it,
// in place, before the upload offset (qrz_uploaded_n) ever points at one.
static void repair_legacy_submode_field(void)
{
    FILE *f = fopen(FILE_PATH, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return; }
    char *buf = heap_caps_malloc((size_t)sz + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { fclose(f); return; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';

    // ⛔ ONLY the self-referential pairing is bad, and since v1.9.6 that
    // distinction is load-bearing: FT4 is now legitimately logged as
    // MODE=MFSK + SUBMODE=FT4, and a blind sweep for "<SUBMODE:3>FT4" (which
    // is what this used to do) would strip the submode off every new record
    // at the next boot, leaving a bare MODE=MFSK that says nothing about
    // which MFSK mode it was. So the SUBMODE is removed only from a record
    // whose MODE is the SAME value - the pairing QRZ rejects - and each
    // record is examined on its own line rather than the file as one string.
    static const char *const dupes[][2] = {
        { "<MODE:3>FT8", "<SUBMODE:3>FT8" },
        { "<MODE:3>FT4", "<SUBMODE:3>FT4" },
    };
    bool changed = false;
    char *line = buf;
    while (line && *line) {
        size_t linelen = strcspn(line, "\n");
        for (size_t d = 0; d < sizeof(dupes) / sizeof(dupes[0]); d++) {
            char saved = line[linelen];
            line[linelen] = '\0';                       // confine the search
            char *mode = strstr(line, dupes[d][0]);
            char *sub  = mode ? strstr(line, dupes[d][1]) : NULL;
            size_t slen = strlen(dupes[d][1]);
            line[linelen] = saved;
            if (!sub) continue;
            memmove(sub, sub + slen, strlen(sub + slen) + 1);  // incl. NUL
            linelen -= slen;
            changed = true;
        }
        char *nl = strchr(line, '\n');
        line = nl ? nl + 1 : NULL;
    }
    // A full copy of the log is written: admitted for that much first.
    if (changed) {
        spiffs_guard_take();
        if (!spiffs_guard_reserve(strlen(buf))) {
            spiffs_guard_give();
            ESP_LOGW(TAG, "SUBMODE repair skipped - storage cannot take a copy of the log");
            free(buf);
            return;
        }
    }
    if (changed) {
        // Temp file + rename, never "wb" over the log: an in-place rewrite
        // that fails partway (full partition) destroys the original.
        const char *TMP_PATH = "/spiffs/qso.tmp";
        FILE *out = fopen(TMP_PATH, "wb");
        size_t len = strlen(buf);
        bool ok = out && fwrite(buf, 1, len, out) == len;
        if (out && !file_commit_close(out)) ok = false;
        if (ok) { remove(FILE_PATH); ok = (rename(TMP_PATH, FILE_PATH) == 0); }
        if (ok) {
            ESP_LOGI(TAG, "repaired legacy duplicate-SUBMODE field(s) in %s", FILE_PATH);
            sd_archive_mark_adif_dirty();   // re-mirror the repaired file to SD too
        } else {
            remove(TMP_PATH);
            ESP_LOGW(TAG, "could not rewrite %s for SUBMODE repair - log left as it was", FILE_PATH);
        }
        spiffs_guard_give();
    }
    free(buf);
}

// ---------------------------------------------------------------------------

// Cut a partial record off the end of the log.
//
// A write that failed partway leaves a record with no <EOR>, and the next
// append then lands directly after it ("...<STATION_CALL<CALL:4>..."),
// merging two records into one malformed one that the loader, QRZ, LoTW and
// every other reader then trip over. Field case 2026-11-12 (N4OPI): the log
// ended "<STATION_CALL" after a full partition cut the NU0Y record short.
// append_record() now cuts back on failure, but a log written by v1.26.2 or
// earlier, or one whose cut-back itself failed, still carries the fragment.
//
// Only ever removes bytes AFTER the last <EOR> (or <EOH>) in the last 2 KB,
// and only when they are not whitespace. The cut text is logged in full, so
// the contact it held can still be read from the diagnostic log.
static void repair_partial_tail(void)
{
    long sz = file_size(FILE_PATH);
    if (sz <= 0) return;
    FILE *f = fopen(FILE_PATH, "rb");
    if (!f) return;
    static EXT_RAM_BSS_ATTR char tail[2048 + 1];   // PSRAM: app_main's stack is small
    long win = (sz < 2048) ? sz : 2048;
    size_t n = 0;
    if (fseek(f, sz - win, SEEK_SET) == 0) n = fread(tail, 1, (size_t)win, f);
    fclose(f);
    tail[n] = '\0';

    long cut = -1;
    for (long i = (long)n - 5; i >= 0; i--) {
        if (strncasecmp(tail + i, "<EOR>", 5) == 0 ||
            strncasecmp(tail + i, "<EOH>", 5) == 0) { cut = i + 5; break; }
    }
    if (cut < 0) {
        ESP_LOGW(TAG, "%s: no <EOR> or <EOH> in its last %ld B - end of file "
                      "left as it is", FILE_PATH, win);
        return;
    }
    bool junk = false;
    for (size_t i = (size_t)cut; i < n; i++) {
        if (!isspace((unsigned char)tail[i])) { junk = true; break; }
    }
    if (!junk) return;

    bool has_nl = (tail[cut] == '\n');
    long keep = sz - win + cut + (has_nl ? 1 : 0);
    const char *frag = tail + cut + (has_nl ? 1 : 0);
    ESP_LOGW(TAG, "%s ends in a partial record (%ld B after the last <EOR>), "
                  "cutting it off. It was: %s", FILE_PATH, sz - keep, frag);
    // The cut is a write: admitted like any other (util/spiffs_guard.h). If
    // the partition cannot take it, it is remembered and done by the first
    // admitted write; until then nothing is appended after the fragment.
    s_fragment_at = keep;
    s_fragment_nl = !has_nl;
    spiffs_guard_take();
    bool done = cut_pending_fragment(NULL);   // admits its own full-copy rewrite
    spiffs_guard_give();
    if (!done) {
        ESP_LOGE(TAG, "could not cut the partial record now (storage full?) - "
                      "no QSO is written until it is cut");
        return;
    }
    sd_archive_mark_adif_dirty();
}

void adif_log_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_upload_mx = xSemaphoreCreateMutex();

    // First chunk up front so a boot-time PSRAM shortage is reported here and
    // not on the first QSO. It then grows from load_from_file() as needed.
    // Not fatal: worked-before lookups just answer "no". Logging still works.
    (void)cache_grow();

    esp_vfs_spiffs_conf_t conf = {
        .base_path              = "/spiffs",
        .partition_label        = "storage",
        .max_files              = 4,
        .format_if_mount_failed = true,
    };
    spiffs_guard_init();   // before any SPIFFS writer, incl. the diag persist task
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPIFFS mount failed: %s", esp_err_to_name(err));
        return;
    }
    s_mounted = true;

    // Repair before anything reads or writes a byte. Found necessary in
    // practice (2026-08-25): a unit reported `used` far exceeding what its
    // actual files add up to (701 KB used, but qso.adi+diag.0.log+LoTW
    // cert/key totalled ~170 KB) alongside a directory entry that couldn't
    // even be stat()'d - that gap is orphaned/inconsistent index blocks, not
    // legitimate usage, and it made every write fail with ENOSPC (a single
    // record delete's temp file, and the diag log's own flash-persist)
    // despite ~230 KB of nominally free space. esp_spiffs_check() is
    // ESP-IDF's own consistency check/repair for exactly this - cheap
    // (runs once, at boot, before any file is opened) and self-healing, so
    // it costs nothing on an already-healthy card and fixes this class of
    // fault on one that isn't.
    // ⛔ GC FIRST, THEN CHECK - THE OTHER ORDER WAS A MEASURED NO-OP.
    // This ran check() then gc() until 2026-10-12. A repair is a WRITE, so on
    // a partition with no free block check() cannot apply what it finds: over
    // 979 boots in one capture it printed the same unrepaired object every
    // single time and fixed it never -
    //   E SPIFFS: CHECK: type:PAGE, report:DELETE BAD FILE, 8003:0
    // 86 times at mount, 245 more at runtime, 0 successes. gc() reclaims the
    // blocks first, so check() then has somewhere to write.
    //
    // Both calls are still needed, which is the part 2026-08-25 got right:
    // check() fixes CONSISTENCY (an orphaned or corrupt index entry) and does
    // not promise to reclaim space; gc() actively walks pages to free some and
    // does not fix an index. check() alone reported success and a subsequent
    // delete still hit ENOSPC. Only the ORDER was wrong.
    //
    // 65536 is enough for the delete-record temp file (a full copy of the log)
    // plus headroom.
    //
    // ⚠ ESP_ERR_NOT_FINISHED HERE IS "65536 BYTES ARE NOT AVAILABLE", NOT
    // "gc could not collect". IDF 5.4's spiffs_gc_check() returns SPIFFS_ERR_FULL
    // from the request size alone, before the collection loop, when
    // needed_pages > free_pages + stats_p_deleted - and it also returns OK
    // without collecting when there is already room. So this call is a
    // THRESHOLD: it does work only when free space has fallen below what is
    // asked for and the deleted pages can still cover it. A too-large request
    // reports a scary error and does nothing, which is what the diag log's own
    // 128 KB request was doing until 2026-10-12 (see DIAG_GC_REQUEST).
    /* T138: gc scans the partition and check repairs it, both with the cache
     * off, and this pair is the longest such stretch the firmware runs at all.
     * At mount, so a crumb naming it would point at boot rather than runtime. */
    panic_hook_crumb_enter("spiffs:mount-gc+check");
    esp_err_t gc = esp_spiffs_gc("storage", 65536);
    if (gc != ESP_OK) {
        ESP_LOGW(TAG, "SPIFFS gc: %s (continuing anyway)", esp_err_to_name(gc));
    }
    esp_err_t chk = esp_spiffs_check("storage");
    if (chk != ESP_OK) {
        ESP_LOGW(TAG, "SPIFFS check: %s (continuing anyway)", esp_err_to_name(chk));
    }
    panic_hook_crumb_exit();

    // Check free space and warn if low (< 64 KB).
    size_t total = 0, used = 0;
    if (esp_spiffs_info("storage", &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "SPIFFS: %zu KB used / %zu KB total (check=%s gc=%s)",
                 used / 1024, total / 1024, esp_err_to_name(chk), esp_err_to_name(gc));
        if (total - used < 65536)
            ESP_LOGW(TAG, "SPIFFS nearly full - ADIF writes may fail");
    }

    // ...and say WHO is using it. The total alone is not actionable: on
    // 2026-08-18 a device reported 536 KB used of 934 KB and then failed diag
    // writes with ENOSPC, and answering "which file" needed a rebuilt firmware
    // and a serial capture because the only way in was esp_spiffs_info(). This
    // partition holds the QSO log, the LoTW certificate AND PRIVATE KEY, and the
    // diag log, so a stale or runaway file here is a real fault and the operator
    // can now read it straight off the boot log. One-shot at boot, a handful of
    // entries, no periodic cost - and deliberately NOT a directory walk on a
    // timer (see the "no long interrupts-off critical sections" rule).
    DIR *d = opendir("/spiffs");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            char p[64];
            struct stat st;
            // %.31s, not %s: dirent declares d_name[256], so the compiler cannot
            // see that a SPIFFS name is bounded by CONFIG_SPIFFS_OBJ_NAME_LEN
            // (32, i.e. 31 chars + NUL) and rejects the build with
            // -Werror=format-truncation. Stating the real bound keeps the buffer
            // small - this runs on app_main's task, where CLAUDE.md's "a
            // multi-hundred-byte local is a bug until proven otherwise" applies.
            snprintf(p, sizeof(p), "/spiffs/%.31s", e->d_name);
            if (stat(p, &st) == 0) {
                ESP_LOGI(TAG, "SPIFFS:   %-20s %8ld B", e->d_name, (long)st.st_size);
            } else {
                ESP_LOGI(TAG, "SPIFFS:   %-20s (stat failed)", e->d_name);
            }
        }
        closedir(d);
    }

    // Create file with header if it doesn't exist yet.
    // ⛔ AN INTERRUPTED REWRITE MUST NOT BOOT AS AN EMPTY LOG.
    // Edit, delete, batch delete and the SUBMODE repair all write qso.tmp,
    // commit it, then remove(qso.adi) and rename(qso.tmp -> qso.adi). A power
    // cut between the remove and the rename left NO qso.adi, so the code below
    // created a fresh empty log, and the whole log sat in qso.tmp until the
    // next rewrite overwrote it. Found in the 2026-11-13 risk review; no field
    // report.
    //   - qso.adi missing, qso.tmp present: every writer commits qso.tmp
    //     (file_commit_close) BEFORE the remove, so qso.tmp is complete. It
    //     is the log - finish the rename.
    //   - both present: the rewrite stopped before the remove. qso.adi is the
    //     valid log; qso.tmp may be partial and only wastes space. Delete it.
    //     The interrupted edit/delete is lost, which is the safe direction.
    {
        static const char *TMP_PATH = "/spiffs/qso.tmp";
        long tmp_sz = file_size(TMP_PATH);
        if (tmp_sz >= 0) {
            if (file_size(FILE_PATH) < 0) {
                if (rename(TMP_PATH, FILE_PATH) == 0) {
                    ESP_LOGW(TAG, "recovered %s from %s (%ld B) - a rewrite was "
                                  "interrupted after the old log was removed",
                             FILE_PATH, TMP_PATH, tmp_sz);
                    // ⚠ "qso.tmp is complete" assumed the log was gone because
                    // the rewrite removed it. Measured (tools/spiffs_host/rot.c):
                    // the boot SPIFFS check can also delete qso.adi while a
                    // PARTIAL qso.tmp sits beside it, and then this promotes the
                    // partial copy. So merge the card's copy back in after any
                    // promotion: the import dedupes, a complete qso.tmp gains
                    // nothing, a partial one gets its missing tail back.
                    s_repair_from_card = true;
                } else
                    ESP_LOGE(TAG, "%s is missing and %s (%ld B) could not be "
                                  "renamed (%s) - NOT creating an empty log",
                             FILE_PATH, TMP_PATH, tmp_sz, strerror(errno));
            } else {
                remove(TMP_PATH);
                ESP_LOGW(TAG, "removed a stale %s (%ld B) - a rewrite was "
                              "interrupted before it replaced the log", TMP_PATH, tmp_sz);
            }
        }
        if (file_size(FILE_PATH) < 0 && file_size(TMP_PATH) >= 0) {
            // The rename failed: logging into a new empty qso.adi would hide
            // the real log behind it. Leave both alone; nothing gets logged
            // this boot, and adif_log_record() says so per QSO.
            s_mounted = false;
            return;
        }
    }

    FILE *f = fopen(FILE_PATH, "r");
    if (!f && settings_qso_log_seen()) {
        // ⛔ A UNIT THAT HAD A LOG AND NOW HAS NONE LOST IT.
        // Measured on the real SPIFFS code (tools/spiffs_host, BASE=1): a
        // power cut during ANY write to this partition - the diag log's most
        // of all - leaves qso.adi unreadable in ~17 % of cuts, and the
        // gc+check above then deletes it. Nothing here can bring it back; the
        // card's copy can, and the SD task restores from it (adif_log_
        // restore_lost_from_sd). Until then the upload cursors point into a
        // log that no longer exists: they go to 0 now, so a QSO logged before
        // the restore is not skipped, and are put back after it.
        s_log_lost = true;
        s_repair_from_card = true;
        s_cursors_zeroed = true;
        settings_get_upload_cursors(&s_lost_cursors[0], &s_lost_cursors[1],
                                    &s_lost_cursors[2], &s_lost_cursors[3]);
        settings_set_qrz_uploaded_n(0);
        settings_set_eqsl_uploaded_n(0);
        settings_set_lotw_uploaded_n(0);
        settings_set_cloudlog_uploaded_n(0);
        ESP_LOGE(TAG, "%s is GONE on a unit that had a log (storage damage at a "
                      "power cut?) - a new log is started and the card's copy will "
                      "be restored if a card is in", FILE_PATH);
    }
    if (!f) {
        // A new file: nothing in it a failed write could damage, so it is
        // created even if the reservation fails (see adif_log_clear()).
        spiffs_guard_take();
        if (!spiffs_guard_reserve(0)) ESP_LOGE(TAG, "storage full while creating %s", FILE_PATH);
        f = fopen(FILE_PATH, "w");
        if (f) { write_header(f); if (!file_commit_close(f)) ESP_LOGE(TAG, "header write failed on %s", FILE_PATH); }
        else ESP_LOGE(TAG, "Cannot create %s", FILE_PATH);
        spiffs_guard_give();
    } else {
        fclose(f);
        repair_partial_tail();
        repair_legacy_submode_field();
        load_from_file();
    }
    if (file_size(FILE_PATH) >= 0) settings_mark_qso_log_seen();
    // Shift the upload cursors if a rotation committed on a previous boot
    // but the shift did not land (settings.c, settings_shift_upload_cursors).
    if (!s_log_lost) settings_shift_upload_cursors(s_archived);
}

// The fields of one record, in order, ending "<EOR>\n". Errors are left on
// the stream for file_commit_close() to report.
static void write_record(FILE *f, const adif_qso_t *qso)
{
    // Frequency in MHz, 3 decimal places (ADIF convention for HF).
    char freq_str[16];
    snprintf(freq_str, sizeof(freq_str), "%.3f", (double)qso->freq_hz / 1e6);

    // UTC date + time from qso_time.
    struct tm tm;
    gmtime_r(&qso->qso_time, &tm);
    char date_str[9], time_str[7];
    strftime(date_str, sizeof(date_str), "%Y%m%d", &tm);
    strftime(time_str, sizeof(time_str), "%H%M%S", &tm);

    write_field(f, "CALL",         qso->their_call);
    write_field(f, "FREQ",         freq_str);
    write_field(f, "BAND",         freq_to_band(qso->freq_hz));
    // ADIF is not symmetrical about these two: FT8 is a MODE in its own right,
    // FT4 is only ever a SUBMODE of MFSK. So FT8 is written as MODE=FT8 and FT4
    // as MODE=MFSK + SUBMODE=FT4 - which is also exactly what WSJT-X writes, so
    // it is the form every other program expects to read.
    //
    // We wrote MODE=FT4 until v1.9.6. POTA accepts it, which is why it survived
    // this long, but ADIFMaster refuses to load a file that declares FT4 as a
    // mode at all, and an activator editing his log before submitting it hits
    // that immediately (Don Adams WB0LQW, 2026-08-24). eQSL meanwhile silently
    // remaps it and says so in its import report ("Mode: xxx was mapped to
    // Mode: yyy Submode: zzz", added there 2026-03-01) - i.e. the receiving end
    // was already correcting us.
    //
    // ⛔ This is the ADIF FILE only. It must NOT reach the LoTW upload as-is:
    // MFSK is not one of LoTW's own modes, so a TQ8 carrying MODE=MFSK would be
    // rejected. lotw_upload.c maps MODE+SUBMODE back to the LoTW mode (FT4)
    // before signing - see lotw_mode_from_adif().
    //
    // A much earlier version wrote SUBMODE as a DUPLICATE of MODE (MODE=FT4
    // SUBMODE=FT4). QRZ's logbook import rejects that pairing outright
    // ("Undefined message or mode"), its validation table having no
    // self-referential entry; repair_legacy_submode_field() still strips it
    // from old records, and now tells that pairing apart from this legitimate
    // one.
    {
        const char *mode = qso->mode ? qso->mode : "FT8";
        if (strcasecmp(mode, "FT4") == 0 || strcasecmp(mode, "JS8") == 0) {
            write_field(f, "MODE",    "MFSK");
            write_field(f, "SUBMODE", mode);
        } else {
            write_field(f, "MODE",    mode);
            /* F06: PSK31; F37: PSK63 when the caller says so. An old record with
             * no submode is PSK31. */
            if (qso->submode && qso->submode[0]) write_field(f, "SUBMODE", qso->submode);
            else if (strcasecmp(mode, "PSK") == 0) write_field(f, "SUBMODE", "PSK31");
        }
    }
    // An unknown report is OMITTED, never filled in. These used to default to
    // "599", which is a harmless convention in CW/SSB but in an FT8 log is a
    // fabricated measurement - and one that gets uploaded to QRZ, eQSL and LoTW
    // as if it were real. Roy KI0ER spotted it in his own log and reasonably
    // asked whether stations really were sending him 599 (2026-07-29). ADIF
    // requires neither field, and LoTW ignores both.
    if (qso->rst_sent && qso->rst_sent[0]) write_field(f, "RST_SENT", qso->rst_sent);
    if (qso->rst_rcvd && qso->rst_rcvd[0]) write_field(f, "RST_RCVD", qso->rst_rcvd);
    write_field(f, "QSO_DATE",     date_str);
    write_field(f, "TIME_ON",      time_str);
    // STATION_CALLSIGN, not MY_CALL. Both carry the same thing - the callsign
    // the contact was made under - but STATION_CALLSIGN is the ADIF-spec field
    // and MY_CALL is not, so POTA accepts our file and then warns about it:
    // "WARNING [QSO(s) 1-14] No station_callsign field, assuming operator
    // WB0LQW" (Don Adams WB0LQW, after four real activations, 2026-08-24). It
    // is only ever guessing the right answer there, and a guess about who made
    // the contact is not something to leave in a log that gets uploaded.
    // Nothing in this firmware reads MY_CALL back, so this is a pure rename.
    write_field(f, "STATION_CALLSIGN", qso->my_call);
    write_field(f, "MY_GRIDSQUARE", qso->my_grid);
    write_field(f, "GRIDSQUARE",   qso->their_grid);
    write_field(f, "STATE",        qso->their_state);
    if (qso->their_arrl_section && qso->their_arrl_section[0]) {
        // Standard ADIF fields for a Field Day-style contest exchange.
        // STX_STRING/SRX_STRING carry the literal "<class> <section>" text;
        // ARRL_SECT/MY_ARRL_SECT carry just the section for loggers that
        // parse it as an enum.
        char stx[16], srx[16];
        snprintf(stx, sizeof(stx), "%s %s",
                 qso->my_arrl_class ? qso->my_arrl_class : "", qso->my_arrl_section ? qso->my_arrl_section : "");
        snprintf(srx, sizeof(srx), "%s %s",
                 qso->their_arrl_class ? qso->their_arrl_class : "", qso->their_arrl_section);
        write_field(f, "CONTEST_ID",  "ARRL-FD");
        write_field(f, "STX_STRING",  stx);
        write_field(f, "SRX_STRING",  srx);
        write_field(f, "ARRL_SECT",   qso->their_arrl_section);
        if (qso->my_arrl_section && qso->my_arrl_section[0])
            write_field(f, "MY_ARRL_SECT", qso->my_arrl_section);
    } else if (qso->contest_name && qso->contest_name[0]) {
        // Any other contest: the name is free text the operator set (settings
        // cw_contest_name), not an enumeration this firmware validates - same
        // as WSJT-X/N1MM, which also just write whatever the operator typed.
        write_field(f, "CONTEST_ID", qso->contest_name);
        if (qso->stx_string && qso->stx_string[0]) write_field(f, "STX_STRING", qso->stx_string);
        if (qso->srx_string && qso->srx_string[0]) write_field(f, "SRX_STRING", qso->srx_string);
    }

    // Activation fields. MY_SIG/MY_SIG_INFO say what WE were activating and are
    // what POTA and SOTA read to credit the activation; SIG/SIG_INFO say what
    // THEY were, i.e. our chase. Our own side is read from settings here rather
    // than passed in, so every present and future caller of this function gets
    // it automatically - a QSO silently logged without MY_SIG_INFO during an
    // activation is an uncreditable contact the operator only finds out about
    // after the fact, when the log is rejected.
    {
        const char *my_sig = settings_activation_sig_name();
        char my_ref[16];
        if (my_sig && settings_get_activation_ref(my_ref, sizeof(my_ref))) {
            write_field(f, "MY_SIG",      my_sig);
            write_field(f, "MY_SIG_INFO", my_ref);
            /* ⛔ AND THE PROGRAMME'S OWN FIELD, where ADIF defines one.
             * MY_SIG is free text (ADIF 3.1.6 gives it no enumeration) and
             * POTA's uploader reads it, but SOTA, WWFF and IOTA read
             * MY_SOTA_REF, MY_WWFF_REF and MY_IOTA instead - a log carrying
             * only MY_SIG is accepted by one of the four and silently
             * credits nothing in the others. GMA, WCA and WWBOTA have no
             * field of their own and correctly get none. */
            const char *my_field = settings_activation_adif_field();
            if (my_field) write_field(f, my_field, my_ref);
        }
    }
    if (qso->their_sig_info && qso->their_sig_info[0]) {
        write_field(f, "SIG",      qso->their_sig ? qso->their_sig : "POTA");
        write_field(f, "SIG_INFO", qso->their_sig_info);
    }
    // Free text last: nothing after it depends on what the operator typed.
    // The caller caps and cleans it (ADIF_NAME_MAX and friends in the header).
    write_field(f, "NAME",    qso->name);
    write_field(f, "QTH",     qso->qth);
    write_field(f, "COMMENT", qso->comment);

    fprintf(f, "<EOR>\n");
}

// ⛔ EVERY WRITE TO qso.adi IS ADMITTED FIRST - see util/spiffs_guard.h.
//
// A record is at most ~1 KB: every free-text field is capped (ADIF_NAME_MAX
// and friends) and the rest are short fixed fields. Reserved as the bound,
// not the actual length, because the record is formatted straight into the
// stream.
#define ADIF_RECORD_MAX_BYTES 1024

// The size the log had before an append that FAILED after its reserve check
// passed, or -1. While set, the file may end in a fragment of an unwritten
// record, and nothing may be written until it is cut off.
//
// The replay never produced this case with the reserve check in place (0 in
// 32 scenarios), so this is the defence for a failure no measurement has
// shown, not a routine path. The good size is REMEMBERED, never re-read from
// the file: re-reading it is how an earlier version of this fix appended the
// next QSO straight after a fragment, merging two records.
static long s_fragment_at = -1;
static bool s_fragment_nl = false;

// Cut a pending fragment off. Caller holds the guard. False if it cannot be
// cut, in which case the caller must not write (the next record would merge
// into the fragment).
//
// ⛔ NEVER truncate() ON SPIFFS. Measured on the IDF v5.4.4 SPIFFS code
// (tools/spiffs_host/trunc.c, 2026-11-13): SPIFFS_ftruncate() reports
// success and the file still reads, but the NEXT append breaks it - reads then
// fail before the end of the file. It did so for 16-43 of 109 file sizes, all
// from ~330 KB up, with or without a remount in between and with plenty of
// free space. The first version of this fix cut fragments with truncate();
// on N4OPI's 512 KB log it would have broken the file at the first QSO after.
//
// So the cut is a rewrite, the same way delete and edit rewrite the log: copy
// the good bytes to qso.tmp, commit, remove the log, rename. That was 0
// damaged files in 418 cuts in the same test. It is admitted for a full copy;
// on a partition that cannot hold one, the fragment stays, nothing is
// appended after it, and the operator is told to download and clear.
static bool cut_pending_fragment(int *err)
{
    if (s_fragment_at < 0) return true;
    long sz = file_size(FILE_PATH);
    if (sz <= s_fragment_at && !s_fragment_nl) { s_fragment_at = -1; return true; }
    if (!spiffs_guard_reserve((size_t)s_fragment_at + 1)) {
        if (err) *err = ENOSPC;
        return false;
    }
    const char *TMP_PATH = "/spiffs/qso.tmp";
    FILE *in  = fopen(FILE_PATH, "r");
    FILE *out = in ? fopen(TMP_PATH, "w") : NULL;
    bool ok = (in && out);
    static EXT_RAM_BSS_ATTR char buf[2048];
    long left = s_fragment_at;
    while (ok && left > 0) {
        size_t want = left > (long)sizeof(buf) ? sizeof(buf) : (size_t)left;
        if (fread(buf, 1, want, in) != want || fwrite(buf, 1, want, out) != want) ok = false;
        left -= (long)want;
    }
    if (ok && s_fragment_nl && fputc('\n', out) == EOF) ok = false;   // "<EOR>junk", no newline
    if (in) fclose(in);
    if (out && !file_commit_close(out)) ok = false;
    if (ok) { remove(FILE_PATH); ok = (rename(TMP_PATH, FILE_PATH) == 0); }
    if (!ok) {
        if (err) *err = errno;
        remove(TMP_PATH);                  // the log itself was not touched
        return false;
    }
    ESP_LOGW(TAG, "cut a %ld B fragment of an unwritten record off %s",
             sz - s_fragment_at, FILE_PATH);
    s_fragment_at = -1;
    s_fragment_nl = false;
    return true;
}

// Append one record and commit it. Caller holds the guard and has reserved.
// No retry and no cut-back here: after a failed write the partition is in the
// state where more writes do damage, so the failure is recorded and the next
// admitted write cuts it. Returns false with *err set.
static bool append_record(const adif_qso_t *qso, long before, int *err)
{
    if (!cut_pending_fragment(err)) return false;
    errno = 0;
    FILE *f = fopen(FILE_PATH, "a");
    if (!f) { *err = errno; return false; }
    write_record(f, qso);
    errno = 0;
    if (file_commit_close(f)) return true;
    *err = errno;
    if (before >= 0 && file_size(FILE_PATH) != before) s_fragment_at = before;
    return false;
}

// ⚠ "LOG NEARLY FULL" - SAID BEFORE ANY REFUSAL, NOT AFTER.
//
// The partition cannot hold an unlimited log. Measured on the IDF v5.4.4
// SPIFFS code at this partition's geometry (host replay, 2026-11-13): SPIFFS's
// gc picks blocks by erase age, not by deleted pages, so the per-append index
// rewrites pile up as deleted pages it does not reclaim. With the reserve
// check, writes are refused from qso.adi 405-459 KB when the diag log is on
// flash (731-802 KB without it). Clearing the log restored full capacity in
// the replay, so "download, then clear" is the way out, and the operator has
// to hear about it before the first refusal.
//
// 300 KB is ~1,600 QSOs at N4OPI's 188 B/record, at least 100 KB (~500 QSOs)
// before the earliest measured refusal. Toasted on the first QSO above it each
// boot and every 25th after, so it is seen without nagging every contact.
#define ADIF_WARN_BYTES (300 * 1024)
static void warn_if_nearly_full(void)
{
    static int s_since_warn = -1;
    long sz = file_size(FILE_PATH);
    if (sz < ADIF_WARN_BYTES) return;
    if (s_since_warn >= 0 && ++s_since_warn < 25) return;
    s_since_warn = 0;
    ESP_LOGW(TAG, "QSO log is %ld KB - nearly full; download it and clear the "
                  "device log", sz / 1024);
    ui_toast("QSO log nearly full - download it (web UI), then clear it");
}

bool adif_log_record(const adif_qso_t *qso)
{
    if (!qso || !qso->their_call || !qso->their_call[0]) return false;
    if (!s_mounted) {
        // Was a silent return: a SPIFFS mount failure (or the unrecoverable
        // qso.tmp case in adif_log_init) dropped every QSO without a word.
        ESP_LOGE(TAG, "QSO with %s NOT logged - the log storage is not available "
                      "this boot (see the adif lines at boot)", qso->their_call);
        char msg[96];
        snprintf(msg, sizeof(msg), "QSO with %s NOT logged - log storage unavailable",
                 qso->their_call);
        ui_toast(msg);
        return false;
    }

    // ⛔ A LOGGER MUST NOT CLAIM A CONTACT IT DID NOT WRITE - AND MUST NOT
    // DAMAGE THE ONES IT ALREADY HAS.
    //
    // v1.26.2 checked ferror() and fclose() but not fsync(), and a full SPIFFS
    // reports a failed write ONLY through fsync() (util/file_commit.h). So
    // N4OPI's QSOs past 511,846 B were counted, logged as "Logged QSO #N" and
    // never written. And a failed append of a record over one page can corrupt
    // the file (util/spiffs_guard.h). Both are closed the same way: the write
    // is admitted before it starts, and the commit is checked after.
    //
    // ⛔ NOT "free the diag log and retry". The first version of this fix did
    // that; in the replay it pushed the log into the spare blocks and the next
    // failed append corrupted it. A refused QSO is reported; nothing retries.
    // Their State/province (#25 roster), when the caller did not give one: only
    // a callbook answer the hook already holds. A state worked out from the
    // call or the grid is NOT written - award.c works it out again on read,
    // and a guess stored in the log would travel with every upload.
    char state[8] = "";
    adif_qso_t q = *qso;
    if ((!q.their_state || !q.their_state[0]) && s_state_hook &&
        s_state_hook(q.their_call, state, sizeof state))
        q.their_state = state;
    qso = &q;

    int  err = 0;
    bool admitted = false, write_ok = false;
    spiffs_guard_take();
    // Under the guard: no other writer can move the end of the file now.
    long before = (s_fragment_at >= 0) ? s_fragment_at : file_size(FILE_PATH);
    admitted = spiffs_guard_reserve(ADIF_RECORD_MAX_BYTES);
    if (admitted) write_ok = append_record(qso, before, &err);
    spiffs_guard_give();

    if (!write_ok) {
        if (admitted)
            ESP_LOGE(TAG, "FAILED to log QSO with %s (%s) AFTER its reserve check "
                          "passed - the replay never produced this; the contact "
                          "is NOT saved", qso->their_call,
                     err ? strerror(err) : "no errno");
        else
            ESP_LOGE(TAG, "QSO with %s NOT logged - the log storage is full "
                          "(qso.adi %ld B). Download the log and clear it.",
                     qso->their_call, file_size(FILE_PATH));
        char msg[96];
        snprintf(msg, sizeof(msg), "QSO with %s NOT logged - log full: download it, then clear",
                 qso->their_call);
        ui_toast(msg);
        return false;                // do NOT count it, do NOT mirror it
    }
    warn_if_nearly_full();

/* A mutex that does not exist yet is not a reason to kill the device.
 * xSemaphoreTake(NULL) asserts inside FreeRTOS (queue.c:1709), which is an
 * abort() - and it fires from the HTTP task, because a browser that is already
 * open starts polling the moment the server binds, which can be before some
 * subsystem's init has run. Observed 7 times in this bench's capture history,
 * most recently 2026-09-06 about 100 ms after "HTTP server started".
 *
 * Failing safe is not merely tolerable here, it is CORRECT: if the mutex has
 * not been created then no other task can be inside the critical section
 * either, so running unlocked cannot race anything. spots.c, psk_rx.c,
 * update_check.c and ft8_status.c already guard this way; these did not. */
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_count++;
    cache_add(qso->their_call, freq_to_band(qso->freq_hz), qso->their_state, qso->their_grid);
    if (s_lock) xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "Logged QSO #%d: %s @ %.4f MHz (%s/%s)",
             s_count, qso->their_call,
             (double)qso->freq_hz / 1e6,
             qso->rst_sent ? qso->rst_sent : "?",
             qso->rst_rcvd ? qso->rst_rcvd : "?");

    sd_archive_mark_adif_dirty();  // re-mirror the ADIF file to SD if a card is in
    wsjtx_udp_qso(qso);            // F01: only a QSO that was really written
    return true;
}

int adif_log_count(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = s_count;
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

const char *adif_log_file_path(void)
{
    return FILE_PATH;
}

bool adif_log_contains_call(const char *call)
{
    if (!call || !call[0]) return false;
    uint32_t h = call_hash(call);
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    bool found = false;
    for (int i = 0; i < s_worked_count && !found; i++) {
        if (s_worked[i].hash == h && strcmp(s_worked[i].call, call) == 0) found = true;
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return found;
}

bool adif_log_contains_call_on_band(const char *call, uint32_t freq_hz)
{
    if (!call || !call[0]) return false;
    const char *band = freq_to_band(freq_hz);
    // Unknown band (freq 0: no QMX / CAT not up - e.g. FT8 simulation mode):
    // fall back to a call-only match instead of returning false. Returning
    // false made "Never auto-call worked-before" silently pass EVERYONE whenever the
    // frequency was unreadable - observed in sim mode as the same phantom
    // being worked and logged back-to-back with the filter checked. Matching
    // any band is the conservative direction for a filter whose job is
    // avoiding duplicates.
    bool any_band = (band[0] == '\0');
    uint32_t h = call_hash(call);
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    bool found = false;
    for (int i = 0; i < s_worked_count && !found; i++) {
        if (s_worked[i].hash != h) continue;
        if (strcmp(s_worked[i].call, call) == 0 &&
            (any_band || strcmp(s_worked[i].band, band) == 0)) found = true;
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return found;
}

int adif_log_worked_snapshot(int start, adif_worked_pair_t *out, int max, uint32_t *epoch)
{
    int n = 0;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    if (epoch) *epoch = s_worked_epoch;
    for (int i = start; i >= 0 && i < s_worked_count && n < max; i++, n++) {
        memcpy(out[n].call, s_worked[i].call, sizeof out[n].call);
        memcpy(out[n].band, s_worked[i].band, sizeof out[n].band);
        memcpy(out[n].state, s_worked[i].state, sizeof out[n].state);
        memcpy(out[n].grid, s_worked[i].grid, sizeof out[n].grid);
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

bool adif_log_get_record(int idx, char *out, size_t out_sz)
{
    if (!s_mounted || idx < 0 || !out || out_sz == 0) return false;

    FILE *f = fopen(FILE_PATH, "r");
    if (!f) return false;

    char line[1024];
    bool found = false;
    int  rec_idx = -1;  // -1 = header line not yet consumed
    while (fgets(line, sizeof(line), f)) {
        if (rec_idx < 0) { rec_idx = 0; continue; }  // skip the <EOH> header line
        if (rec_idx == idx) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
            strncpy(out, line, out_sz - 1);
            out[out_sz - 1] = '\0';
            found = true;
            break;
        }
        rec_idx++;
    }

    fclose(f);
    return found;
}

// A station worked twice during one activation counts ONCE toward POTA's
// 10-QSO (SOTA's 4-QSO) minimum, no matter the band or mode - the rule
// exists to prove contact with N different people, not to reward working
// the same one repeatedly. This was NOT applied before (Eric, GitHub
// issue): the raw record count let a duplicate inflate the number the
// device shows, so "10 contacts logged, park activated" could read true on
// screen while POTA.app credited 9 and the activation failed on upload -
// exactly what he reported (two QSOs with KO4JON, device said 10, POTA
// credited 9, one short). Deliberately callsign-only, not
// callsign+band/mode: that is the conservative direction - it can only ever
// show a number LESS THAN OR EQUAL to what POTA would credit, never claim
// activation early the way the old count could. If a future report shows
// POTA crediting the same station twice on different bands, this needs
// revisiting; until then, a missing extra credit is a far smaller error
// than the one Eric hit.
#define ADIF_ACT_MAX_TRACKED 512   // stations tracked for dedup; past this,
                                   // still counted, just not re-checked -
                                   // a >512-unique-station activation isn't
                                   // a realistic field session

/* #263 - the ONE completeness walk. See adif_log.h for why it is not two.
 *
 * Runs on whichever task asked (httpd for the endpoint, taskLVGL for the
 * Activation modal): one buffered read of a file measured at ~6 ms for a few
 * hundred records, no allocation, and the caller owns the problem array. */
void adif_log_check(bool activating, adif_log_check_t *out,
                    adif_log_problem_t *problems, int max_problems)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->total = adif_log_count();
    if (!s_mounted) return;

    FILE *f = fopen(FILE_PATH, "r");
    if (!f) return;

    char line[1024];
    int  rec = -1;
    bool header_done = false;
    while (fgets(line, sizeof(line), f)) {
        if (!header_done) { header_done = true; continue; }
        if (!line[0] || line[0] == '\n') continue;
        rec++;
        out->checked++;

        char call[24] = "", date[16] = "", tm[12] = "", band[12] = "",
             mode[12] = "", stn[24] = "", mysig[24] = "", sig[24] = "";
        adif_log_extract_field(line, "CALL",             call,  sizeof(call));
        adif_log_extract_field(line, "QSO_DATE",         date,  sizeof(date));
        adif_log_extract_field(line, "TIME_ON",          tm,    sizeof(tm));
        adif_log_extract_field(line, "BAND",             band,  sizeof(band));
        adif_log_extract_field(line, "MODE",             mode,  sizeof(mode));
        adif_log_extract_field(line, "STATION_CALLSIGN", stn,   sizeof(stn));
        adif_log_extract_field(line, "MY_SIG_INFO",      mysig, sizeof(mysig));
        adif_log_extract_field(line, "SIG_INFO",         sig,   sizeof(sig));

        adif_check_fields_t fl = {
            .call = call, .qso_date = date, .time_on = tm, .band = band,
            .mode = mode, .station_call = stn,
            .my_sig_info = mysig, .sig_info = sig,
        };
        uint32_t bad = adif_check_record(&fl, activating);
        if (!bad) continue;

        out->all_flags |= bad;
        out->with_problems++;
        if (problems && out->listed < max_problems) {
            adif_log_problem_t *e = &problems[out->listed++];
            e->idx   = rec;
            e->flags = bad;
            snprintf(e->call, sizeof(e->call), "%s", call[0] ? call : "(none)");
        }
    }
    fclose(f);
}

int adif_log_count_activation(const char *sig_info)
{
    if (!s_mounted || !sig_info || !sig_info[0]) return 0;

    // One pass over the file. Deliberately NOT a loop over
    // adif_log_get_record(), which reopens and re-scans the file per record -
    // that is O(n^2) file I/O on SPIFFS for a number shown on a modal.
    FILE *f = fopen(FILE_PATH, "r");
    if (!f) return 0;

    char needle[32];
    snprintf(needle, sizeof(needle), "<MY_SIG_INFO:%u>%s", (unsigned)strlen(sig_info), sig_info);

    /* ⛔⛔ TODAY'S UTC DAY ONLY. THIS COUNTED EVERY CONTACT EVER LOGGED
     * AGAINST THE REFERENCE.
     *
     * Bruce N9JCV, 2026-10-23: he activated US-0986, came back another day and
     * activated it again, and the panel opened showing 39 contacts and
     * "activated" before he had made one. "It seems like it is using my past
     * historical activations in this window to display the counts and status."
     *
     * He is right, and the number was not merely stale - it was ANSWERING THE
     * WRONG QUESTION. The panel exists to say "can I go home yet", and POTA
     * decides that per UTC DAY: ten contacts today activates the park today,
     * and yesterday's ten do not carry over. A count that spans days tells an
     * operator he is finished when he has not started.
     *
     * ⚠ UTC, not local, and that is not a detail - it is the whole point. A
     * US activator working an evening session is already into the next UTC day,
     * so a local-midnight boundary would split one sitting in half and join
     * two others. The log writes QSO_DATE from gmtime_r (see adif_log_append),
     * so comparing against a gmtime_r of now is the same clock on both sides.
     *
     * ⚠ A record with no QSO_DATE is COUNTED, as records with no CALL already
     * are. Over-counting by one is a number an operator can argue with; losing
     * a contact he really made is not. */
    char today[9] = "";
    {
        time_t now = time(NULL);
        struct tm tmv;
        gmtime_r(&now, &tmv);
        /* Before the clock is set the year reads 1970, and every record would
         * then fail to match - which would show zero and look like a lost log.
         * Leave `today` empty in that case and count everything, as before. */
        if (tmv.tm_year + 1900 >= 2020)
            strftime(today, sizeof(today), "%Y%m%d", &tmv);
    }

    // Heap (PSRAM), never the stack: this runs from activation_modal.c's
    // refresh() on taskLVGL, which CLAUDE.md already documents as having
    // only ~8 KB - a 512*16 array would be a guaranteed stack-protection
    // fault, not a maybe.
    char (*seen)[ADIF_CALL_MAX] =
        heap_caps_malloc((size_t)ADIF_ACT_MAX_TRACKED * ADIF_CALL_MAX, MALLOC_CAP_SPIRAM);
    int seen_n = 0;

    char line[1024];
    int  n = 0;
    bool header_done = false;
    while (fgets(line, sizeof(line), f)) {
        if (!header_done) { header_done = true; continue; }   // <EOH>
        // Case-insensitive because a config import or a hand-edited log may
        // carry a differently-cased reference than the one being counted.
        const char *p = line;
        size_t nl = strlen(needle);
        bool hit = false;
        for (; *p; p++) {
            if (strncasecmp(p, needle, nl) == 0) { hit = true; break; }
        }
        if (!hit) continue;

        /* Wrong UTC day - a different activation of the same reference. */
        if (today[0]) {
            char qdate[12];
            if (adif_log_extract_field(line, "QSO_DATE", qdate, sizeof(qdate))
                && strcmp(qdate, today) != 0) {
                continue;
            }
        }

        char call[ADIF_CALL_MAX];
        if (!seen || !adif_log_extract_field(line, "CALL", call, sizeof(call))) {
            n++;   // no CALL field, or the tracking buffer didn't allocate -
            continue;  // over-counting one record is safer than losing it
        }

        bool dup = false;
        for (int i = 0; i < seen_n; i++) {
            if (strcasecmp(seen[i], call) == 0) { dup = true; break; }
        }
        if (dup) continue;

        n++;
        if (seen_n < ADIF_ACT_MAX_TRACKED) {
            strcpy(seen[seen_n], call);   // call[] and seen[][] are both
            seen_n++;                    // ADIF_CALL_MAX, already NUL-terminated
        }
    }
    if (seen) free(seen);
    fclose(f);
    return n;
}

/* Case-insensitive strstr - ADIF tags are conventionally upper case but the
 * spec does not require it, and a record we wrote is not the only record this
 * could ever be asked to edit. */
static char *strcasestr_local(char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, n) == 0) return p;
    }
    return NULL;
}

/* Replace, add or remove ONE field in ONE logged record.
 *
 * Gyula HA3HZ: the web log viewer is called "View / edit log" and the report
 * column looked editable, but nothing could be changed - only whole-record
 * delete existed. If a field looks editable it must edit, and correcting a value
 * by hand is a fair thing to want in a log.
 *
 * value == NULL or "" REMOVES the field. That matters here rather than being a
 * convenience: an absent RST is the honest representation of "never exchanged"
 * (v1.3.4 deliberately stopped writing a fabricated "599"), so the operator must
 * be able to get back to absent, not just to some other number.
 *
 * Same temp-file-and-rename walk as adif_log_delete_record(), including the
 * fsync before rename that CLAUDE.md requires. Deliberately does NOT touch the
 * QRZ/eQSL/LoTW upload cursors: an edit does not change how many records have
 * been uploaded, and rewinding a cursor to "correct" a remote copy would
 * re-upload the entire log. The remote copy of an already-uploaded QSO stays as
 * it was - the caller is responsible for saying so.
 */
static bool set_field_admitted(int idx, const char *field, const char *value)
{
    if (!s_mounted || idx < 0 || !field || !field[0]) return false;
    if (!cut_pending_fragment(NULL)) return false;   // see s_fragment_at
    size_t flen = strlen(field);
    if (flen > 24) return false;

    const char *TMP_PATH = "/spiffs/qso.tmp";
    FILE *in = fopen(FILE_PATH, "r");
    if (!in) return false;
    FILE *out = fopen(TMP_PATH, "w");
    if (!out) { fclose(in); return false; }

    char open_tag[32];
    snprintf(open_tag, sizeof(open_tag), "<%s:", field);

    char line[1024];
    int  rec = -1;
    bool edited = false;
    while (fgets(line, sizeof(line), in)) {
        if (rec < 0) { fputs(line, out); rec = 0; continue; }   /* header */
        if (rec != idx) { fputs(line, out); rec++; continue; }

        /* Rebuild this one record: copy it, dropping any existing instance of
         * the field, then append the new one before <EOR>. Working on a copy
         * keeps the parse simple and the original intact if anything fails. */
        char rebuilt[1024];
        size_t o = 0;
        const char *p = line;
        while (*p) {
            if (*p == '<' && strncasecmp(p, open_tag, flen + 2) == 0) {
                /* <FIELD:len>value - skip the tag AND its len bytes of value. */
                const char *colon = p + flen + 2;
                int vlen = atoi(colon);
                const char *gt = strchr(colon, '>');
                if (!gt || vlen < 0) break;            /* malformed - bail out */
                p = gt + 1 + vlen;
                while (*p == ' ') p++;                 /* and its separator */
                continue;
            }
            if (o + 1 >= sizeof(rebuilt)) break;
            rebuilt[o++] = *p++;
        }
        rebuilt[o] = '\0';

        /* Strip the trailing <EOR> (and any whitespace) so the new field goes
         * before it, which is what makes the record still parse. */
        char *eor = strcasestr_local(rebuilt, "<EOR>");
        if (!eor) { fputs(line, out); rec++; continue; }   /* not a record */
        *eor = '\0';

        char newrec[1200];
        if (value && value[0]) {
            snprintf(newrec, sizeof(newrec), "%s<%s:%u>%s <EOR>\n",
                     rebuilt, field, (unsigned)strlen(value), value);
        } else {
            snprintf(newrec, sizeof(newrec), "%s<EOR>\n", rebuilt);
        }
        fputs(newrec, out);
        edited = true;
        rec++;
    }
    fclose(in);

    /* ⛔ Verify the rewrite BEFORE committing it - the same rule, and the same
     * bug, as adif_log_delete_record() carried until v1.9.5: `edited` is set
     * purely from the READ side, so a write that failed partway (SPIFFS
     * returns ENOSPC on this filesystem even with free space; see CLAUDE.md)
     * would have deleted the good log and renamed a truncated temp over it
     * while still reporting success. This path is no longer only used for the
     * occasional report correction - it is how a Park-to-Park reference gets
     * added to a whole activation's worth of QSOs - so it gets the same
     * treatment rather than waiting to be reported. */
    // file_commit_close(): fsync()'s return is the only report of a full
    // SPIFFS. Checking ferror() after it, as this did, never saw that failure.
    bool write_ok = file_commit_close(out);

    if (!edited || !write_ok) {
        remove(TMP_PATH);
        if (edited && !write_ok) {
            ESP_LOGE(TAG, "set_field: rewrite failed (storage full?) - original log left untouched");
            ui_toast("Edit failed - storage full? Log unchanged");
        }
        return false;
    }
    remove(FILE_PATH);
    if (rename(TMP_PATH, FILE_PATH) != 0) {
        ESP_LOGE(TAG, "set_field: rename %s -> %s failed", TMP_PATH, FILE_PATH);
        ui_toast("Edit failed - could not replace the log file");
        return false;
    }

    ESP_LOGI(TAG, "QSO #%d: %s = '%s'", idx, field, value ? value : "(removed)");
    sd_archive_mark_adif_dirty();
    return true;
}

// Delete MANY records in ONE rewrite (#325).
//
// ⛔ Do not implement a multi-delete as a loop over adif_log_delete_record().
// That was the original shape and it is O(N²): each call rewrites the whole
// file, so removing 500 of 525 records measured **0.25 deletions/second** on
// the dev bench - about half an hour, and ~46 MB of SPIFFS writes on the
// partition that also holds the LoTW private key. The caller ran it on
// taskLVGL too, so the UI was dead throughout and the operator saw a device
// that looked crashed ("I pressed Sure? then nothing happens.... for like
// 2min?"). This does one pass instead, and the cost is the same as deleting
// one record.
//
// `want_gone(idx, raw, ctx)` decides per record. Returns how many were removed,
// or -1 on failure with the log left untouched.
//
// ⚠ Still not for taskLVGL: one rewrite of a large log is hundreds of ms.
static int delete_matching_admitted(bool (*want_gone)(int idx, const char *raw, void *ctx),
                                    void *ctx)
{
    if (!s_mounted || !want_gone) return -1;
    if (!cut_pending_fragment(NULL)) return -1;   // see s_fragment_at

    const char *TMP_PATH = "/spiffs/qso.tmp";
    FILE *in = fopen(FILE_PATH, "r");
    if (!in) { ESP_LOGE(TAG, "batch delete: could not open %s (errno %d)", FILE_PATH, errno); return -1; }
    FILE *out = fopen(TMP_PATH, "w");
    if (!out && errno == ENOSPC) {
        // Same live self-heal as the single-record path above.
        // gc before check - see adif_log_init(): a full partition cannot
        // write a repair, so check() first is a no-op on exactly the
        // condition that brought us here.
        panic_hook_crumb_enter("spiffs:batchdel-gc");
        esp_spiffs_gc("storage", 65536);
        esp_spiffs_check("storage");
        panic_hook_crumb_exit();
        out = fopen(TMP_PATH, "w");
    }
    if (!out) {
        ESP_LOGE(TAG, "batch delete: could not open %s for write (errno %d)", TMP_PATH, errno);
        fclose(in);
        return -1;
    }

    char line[1024];
    int  rec = -1;
    int  removed = 0;
    // Cursors must follow every deletion that sits BELOW them - same rule as
    // the single delete, counted as we go rather than applied per record.
    int  removed_below_qrz = 0, removed_below_eqsl = 0, removed_below_lotw = 0;
    int  removed_below_cl = 0;
    // ⛔ NOT settings_load_all() - that is a multi-kilobyte struct on the
    // stack and this runs on a small worker task. Doing it the obvious way
    // crashed adif_delt with a Stack protection fault (2026-09-06); see the
    // task-stack section in CLAUDE.md, which this is now another instance of.
    uint32_t cur_qrz = 0, cur_eqsl = 0, cur_lotw = 0, cur_cl = 0;
    settings_get_upload_cursors(&cur_qrz, &cur_eqsl, &cur_lotw, &cur_cl);

    while (fgets(line, sizeof(line), in)) {
        if (rec < 0) { fputs(line, out); rec = 0; continue; }   // keep header
        if (want_gone(rec, line, ctx)) {
            removed++;
            if ((uint32_t)rec < cur_qrz)  removed_below_qrz++;
            if ((uint32_t)rec < cur_eqsl) removed_below_eqsl++;
            if ((uint32_t)rec < cur_lotw) removed_below_lotw++;
            if ((uint32_t)rec < cur_cl)   removed_below_cl++;
        } else {
            fputs(line, out);
        }
        rec++;
    }
    fclose(in);

    // file_commit_close(): fsync()'s return is the only report of a full
    // SPIFFS. Checking ferror() after it, as this did, never saw that failure.
    bool write_ok = file_commit_close(out);

    if (!write_ok) {
        remove(TMP_PATH);
        ESP_LOGE(TAG, "batch delete: rewrite failed (storage full?) - log left untouched");
        ui_toast("Delete failed - storage full? Log unchanged");
        return -1;
    }
    if (removed == 0) { remove(TMP_PATH); return 0; }   // nothing matched

    remove(FILE_PATH);
    if (rename(TMP_PATH, FILE_PATH) != 0) {
        ESP_LOGE(TAG, "batch delete: rename %s -> %s failed", TMP_PATH, FILE_PATH);
        ui_toast("Delete failed - could not replace the log file");
        return -1;
    }

    if (removed_below_qrz)  settings_set_qrz_uploaded_n(cur_qrz   - removed_below_qrz);
    if (removed_below_eqsl) settings_set_eqsl_uploaded_n(cur_eqsl - removed_below_eqsl);
    if (removed_below_lotw) settings_set_lotw_uploaded_n(cur_lotw - removed_below_lotw);
    // Cloudlog (#171) arrived after this path was written and was never added
    // here, so a delete below its cursor made it skip a record that had not
    // been sent. Same class as the three above.
    if (removed_below_cl)   settings_set_cloudlog_uploaded_n(cur_cl - removed_below_cl);

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_count        = 0;
    s_worked_count = s_idx_count;   // keep the card-index pairs
    s_worked_epoch++;
    if (s_lock) xSemaphoreGive(s_lock);
    load_from_file();

    ESP_LOGI(TAG, "batch delete: removed %d record(s) in one rewrite (%d remain)", removed, s_count);
    sd_archive_mark_adif_dirty();
    return removed;
}

static bool delete_record_admitted(int idx)
{
    // Every early return here used to be silent - the caller (adif_view_modal)
    // only ever knew "failed", never WHY, and neither did anyone reading the
    // log afterwards. Found necessary in practice: a delete attempt that
    // logged plain "delete record #N failed" with none of these lines firing
    // means the failure is at fopen(TMP_PATH), which this file had zero
    // visibility into until now.
    if (!s_mounted) { ESP_LOGE(TAG, "delete record #%d: log not mounted", idx); return false; }
    if (idx < 0)    { ESP_LOGE(TAG, "delete record #%d: negative index", idx); return false; }
    if (!cut_pending_fragment(NULL)) return false;   // see s_fragment_at

    // Rewrite the file to a temp, skipping record idx (line-oriented: header
    // first, then one record per line - same walk as adif_log_get_record).
    const char *TMP_PATH = "/spiffs/qso.tmp";
    FILE *in = fopen(FILE_PATH, "r");
    if (!in) { ESP_LOGE(TAG, "delete record #%d: could not open %s for read (errno %d)", idx, FILE_PATH, errno); return false; }
    FILE *out = fopen(TMP_PATH, "w");
    if (!out && errno == ENOSPC) {
        // Live self-heal, not just a boot-time one: a unit whose SPIFFS has
        // accumulated orphaned/inconsistent blocks (see adif_log_init()'s
        // esp_spiffs_check()/esp_spiffs_gc() and its comment for the field
        // case this came from) reports ENOSPC on a write this small even
        // mid-session, and making the operator reboot just to delete one
        // record is a bad answer when the fix is two function calls. Repair
        // AND actively reclaim (check() alone fixes consistency but does not
        // promise to free space - field-tested 2026-08-25: it reported
        // success and the retry still hit ENOSPC until gc() was added too),
        // then retry once.
        size_t t0 = 0, u0 = 0, t1 = 0, u1 = 0;
        esp_spiffs_info("storage", &t0, &u0);
        // gc BEFORE check - see adif_log_init(). A repair is a write, and
        // ENOSPC is precisely the state in which it cannot land.
        panic_hook_crumb_enter("spiffs:delrec-gc");
        esp_err_t gc  = esp_spiffs_gc("storage", 65536);
        esp_err_t chk = esp_spiffs_check("storage");
        panic_hook_crumb_exit();
        esp_spiffs_info("storage", &t1, &u1);
        ESP_LOGW(TAG, "delete record #%d: %s ENOSPC on open - check=%s gc=%s, "
                      "used %zuKB/%zuKB -> %zuKB/%zuKB, retrying once",
                 idx, TMP_PATH, esp_err_to_name(chk), esp_err_to_name(gc),
                 u0 / 1024, t0 / 1024, u1 / 1024, t1 / 1024);
        out = fopen(TMP_PATH, "w");
    }
    if (!out) {
        ESP_LOGE(TAG, "delete record #%d: could not open %s for write (errno %d)", idx, TMP_PATH, errno);
        fclose(in);
        return false;
    }

    char line[1024];
    int  rec = -1;         // -1 = header line pending
    bool removed = false;
    while (fgets(line, sizeof(line), in)) {
        if (rec < 0) { fputs(line, out); rec = 0; continue; }   // keep header
        if (rec == idx) { removed = true; rec++; continue; }    // skip = delete
        fputs(line, out);
        rec++;
    }
    fclose(in);

    // ⛔ SAME RULE AS LOGGING A QSO: do not act on a write that may not have
    // happened. This used to skip straight to fflush/fsync/close with none of
    // their results checked, then delete the GOOD file and rename the temp
    // one over it regardless - so a write that silently failed partway
    // (SPIFFS ENOSPC-despite-free-space is a documented case on this
    // filesystem; see CLAUDE.md) would have replaced the real log with a
    // truncated one while `removed` (set purely from the READ side above)
    // still reported success. Reported as "the delete UI runs through its
    // whole motion but the record is still there afterwards" - which is
    // consistent with the rewrite failing and the ORIGINAL file therefore
    // being left alone by the fixed code below, not with anything on the
    // read/index side (the confirm bar's own preview text, built from the
    // same index, was never reported wrong).
    // file_commit_close(): fsync()'s return is the only report of a full
    // SPIFFS. Checking ferror() after it, as this did, never saw that failure.
    bool write_ok = file_commit_close(out);

    if (!removed || !write_ok) {
        remove(TMP_PATH);
        if (removed && !write_ok) {
            ESP_LOGE(TAG, "delete record #%d: rewrite failed (storage full?) - original log left untouched", idx);
            ui_toast("Delete failed - storage full? Log unchanged");
        }
        return false;
    }
    remove(FILE_PATH);
    if (rename(TMP_PATH, FILE_PATH) != 0) {
        ESP_LOGE(TAG, "delete: rename %s -> %s failed", TMP_PATH, FILE_PATH);
        ui_toast("Delete failed - could not replace the log file");
        return false;
    }

    // Upload cursors are counts into the record sequence: a deletion BELOW a
    // cursor shifts every later record down one, so the cursor must follow.
    // A deletion at/after the cursor is a not-yet-uploaded record - no shift.
    // The narrow accessor, not settings_load_all() into a qmx_settings_t on
    // this stack (see settings.c). Cloudlog (#171) was missing here.
    uint32_t cq = 0, ce = 0, cl = 0, cc = 0;
    settings_get_upload_cursors(&cq, &ce, &cl, &cc);
    if ((uint32_t)idx < cq) settings_set_qrz_uploaded_n(cq - 1);
    if ((uint32_t)idx < ce) settings_set_eqsl_uploaded_n(ce - 1);
    if ((uint32_t)idx < cl) settings_set_lotw_uploaded_n(cl - 1);
    if ((uint32_t)idx < cc) settings_set_cloudlog_uploaded_n(cc - 1);

    // Rebuild count + worked cache from the rewritten file (the deleted
    // record may have been the only QSO with that call/band).
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_count        = 0;
    s_worked_count = s_idx_count;   // keep the card-index pairs
    s_worked_epoch++;
    if (s_lock) xSemaphoreGive(s_lock);
    load_from_file();

    ESP_LOGI(TAG, "Deleted QSO record #%d (%d remain)", idx, s_count);
    sd_archive_mark_adif_dirty();   // re-mirror the edited file to SD
    return true;
}

void adif_log_clear(void)
{
    s_fragment_at = -1;   // the whole file goes; nothing left to cut
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_count       = 0;
    s_worked_count = s_idx_count;   // the archive is still on the card
    s_worked_epoch++;
    if (s_lock) xSemaphoreGive(s_lock);

    spiffs_guard_take();
    remove(FILE_PATH);
    // The remove frees whole blocks, so this reservation is expected to pass.
    // The header is written even if it does not: a log with no header line
    // would have its first record read as the header, and a new file holds
    // nothing a failed write could damage.
    if (!spiffs_guard_reserve(0))
        ESP_LOGE(TAG, "clear: storage still full after removing the log");
    FILE *f = fopen(FILE_PATH, "w");
    if (f) { write_header(f); if (!file_commit_close(f)) ESP_LOGE(TAG, "clear: header write failed"); }
    else   ESP_LOGE(TAG, "clear: cannot create %s (%s)", FILE_PATH, strerror(errno));
    spiffs_guard_give();

    // The QRZ/eQSL/LoTW upload cursors are record counts into this log; with
    // the log gone they must go back to 0 or every QSO logged after the clear
    // sits below the stale cursor and silently never uploads.
    settings_set_qrz_uploaded_n(0);
    settings_set_eqsl_uploaded_n(0);
    settings_set_lotw_uploaded_n(0);
    settings_set_cloudlog_uploaded_n(0);   // #171 - was missing here
    ESP_LOGI(TAG, "ADIF log cleared");
}

// Case-insensitive substring search over a bounded, read-only buffer. Not
// strstr_local() above - that one wants a mutable char* for its other
// caller and this one is read-only end to end, including the caller's
// const char *adif_text.
static const char *find_ci(const char *hay, const char *hay_end, const char *needle)
{
    size_t nlen = strlen(needle);
    if ((size_t)(hay_end - hay) < nlen) return NULL;
    for (const char *p = hay; p + nlen <= hay_end; p++) {
        if (strncasecmp(p, needle, nlen) == 0) return p;
    }
    return NULL;
}

// Restore records from a raw ADIF file - Randy N4OPI, after a clean
// erase-and-reinstall: he had downloaded his log first but found no way to
// get the worked-station history back onto the device, only overwrite it
// (the existing config import explicitly does NOT touch the QSO log; see
// its own header comment). This is that missing other half.
//
// The imported file is treated as UNTRUSTED input in one specific way: an
// external tool (WSJT-X, ADIFMaster, or a spreadsheet round-trip) is free to
// pretty-print one record across several lines, while everything else in
// this module assumes one record per line (see load_from_file()'s own
// comment). So each record is read as a whole blob between <EOR> markers,
// stripped of embedded newlines, and rewritten as a single line before it
// ever reaches this file - the SAME normalisation adif_log_record() already
// produces, just arriving from outside instead of from a live QSO.
//
// Deduplicated against the CURRENT log by CALL+QSO_DATE+TIME_ON before
// writing, so re-importing the same file twice (or importing a file that
// overlaps what a partial earlier import already restored) is a no-op for
// the overlapping records rather than a second copy of them.
int adif_log_import(const char *adif_text)
{
    adif_import_result_t discard;
    return adif_log_import_ex(adif_text, &discard);
}

static int import_ex_admitted(const char *adif_text, adif_import_result_t *res)
{
    adif_import_result_t local;
    if (!res) res = &local;
    memset(res, 0, sizeof(*res));

    if (!s_mounted || !adif_text) return -1;
    if (!cut_pending_fragment(NULL)) return -1;   // see s_fragment_at

    size_t total_len = strlen(adif_text);
    const char *end = adif_text + total_len;

    // Skip the IMPORTED file's own header if it has one. Headerless input
    // (e.g. a handful of records pasted without the <ADIF_VER.../<EOH>
    // preamble) is accepted too - the loop below just starts at the top.
    const char *cursor = adif_text;
    const char *eoh = find_ci(adif_text, end, "<eoh>");
    if (eoh) cursor = eoh + 5;

    // Snapshot every CALL+QSO_DATE+TIME_ON already in the log, once, so each
    // imported record is checked against it in memory rather than re-reading
    // the file from disk per candidate. Sized to the current count with a
    // little slack; a record beyond the cap just risks an occasional
    // duplicate rather than failing the whole import.
    typedef struct { char call[ADIF_CALL_MAX]; char date[9]; char time[7]; } key_t;
    int cap = s_count + 64;
    key_t *existing = heap_caps_malloc(sizeof(key_t) * cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int n_existing = 0;
    if (existing) {
        FILE *rf = fopen(FILE_PATH, "r");
        if (rf) {
            char line[512];
            while (n_existing < cap && fgets(line, sizeof(line), rf)) {
                if (!strstr(line, "<EOR>")) continue;
                key_t *k = &existing[n_existing];
                if (!adif_log_extract_field(line, "CALL", k->call, sizeof(k->call))) continue;
                if (!adif_log_extract_field(line, "QSO_DATE", k->date, sizeof(k->date))) k->date[0] = '\0';
                if (!adif_log_extract_field(line, "TIME_ON", k->time, sizeof(k->time))) k->time[0] = '\0';
                n_existing++;
            }
            fclose(rf);
        }
    }

    long before = file_size(FILE_PATH);   // cut back here if the import fails
    FILE *f = fopen(FILE_PATH, "a");
    if (!f) {
        ESP_LOGE(TAG, "ADIF import: cannot open %s for append", FILE_PATH);
        if (existing) free(existing);
        return -1;
    }

    int added = 0;
    char norm[512];

    while (cursor < end) {
        const char *eor = find_ci(cursor, end, "<eor>");
        if (!eor) break;

        // Normalise the blob [cursor, eor) into one line: newlines become
        // spaces (ADIF fields are self-delimiting by their <NAME:len> prefix,
        // so collapsing the layout around them changes nothing a parser
        // reads), leading whitespace trimmed, then <EOR>\n appended - the
        // exact shape adif_log_record() itself writes.
        const char *p = cursor;
        while (p < eor && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
        size_t blen = (size_t)(eor - p);
        res->found++;
        if (blen == 0 || blen >= sizeof(norm) - 8) {
            // Too long to hold as one record. Counted, never silently dropped:
            // a skipped record reported as "already in the log" is a false
            // statement about someone's log.
            if (blen) res->unreadable++;
            cursor = eor + 5;
            continue;
        }
        size_t w = 0;
        for (size_t i = 0; i < blen; i++) {
            char c = p[i];
            norm[w++] = (c == '\r' || c == '\n') ? ' ' : c;
        }
        norm[w] = '\0';
        cursor = eor + 5;   // past "<eor>"

        if (!strchr(norm, '<')) { res->unreadable++; continue; }   // nothing tagged

        char call[ADIF_CALL_MAX], date[9], time_on[7], band[ADIF_BAND_MAX], freq_str[16];
        if (!adif_log_extract_field(norm, "CALL", call, sizeof(call))) { res->unreadable++; continue; }  // no call to key on
        if (!adif_log_extract_field(norm, "QSO_DATE", date, sizeof(date))) date[0] = '\0';
        if (!adif_log_extract_field(norm, "TIME_ON", time_on, sizeof(time_on))) time_on[0] = '\0';

        bool dup = false;
        for (int i = 0; i < n_existing; i++) {
            if (strcmp(existing[i].call, call) == 0 &&
                strcmp(existing[i].date, date) == 0 &&
                strcmp(existing[i].time, time_on) == 0) { dup = true; break; }
        }
        if (dup) { res->duplicate++; continue; }

        fprintf(f, "%s<EOR>\n", norm);

        if (!adif_log_extract_field(norm, "BAND", band, sizeof(band))) {
            band[0] = '\0';
            if (adif_log_extract_field(norm, "FREQ", freq_str, sizeof(freq_str))) {
                strncpy(band, freq_to_band((uint32_t)(atof(freq_str) * 1e6)), sizeof(band) - 1);
                band[sizeof(band) - 1] = '\0';
            }
        }
        char st[8], gr[12];
        if (!adif_log_extract_field(norm, "STATE", st, sizeof st)) st[0] = '\0';
        if (!adif_log_extract_field(norm, "GRIDSQUARE", gr, sizeof gr)) gr[0] = '\0';
        cache_add(call, band, st, gr);
        added++;
        res->added++;

        // Also guard against a duplicate appearing TWICE within this same
        // import (a file concatenated from two exports, say), not just
        // against what was already on the device.
        if (existing && n_existing < cap) {
            strncpy(existing[n_existing].call, call, sizeof(existing[n_existing].call) - 1);
            existing[n_existing].call[sizeof(existing[n_existing].call) - 1] = '\0';
            strncpy(existing[n_existing].date, date, sizeof(existing[n_existing].date) - 1);
            existing[n_existing].date[sizeof(existing[n_existing].date) - 1] = '\0';
            strncpy(existing[n_existing].time, time_on, sizeof(existing[n_existing].time) - 1);
            existing[n_existing].time[sizeof(existing[n_existing].time) - 1] = '\0';
            n_existing++;
        }
    }

    bool write_ok = file_commit_close(f);
    if (existing) free(existing);

    if (!write_ok) {
        // All or nothing: a partial import would leave a cut-off record at
        // the end for the next QSO to run into, and a count the operator
        // cannot reconcile with the file they imported.
        // No truncate here: after a failed write the partition is in the
        // state where more writes do damage (util/spiffs_guard.h). Remember
        // where the good log ends; the next admitted write cuts it back, and
        // the count stays at what it was before the import.
        if (before >= 0 && file_size(FILE_PATH) != before && s_fragment_at < 0)
            s_fragment_at = before;
        ESP_LOGE(TAG, "ADIF import: write failed AFTER its reserve check passed - "
                      "none of the %d record(s) are kept; the log is cut back to "
                      "%ld B on the next write", added, before);
        return -1;
    }

    if (added > 0) {
        if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
        s_count += added;
        if (s_lock) xSemaphoreGive(s_lock);
        sd_archive_mark_adif_dirty();
    }
    ESP_LOGI(TAG, "ADIF import: %d found, %d added, %d duplicate, %d unreadable; log now has %d",
             res->found, res->added, res->duplicate, res->unreadable, s_count);
    return added;
}

/* ---- update mode: let an import carry a CORRECTION ------------------------
 *
 * See adif_log.h for why. The keys of every readable record in the incoming
 * text are collected once, the stale versions are removed in ONE rewrite, and
 * then the ordinary add-only import runs - by which point nothing matches, so
 * every corrected record lands as a normal append. */

typedef struct { char call[ADIF_CALL_MAX]; char date[9]; char time[7]; } imp_key_t;
typedef struct { imp_key_t *k; int n; } imp_keyset_t;

static bool key_in_set(const imp_keyset_t *ks, const char *call, const char *date, const char *time_on)
{
    for (int i = 0; i < ks->n; i++)
        if (strcmp(ks->k[i].call, call) == 0 &&
            strcmp(ks->k[i].date, date) == 0 &&
            strcmp(ks->k[i].time, time_on) == 0) return true;
    return false;
}

static bool want_gone_if_incoming(int idx, const char *raw, void *ctx)
{
    (void)idx;
    const imp_keyset_t *ks = (const imp_keyset_t *)ctx;
    char call[ADIF_CALL_MAX], date[9], time_on[7];
    if (!adif_log_extract_field(raw, "CALL", call, sizeof(call))) return false;
    if (!adif_log_extract_field(raw, "QSO_DATE", date, sizeof(date))) date[0] = '\0';
    if (!adif_log_extract_field(raw, "TIME_ON", time_on, sizeof(time_on))) time_on[0] = '\0';
    return key_in_set(ks, call, date, time_on);
}

static int import_update_guarded(const char *adif_text, adif_import_result_t *res)
{
    adif_import_result_t local;
    if (!res) res = &local;
    memset(res, 0, sizeof(*res));
    if (!adif_text) return -1;

    /* COUNTED WITH find_ci, THE SAME SCANNER THE KEY LOOP USES. A first version
     * counted "<EOR>" and "<eor>" as two literal sweeps: a mixed-case "<Eor>"
     * would then be found by the loop but not by the count, the key array would
     * fill, and the records past it would silently keep their stale versions -
     * a partial correction reported as a complete one. The bound and the scan
     * must come from one function. */
    const char *end = adif_text + strlen(adif_text);
    int n_eor = 0;
    for (const char *q = adif_text; q < end; ) {
        const char *e = find_ci(q, end, "<eor>");
        if (!e) break;
        n_eor++;
        q = e + 5;
    }
    if (n_eor <= 0) return adif_log_import_ex(adif_text, res);

    imp_keyset_t ks = { .k = heap_caps_malloc(sizeof(imp_key_t) * (size_t)n_eor,
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT), .n = 0 };
    if (!ks.k) {
        /* No memory for the key set: fall back to an add-only import rather
         * than deleting on a partial list, which would lose records. */
        ESP_LOGW(TAG, "ADIF update: out of memory for %d keys - importing add-only", n_eor);
        return adif_log_import_ex(adif_text, res);
    }

    const char *cursor = adif_text;
    const char *eoh = find_ci(adif_text, end, "<eoh>");
    if (eoh) cursor = eoh + 5;

    char norm[512];
    while (cursor < end && ks.n < n_eor) {
        const char *eor = find_ci(cursor, end, "<eor>");
        if (!eor) break;
        const char *p = cursor;
        while (p < eor && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
        size_t blen = (size_t)(eor - p);
        cursor = eor + 5;
        if (blen == 0 || blen >= sizeof(norm) - 8) continue;
        size_t w = 0;
        for (size_t i = 0; i < blen; i++) {
            char c = p[i];
            norm[w++] = (c == '\r' || c == '\n') ? ' ' : c;
        }
        norm[w] = '\0';

        imp_key_t *k = &ks.k[ks.n];
        if (!adif_log_extract_field(norm, "CALL", k->call, sizeof(k->call))) continue;
        if (!adif_log_extract_field(norm, "QSO_DATE", k->date, sizeof(k->date))) k->date[0] = '\0';
        if (!adif_log_extract_field(norm, "TIME_ON", k->time, sizeof(k->time))) k->time[0] = '\0';
        ks.n++;
    }

    int removed = 0;
    if (ks.n > 0) {
        removed = adif_log_delete_matching(want_gone_if_incoming, &ks);
        if (removed < 0) {
            /* The rewrite failed and left the log untouched, which is the safe
             * outcome - but importing now would append second copies alongside
             * the stale ones. Refuse instead. */
            free(ks.k);
            ESP_LOGE(TAG, "ADIF update: could not remove the stale records - log untouched, nothing imported");
            return -1;
        }
    }
    free(ks.k);

    int added = adif_log_import_ex(adif_text, res);
    res->replaced = (removed > 0) ? removed : 0;
    ESP_LOGI(TAG, "ADIF update: %d found, %d added (%d of them replacing an existing record), %d unreadable",
             res->found, res->added, res->replaced, res->unreadable);
    return added;
}

// Restore from the card's own mirror. All the ADIF work is the existing
// import; the only new part is getting the bytes off the card, which
// sd_archive owns (it holds the mount, the paths and the lock).
// ---- admitted rewrites ----------------------------------------------------
// Each of these writes a full copy of the log (qso.tmp) or appends a batch, so
// each is admitted for that much before it starts (util/spiffs_guard.h) and
// runs under the guard. A refusal leaves the log exactly as it was.
static bool admit_rewrite(size_t need, const char *what)
{
    spiffs_guard_take();
    if (spiffs_guard_reserve(need)) return true;
    spiffs_guard_give();
    ESP_LOGE(TAG, "%s refused - the log storage cannot take %u B now; log unchanged",
             what, (unsigned)need);
    char msg[80];
    snprintf(msg, sizeof(msg), "%s refused - log storage full. Log unchanged", what);
    ui_toast(msg);
    return false;
}
static size_t log_bytes(void) { long n = file_size(FILE_PATH); return n > 0 ? (size_t)n : 0; }

bool adif_log_set_field(int idx, const char *field, const char *value)
{
    if (!s_mounted) return false;
    if (!admit_rewrite(log_bytes(), "Edit")) return false;
    bool r = set_field_admitted(idx, field, value);
    spiffs_guard_give();
    return r;
}

int adif_log_delete_matching(bool (*want_gone)(int idx, const char *raw, void *ctx), void *ctx)
{
    if (!s_mounted) return -1;
    if (!admit_rewrite(log_bytes(), "Delete")) return -1;
    int r = delete_matching_admitted(want_gone, ctx);
    spiffs_guard_give();
    return r;
}

bool adif_log_delete_record(int idx)
{
    if (!s_mounted) return false;
    if (!admit_rewrite(log_bytes(), "Delete")) return false;
    bool r = delete_record_admitted(idx);
    spiffs_guard_give();
    return r;
}

// Delete the stale versions and import the corrections as ONE guarded step:
// both inner calls are admitted on their own, and the guard is recursive, so
// no other writer can land between the two.
int adif_log_import_update(const char *adif_text, adif_import_result_t *res)
{
    spiffs_guard_take();
    int r = import_update_guarded(adif_text, res);
    spiffs_guard_give();
    return r;
}

int adif_log_import_ex(const char *adif_text, adif_import_result_t *res)
{
    if (!s_mounted || !adif_text) return -1;
    if (!admit_rewrite(strlen(adif_text), "Import")) {
        if (res) memset(res, 0, sizeof(*res));
        return -1;
    }
    int r = import_ex_admitted(adif_text, res);
    spiffs_guard_give();
    return r;
}

const char *adif_log_band_for_freq(uint32_t hz)
{
    return freq_to_band(hz);
}

/* R030 - see the header. One pass, no lock: the same read pattern as
 * adif_log_count_activation(). A record written while this runs is either
 * seen or not; the caller adds its own new QSOs to its list anyway. */
int adif_log_scan_contest(const char *contest, const char *mode,
                          void (*cb)(const char *call, const char *band, void *ctx), void *ctx)
{
    if (!s_mounted) return 0;
    return adif_log_scan_contest_file(FILE_PATH, contest, mode, cb, ctx);
}

/* Any file of one-record-per-line ADIF: the device log, or the card archive
 * (rotation moves records into it byte for byte). The line buffer is on the
 * heap: the LVGL task and the SD task can both be in here at once. */
int adif_log_scan_contest_file(const char *path, const char *contest, const char *mode,
                               void (*cb)(const char *call, const char *band, void *ctx), void *ctx)
{
    if (!path || !contest || !contest[0] || !cb) return 0;
    char *line = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!line) return 0;
    FILE *f = fopen(path, "r");
    if (!f) { free(line); return 0; }
    char needle[48];
    snprintf(needle, sizeof needle, "<CONTEST_ID:%u>%s", (unsigned)strlen(contest), contest);
    int n = 0;
    while (fgets(line, 1024, f)) {
        if (!strstr(line, needle)) continue;
        char call[16] = "", band[8] = "", md[12] = "";
        adif_log_extract_field(line, "CALL", call, sizeof call);
        adif_log_extract_field(line, "BAND", band, sizeof band);
        adif_log_extract_field(line, "MODE", md, sizeof md);
        if (!call[0] || (mode && mode[0] && strcasecmp(md, mode) != 0)) continue;
        cb(call, band, ctx);
        n++;
    }
    fclose(f);
    free(line);
    return n;
}

/* ⭐ ONE FILE PER ACTIVATION (Brian KB9WFS, 2026-10-27: "I activate more than
 * one park in a day"). The whole-log export already on the card cannot be
 * handed to POTA as one activation, and splitting it afterwards by hand is
 * exactly the work the device can do for free at the moment the session ends.
 *
 * Written to the SD card, named for the reference and the UTC day -
 * DL-0123-20261027.adi - so two activations of the SAME park on different days
 * do not overwrite each other.
 *
 * ⚠ TODAY'S RECORDS ONLY, matching adif_log_count_activation(): the file holds
 * the session that just ended, not every contact ever made at that reference.
 * A previous activation of the same park belongs in its own file, which it
 * already has.
 *
 * Returns the number of records written, or -1 when there is no card, no
 * matching record or the write failed. The caller reports it; a silent
 * failure here would be discovered when the activation was submitted. */
int adif_log_export_activation(const char *sig_info, char *out_path, size_t out_sz)
{
    if (out_path && out_sz) out_path[0] = '\0';
    if (!s_mounted || !sig_info || !sig_info[0]) return -1;
    if (!sd_archive_is_mounted()) return -1;

    char today[9] = "";
    {
        time_t now = time(NULL);
        struct tm tmv;
        gmtime_r(&now, &tmv);
        /* Same guard as the counter: before the clock is set every record
         * would fail to match, and an empty file is worse than an undated
         * one. With no usable clock, take them all. */
        if (tmv.tm_year + 1900 >= 2020)
            strftime(today, sizeof(today), "%Y%m%d", &tmv);
    }

    /* The reference goes into a filename, so anything FatFs will not take is
     * replaced rather than refused - a slash in a SOTA reference (OZ/SJ-001)
     * would otherwise name a directory that does not exist. */
    char safe[32];
    size_t si = 0;
    for (const char *p = sig_info; *p && si + 1 < sizeof(safe); p++) {
        char c = *p;
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_';
        safe[si++] = ok ? c : '-';
    }
    safe[si] = '\0';
    if (!safe[0]) return -1;

    char path[96];
    if (today[0]) snprintf(path, sizeof(path), "/sdcard/qmx-panadapter/%s-%s.adi", safe, today);
    else          snprintf(path, sizeof(path), "/sdcard/qmx-panadapter/%s.adi", safe);

    FILE *in = fopen(FILE_PATH, "r");
    if (!in) return -1;

    /* FatFs has no internal locking and the archive task writes the same
     * directory - the same lock every other bulk SD access here takes. */
    if (!sd_archive_lock(3000)) { fclose(in); return -1; }

    FILE *out = fopen(path, "w");
    if (!out) {
        sd_archive_unlock();
        fclose(in);
        ESP_LOGE(TAG, "activation export: cannot create %s", path);
        return -1;
    }
    fprintf(out, "<ADIF_VER:5>3.1.4 <PROGRAMID:13>QMX-Panadapter <EOH>\n");

    char needle[40];
    snprintf(needle, sizeof(needle), "<MY_SIG_INFO:%u>%s",
             (unsigned)strlen(sig_info), sig_info);
    size_t nl = strlen(needle);

    char line[1024];
    int  n = 0;
    bool header_done = false;
    bool write_failed = false;
    while (fgets(line, sizeof(line), in)) {
        if (!header_done) { header_done = true; continue; }
        bool hit = false;
        for (const char *p = line; *p && !hit; p++)
            if (strncasecmp(p, needle, nl) == 0) hit = true;
        if (!hit) continue;
        if (today[0]) {
            char qdate[12];
            if (adif_log_extract_field(line, "QSO_DATE", qdate, sizeof(qdate))
                && strcmp(qdate, today) != 0) continue;
        }
        if (fputs(line, out) < 0) { write_failed = true; break; }
        n++;
    }
    fclose(in);
    /* ⛔ fsync before the close is believed: a card pulled straight after an
     * activation ends is the normal case, not an edge one. */
    if (!file_commit_close(out)) write_failed = true;
    sd_archive_unlock();

    if (write_failed || n == 0) {
        /* An empty or truncated file on the card would be taken for the
         * activation's record. Remove it and say nothing was written. */
        remove(path);
        ESP_LOGW(TAG, "activation export %s: %s", path,
                 write_failed ? "write failed" : "no matching records");
        return -1;
    }
    if (out_path && out_sz) snprintf(out_path, out_sz, "%s", path);
    ESP_LOGI(TAG, "activation export: %d records -> %s", n, path);
    return n;
}

// ===========================================================================
// Rotation to the SD card, the card's worked-before index, and restore.
// docs/qso-log-rotation-design.md. The logic of a move is adif_rotate.c,
// power-cut tested on the host; this is its stdio glue and bookkeeping.
// Every function here that touches the card is called by sd_archive's task
// with the card mounted, or takes the card lock itself (the restore path).
// ===========================================================================

int      adif_log_archived_count(void) { return (int)s_archived; }
uint32_t adif_log_archive_bytes(void)  { return s_arc_bytes; }
bool     adif_log_was_lost(void)       { return s_repair_from_card; }

long adif_log_records_bytes(void)
{
    long sz = file_size(FILE_PATH);
    if (sz <= 0) return 0;
    FILE *f = fopen(FILE_PATH, "r");
    if (!f) return 0;
    char line[512];
    long hl = 0;
    // The header line is short; read until its newline.
    while (fgets(line, sizeof line, f)) { hl += (long)strlen(line); if (strchr(line, '\n')) break; }
    fclose(f);
    return sz > hl ? sz - hl : 0;
}

void adif_log_upload_lock(void)   { if (s_upload_mx) xSemaphoreTake(s_upload_mx, portMAX_DELAY); }
void adif_log_upload_unlock(void) { if (s_upload_mx) xSemaphoreGive(s_upload_mx); }

// ---- stdio implementation of rot_io_t -------------------------------------
typedef struct { FILE *f; bool wr; } rio_h_t;
static rio_h_t     s_rio[4];
static const char *s_rio_arc;
static const char *TMP_LOG = "/spiffs/qso.tmp";

static const char *rio_path(int w) { return w == ROT_DEV ? FILE_PATH : w == ROT_TMP ? TMP_LOG : s_rio_arc; }
static void *rio_open(void *c, int w, const char *m)
{
    (void)c;
    for (int i = 0; i < 4; i++) {
        if (s_rio[i].f) continue;
        FILE *f = fopen(rio_path(w), m);
        if (!f) return NULL;
        s_rio[i].f = f;
        s_rio[i].wr = (m[0] != 'r');
        return &s_rio[i];
    }
    return NULL;
}
static long rio_read(void *c, void *h, void *d, long n)
{
    (void)c; rio_h_t *x = h;
    size_t g = fread(d, 1, (size_t)n, x->f);
    return (g == 0 && ferror(x->f)) ? -1 : (long)g;
}
static long rio_write(void *c, void *h, const void *s, long n)
{
    (void)c; rio_h_t *x = h;
    return fwrite(s, 1, (size_t)n, x->f) == (size_t)n ? n : -1;
}
static bool rio_seek(void *c, void *h, long off) { (void)c; return fseek(((rio_h_t *)h)->f, off, SEEK_SET) == 0; }
static bool rio_close(void *c, void *h)
{
    (void)c; rio_h_t *x = h;
    bool ok = x->wr ? file_commit_close(x->f) : (fclose(x->f) == 0);
    x->f = NULL;
    return ok;
}
static long rio_size(void *c, int w)               { (void)c; return file_size(rio_path(w)); }
static bool rio_remove(void *c, int w)             { (void)c; return remove(rio_path(w)) == 0; }
static bool rio_rename(void *c)                    { (void)c; return rename(TMP_LOG, FILE_PATH) == 0; }
static bool rio_trunc(void *c, int w, long len)    { (void)c; return w == ROT_ARC && truncate(rio_path(w), len) == 0; }
static bool rio_reserve(void *c, long need)        { (void)c; return spiffs_guard_reserve((size_t)need); }
// The card had no archive and the log's link to one was reset (adif_rotate.c):
// the cursor base goes to 0 now, synchronously, without shifting - the records
// did not move. The rotation that may follow shifts from 0.
static void rio_relinked(void *c) { (void)c; settings_shift_upload_cursors(0); }
static void rio_log(void *c, bool warn, const char *m)
{
    (void)c;
    if (warn) ESP_LOGW(TAG, "rotation: %s", m);
    else      ESP_LOGI(TAG, "rotation: %s", m);
}

// The lowest cursor of every CONFIGURED upload: records below it have been
// sent everywhere they will be sent. An upload with no credentials sends
// nothing and holds nothing back.
static uint32_t lowest_sent_cursor(void)
{
    qmx_settings_t *cfg = heap_caps_malloc(sizeof *cfg, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cfg) return 0;    // cannot tell: move nothing
    settings_load_all(cfg);
    uint32_t m = UINT32_MAX;
    if (cfg->qrz_api_key[0] && cfg->qrz_uploaded_n < m) m = cfg->qrz_uploaded_n;
    if (cfg->eqsl_user[0] && cfg->eqsl_pswd[0] && cfg->eqsl_uploaded_n < m) m = cfg->eqsl_uploaded_n;
    if (cfg->cloudlog_url[0] && cfg->cloudlog_key[0] && cfg->cloudlog_uploaded_n < m) m = cfg->cloudlog_uploaded_n;
    if (cfg->lotw_dxcc[0] && lotw_cert_present() && cfg->lotw_uploaded_n < m) m = cfg->lotw_uploaded_n;
    free(cfg);
    return m;
}

int adif_log_rotate(const char *arc_path)
{
    if (!s_mounted || s_repair_from_card || !arc_path) return 0;
    // ⛔ Not while an upload is between reading its cursor and writing it back:
    // every record index moves. Try once; the next boot rotates instead.
    if (s_upload_mx && xSemaphoreTake(s_upload_mx, 0) != pdTRUE) {
        ESP_LOGW(TAG, "rotation: an upload is running - left for the next boot");
        return 0;
    }
    uint32_t maxr = lowest_sent_cursor();
    char *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    rot_result_t r;
    memset(&r, 0, sizeof r);
    if (buf) {
        rot_io_t io = { NULL, buf, 4096, rio_open, rio_read, rio_write, rio_seek, rio_close,
                        rio_size, rio_remove, rio_rename, rio_trunc, rio_reserve, rio_log,
                        rio_relinked };
        s_rio_arc = arc_path;
        int64_t t0 = esp_timer_get_time();
        spiffs_guard_take();
        if (cut_pending_fragment(NULL)) rot_run(&io, maxr, &r);
        else { r.status = ROT_FULL; ESP_LOGW(TAG, "rotation: a partial record could not be cut first"); }
        spiffs_guard_give();
        // ⛔ AT THE WALL THE REWRITE IS REFUSED AT EVERY BOOT. Measured
        // (tools/spiffs_host, WALL=1): a 404 KB log with both diag logs on
        // flash, refused 3 of 3 boots; dropping only diag.0.log did not help;
        // dropping both + small gc passes made it succeed on the first boot,
        // exact, with 50 of 50 QSOs logged after. Operator's decision
        // 2026-11-13: the on-flash diag logs may go to make room - but only
        // after both are copied to the card, since they hold EARLIER boots
        // the card may never have seen. The moved records are already in the
        // archive (ROT_FULL commits nothing), so the retry finishes the move.
        if (r.status == ROT_FULL) {
            if (!sd_archive_save_flash_diag()) {
                ESP_LOGE(TAG, "rotation: refused, and the diag logs could not be copied to the card - left as they are");
            } else {
                diag_log_persist_drop();
                int ok = 0;
                for (int i = 0; i < 64; i++) {
                    spiffs_guard_take();
                    if (esp_spiffs_gc("storage", 32 * 1024) == ESP_OK) ok++;
                    spiffs_guard_give();
                }
                ESP_LOGW(TAG, "rotation: refused at the wall - diag logs copied to the card and dropped, %d/64 gc passes; retrying", ok);
                memset(&r, 0, sizeof r);
                spiffs_guard_take();
                if (cut_pending_fragment(NULL)) rot_run(&io, maxr, &r);
                spiffs_guard_give();
            }
        }
        for (int i = 0; i < 4; i++) if (s_rio[i].f) { fclose(s_rio[i].f); s_rio[i].f = NULL; }
        free(buf);
        ESP_LOGI(TAG, "rotation: status %d, %lu moved, %lu held for uploads, %lu on the device, %lu on the card (%lld ms)",
                 (int)r.status, (unsigned long)r.rotated, (unsigned long)r.held,
                 (unsigned long)r.dev_records, (unsigned long)r.hdr.archived,
                 (long long)((esp_timer_get_time() - t0) / 1000));
    } else {
        ESP_LOGE(TAG, "rotation: no memory for its buffer");
    }
    // Read by adif_log_worked_index_sync(), which runs right after this.
    s_rot_mismatch = (r.status == ROT_MISMATCH);
    int moved = 0;
    if (r.status == ROT_DONE || r.relinked) {
        if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
        s_count = 0;
        s_worked_count = s_idx_count;
        s_worked_epoch++;
        if (s_lock) xSemaphoreGive(s_lock);
        load_from_file();                          // count, pairs, s_archived from the new header
        settings_shift_upload_cursors(s_archived);
        sd_archive_mark_adif_dirty();
        moved = (int)r.rotated;
    }
    if (s_upload_mx) xSemaphoreGive(s_upload_mx);
    return moved;
}

// ---- the card's worked-before index ---------------------------------------
// qso-worked.idx: a 20-byte header, then one 26-byte entry per unique
// (call, band) in the archive. Derived data: missing, damaged or not matching
// this log's archive, it is rebuilt from the archive once.
// Measured (tools/spiffs_host/workedbench.c): appending to an already-unique
// index is linear; rebuilding by scanning is quadratic. So it is appended to,
// and read at boot without a dedupe pass.
// ⛔ QMXWIDX2: THE INDEX NAMES THE ARCHIVE IT WAS BUILT FROM (fp).
// QMXWIDX1 was "valid" whenever covered <= the archive this log owns, so ANY
// archive in that place inherited it. Measured on bench1 2026-11-15: a
// 20-record test archive was deleted (the log relinked), a 2,903-record one
// adopted, and the next boot kept the 20 stale pairs and resumed indexing at
// byte 3,433 of the NEW file - 7 real pairs never indexed. fp is FNV-1a over
// the archive's first 4 KB and the 256 B ending at `covered` (both clipped to
// covered); a different file there gives a different fp and a rebuild.
// QMXWIDX1 files are rebuilt once (one slower boot), which is the safe way
// out of a format that could not tell.
#define WIDX_MAGIC "QMXWIDX2"
typedef struct __attribute__((packed)) { char magic[8]; uint32_t covered; uint32_t count; uint32_t fp; } widx_hdr_t;
typedef struct __attribute__((packed)) { char call[ADIF_CALL_MAX]; char band[ADIF_BAND_MAX]; uint32_t hash; } widx_ent_t;
_Static_assert(sizeof(widx_ent_t) == 26, "index entry is 26 bytes on the card");
_Static_assert(sizeof(widx_hdr_t) == 20, "index header is 20 bytes on the card");

// FNV-1a over the archive's bytes [0, min(covered, 4096)) and
// [max(0, covered - 256), covered). 0 if the archive cannot be read, which
// never equals a stored fp of a real read (the basis is not 0), so an
// unreadable archive reads as "does not match" - a rebuild, which then fails
// on the same read and leaves the index for the next boot.
static uint32_t widx_fp(const char *arc_path, uint32_t covered)
{
    uint32_t h = 2166136261u;
    if (covered == 0) return h;
    FILE *a = fopen(arc_path, "rb");
    if (!a) return 0;
    static EXT_RAM_BSS_ATTR uint8_t buf[4096];
    size_t n1 = covered < sizeof buf ? covered : sizeof buf;
    bool ok = fread(buf, 1, n1, a) == n1;
    for (size_t i = 0; ok && i < n1; i++) { h ^= buf[i]; h *= 16777619u; }
    long t0 = covered > 256 ? (long)covered - 256 : 0;
    size_t n2 = (size_t)((long)covered - t0);
    ok = ok && fseek(a, t0, SEEK_SET) == 0 && fread(buf, 1, n2, a) == n2;
    for (size_t i = 0; ok && i < n2; i++) { h ^= buf[i]; h *= 16777619u; }
    fclose(a);
    return ok ? h : 0;
}

// Insert n pairs at the end of the card-index segment, in one move of the
// device segment. Returns how many fitted.
static int index_segment_insert(const widx_ent_t *e, int n)
{
    if (n <= 0) return 0;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    while (s_worked_count + n > s_worked_cap && cache_grow()) { }
    if (s_worked_count + n > s_worked_cap) n = s_worked_cap - s_worked_count;
    if (n > 0) {
        memmove(&s_worked[s_idx_count + n], &s_worked[s_idx_count],
                (size_t)(s_worked_count - s_idx_count) * sizeof(worked_entry_t));
        for (int i = 0; i < n; i++) {
            worked_entry_t *w = &s_worked[s_idx_count + i];
            memcpy(w->call, e[i].call, ADIF_CALL_MAX); w->call[ADIF_CALL_MAX - 1] = '\0';
            memcpy(w->band, e[i].band, ADIF_BAND_MAX); w->band[ADIF_BAND_MAX - 1] = '\0';
            w->state[0] = w->grid[0] = '\0';   // the card index keeps call + band only
            w->hash = call_hash(w->call);
        }
        s_idx_count += n;
        s_worked_count += n;
        s_worked_epoch++;
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return n < 0 ? 0 : n;
}

static bool in_index(const char *call, const char *band, const widx_ent_t *batch, int nb)
{
    uint32_t h = call_hash(call);
    for (int i = 0; i < s_idx_count; i++)
        if (s_worked[i].hash == h && !strcmp(s_worked[i].call, call) && !strcmp(s_worked[i].band, band)) return true;
    for (int i = 0; i < nb; i++)
        if (batch[i].hash == h && !strcmp(batch[i].call, call) && !strcmp(batch[i].band, band)) return true;
    return false;
}

void adif_log_worked_index_sync(const char *idx_path, const char *arc_path)
{
    if (s_arc_bytes == 0 || !idx_path || !arc_path) return;   // nothing of this log on the card
    long arc_sz = file_size(arc_path);
    if (arc_sz < (long)s_arc_bytes) {
        ESP_LOGW(TAG, "worked index: the card's archive is not this log's - not used");
        return;
    }
    // ⛔ After a rotation MISMATCH the file at arc_path is not this log's
    // archive (another unit's card, or replaced on a PC). Indexing it would
    // mark another log's calls as worked; rebuilding the index from it would
    // throw away a good one. Leave the index file alone until it matches.
    if (s_rot_mismatch) {
        ESP_LOGW(TAG, "worked index: the card's archive did not match this log at rotation - index left as it is");
        return;
    }
    int64_t t0 = esp_timer_get_time();
    widx_hdr_t h = {0};
    bool valid = false;
    long idx_sz = file_size(idx_path);
    // The index file is closed before the archive is opened for the
    // fingerprint: the card allows two open files and qmx-log.txt holds one.
    FILE *f = fopen(idx_path, "rb");
    if (f) {
        valid = fread(&h, 1, sizeof h, f) == sizeof h && memcmp(h.magic, WIDX_MAGIC, 8) == 0 &&
                h.covered <= s_arc_bytes &&
                idx_sz == (long)(sizeof h + (size_t)h.count * sizeof(widx_ent_t));
        fclose(f);
        f = NULL;
    }
    if (valid && widx_fp(arc_path, h.covered) != h.fp) {
        ESP_LOGW(TAG, "worked index was built from a different archive file - rebuilding it");
        valid = false;
    }
    if (valid && s_idx_count == 0 && h.count > 0) f = fopen(idx_path, "rb");
    if (f && fseek(f, (long)sizeof h, SEEK_SET) != 0) valid = false;
    if (f) {
        if (valid) {
            widx_ent_t *all = heap_caps_malloc((size_t)h.count * sizeof(widx_ent_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (all && fread(all, sizeof(widx_ent_t), h.count, f) == h.count) {
                int got = index_segment_insert(all, (int)h.count);
                if (got < (int)h.count)
                    ESP_LOGE(TAG, "worked index: only %d of %lu pairs fit in memory", got, (unsigned long)h.count);
            } else {
                valid = false;
            }
            free(all);
        }
        fclose(f);
    }
    if (!valid) {
        // Rebuild: start the file again and index the whole archive below.
        ESP_LOGW(TAG, "worked index on the card missing or not matching the archive - rebuilding it (one slow boot)");
        if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
        memmove(&s_worked[0], &s_worked[s_idx_count], (size_t)(s_worked_count - s_idx_count) * sizeof(worked_entry_t));
        s_worked_count -= s_idx_count;
        s_idx_count = 0;
        s_worked_epoch++;
        if (s_lock) xSemaphoreGive(s_lock);
        memset(&h, 0, sizeof h);
        memcpy(h.magic, WIDX_MAGIC, 8);
        h.fp = widx_fp(arc_path, 0);
        f = fopen(idx_path, "wb");
        bool ok = f && fwrite(&h, 1, sizeof h, f) == sizeof h;
        if (f && !file_commit_close(f)) ok = false;
        if (!ok) { ESP_LOGE(TAG, "worked index: cannot write %s", idx_path); return; }
    }
    if (h.covered >= s_arc_bytes) return;

    // Catch up: index the archive from where the index stopped to where this
    // log's part of it ends.
    FILE *a = fopen(arc_path, "r");
    if (!a) return;
    char line[1024];
    long pos = 0;
    if (h.covered == 0) { if (fgets(line, sizeof line, a)) pos = (long)strlen(line); }   // archive header
    else if (fseek(a, (long)h.covered, SEEK_SET) == 0) pos = (long)h.covered;
    int cap = 1024, nb = 0;
    widx_ent_t *batch = heap_caps_malloc((size_t)cap * sizeof *batch, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool ok = batch != NULL;
    while (ok && pos < (long)s_arc_bytes && fgets(line, sizeof line, a)) {
        pos += (long)strlen(line);
        char call[ADIF_CALL_MAX], band[ADIF_BAND_MAX];
        if (!adif_log_extract_field(line, "CALL", call, sizeof call)) continue;
        if (!adif_log_extract_field(line, "BAND", band, sizeof band)) band[0] = '\0';
        if (in_index(call, band, batch, nb)) continue;
        if (nb == cap) {
            widx_ent_t *p = heap_caps_realloc(batch, (size_t)cap * 2 * sizeof *batch, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!p) { ok = false; break; }
            batch = p; cap *= 2;
        }
        memset(&batch[nb], 0, sizeof batch[nb]);
        // memcpy of the bounded length: the entry was zeroed, so it stays terminated.
        memcpy(batch[nb].call, call, strnlen(call, ADIF_CALL_MAX - 1));
        memcpy(batch[nb].band, band, strnlen(band, ADIF_BAND_MAX - 1));
        batch[nb].hash = call_hash(batch[nb].call);
        nb++;
    }
    fclose(a);
    if (ok && nb > 0) {
        f = fopen(idx_path, "ab");
        ok = f && fwrite(batch, sizeof *batch, (size_t)nb, f) == (size_t)nb;
        if (f && !file_commit_close(f)) ok = false;
    }
    if (ok) {
        h.covered = s_arc_bytes;
        h.count += (uint32_t)nb;
        h.fp = widx_fp(arc_path, h.covered);   // `a` is closed: one card file at a time
        f = fopen(idx_path, "r+b");
        ok = f && fwrite(&h, 1, sizeof h, f) == sizeof h;
        if (f && !file_commit_close(f)) ok = false;
    }
    if (ok) index_segment_insert(batch, nb);
    free(batch);
    ESP_LOGI(TAG, "worked index: %s, %d new pairs, %d on the card (%lld ms)",
             ok ? "updated" : "update FAILED - rebuilt next boot", nb, s_idx_count,
             (long long)((esp_timer_get_time() - t0) / 1000));
}

// ---- restore --------------------------------------------------------------

// Rewrite the device log's header so it owns the card's archive. Records are
// untouched. Caller holds nothing; this takes the guard.
static bool adopt_archive(uint32_t archived, uint32_t arc_bytes)
{
    spiffs_guard_take();
    bool ok = spiffs_guard_reserve(log_bytes() + 256) && cut_pending_fragment(NULL);
    FILE *in = ok ? fopen(FILE_PATH, "r") : NULL;
    FILE *out = in ? fopen(TMP_LOG, "w") : NULL;
    ok = in && out;
    if (ok) {
        uint32_t keep_a = s_archived, keep_b = s_arc_bytes;
        s_archived = archived; s_arc_bytes = arc_bytes;
        write_header(out);
        s_archived = keep_a; s_arc_bytes = keep_b;
        static EXT_RAM_BSS_ATTR char buf[2048];
        char line[512];
        // Skip the old header line, copy the rest.
        while (fgets(line, sizeof line, in)) if (strchr(line, '\n')) break;
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
        if (ferror(in)) ok = false;
    }
    if (in) fclose(in);
    if (out && !file_commit_close(out)) ok = false;
    if (ok) { remove(FILE_PATH); ok = rename(TMP_LOG, FILE_PATH) == 0; }
    else remove(TMP_LOG);
    spiffs_guard_give();
    if (ok) {
        s_archived = archived;
        s_arc_bytes = arc_bytes;
        s_rot_mismatch = false;            // this boot's MISMATCH was "not adopted yet"
        settings_set_rot_base(archived);   // the cursors index the device log, which did not move
        ESP_LOGI(TAG, "log now owns the card's archive: %lu records, %lu B",
                 (unsigned long)archived, (unsigned long)arc_bytes);
    } else {
        ESP_LOGE(TAG, "could not take over the card's archive - restore reads the whole card file");
    }
    return ok;
}

// Take over an archive the operator put on the card by hand (the adoption
// offer - sd_archive.c raises it, archive_adopt_modal.c asks).
//
// ⛔ THE GUARD IS THE WHOLE SAFETY. Adoption makes this log claim records it
// never wrote, so it is only ever offered, never inferred: a card carrying
// another station's archive, moved into this unit, would otherwise merge two
// stations' logs in silence. The checks here are the last line - the operator
// already said yes - and they are the same two the restore path uses: this log
// must own NO archive at all. A log that already has one has a history of its
// own and must not be given a second.
//
// Nothing is copied. adopt_archive() rewrites one header line; the records
// stay on the card, which is the point - 2,700 contacts would not fit in the
// 1 MB partition and must never be asked to. The worked-before index is built
// from them on the next mount (adif_log_worked_index_sync), so the callsigns
// turn grey without any of it entering SPIFFS.
//
// Proved on the host before it was written: tools/spiffs_host/adopt.inc runs
// the real rotation code over a seeded 2,700-record archive and checks three
// things - before adopting, rotation REFUSES and touches nothing; after
// adopting, it accepts the archive and still touches nothing; and new contacts
// then rotate onto it with the seeded bytes unchanged byte for byte.
bool adif_log_adopt_card_archive(uint32_t records, uint32_t bytes)
{
    if (records == 0 || bytes == 0) return false;
    if (s_arc_bytes != 0 || s_archived != 0) {
        ESP_LOGW(TAG, "adoption refused: this log already owns an archive of %lu records",
                 (unsigned long)s_archived);
        return false;
    }
    if (!adopt_archive(records, bytes)) return false;
    load_from_file();
    return true;
}

int adif_log_import_from_sd(adif_import_result_t *res)
{
    adif_import_result_t local;
    if (!res) res = &local;
    memset(res, 0, sizeof(*res));

    // BOTH files on the card, not just qso.adi.
    //
    // Gyula HA3HZ renamed his own saved backups to qso.prev.adi, put them on the
    // card, pressed this button and was told "nothing to restore" - because it
    // only ever read qso.adi, which was simply the device's current log. He did
    // nothing wrong: qso.prev.adi is the name the firmware itself writes, the
    // docs called it recoverable, and the only route offered was a file upload
    // from a PC. "Restore from the card" should mean everything the card knows.
    //
    // ⛔ WITH AN ARCHIVE, qso.adi IS archive + device log. The archived part is
    // already on the card and must NOT come back into SPIFFS - that is the
    // wall rotation exists to avoid. So the part of each file that is the
    // archive, byte for byte, is skipped; a log that does not own the archive
    // yet (a new or lost log) takes it over first.
    long arc_sz = 0;
    uint32_t arc_recs = 0;
    bool have_arc = sd_archive_archive_info(&arc_sz, &arc_recs) && arc_sz > 0;
    if (have_arc && s_arc_bytes == 0 && s_archived == 0 && sd_archive_adif_has_archive_prefix(false, arc_sz))
        adopt_archive(arc_recs, (uint32_t)arc_sz);

    int total_added = 0;
    bool read_any = false;

    for (int pass = 0; pass < 2; pass++) {
        size_t skip = 0;
        if (have_arc && s_arc_bytes > 0) {
            if (sd_archive_adif_has_archive_prefix(pass == 1, arc_sz)) skip = (size_t)arc_sz;
            else if (pass == 1) { ESP_LOGI(TAG, "restore: qso.prev.adi does not continue the archive - skipped"); continue; }
        }
        size_t len = 0;
        char *text = sd_archive_read_adif_file_at(pass == 1, skip, &len);
        if (!text) continue;
        read_any = true;

        adif_import_result_t r;
        int added = adif_log_import_ex(text, &r);
        free(text);

        res->found      += r.found;
        res->added      += r.added;
        res->duplicate  += r.duplicate;
        res->unreadable += r.unreadable;
        if (added > 0) total_added += added;
        else if (added < 0) return -1;   // the log could not be written - stop
    }

    if (!read_any) return -1;   // no card, or neither file on it
    return total_added;
}

// Called by sd_archive's task when a card is mounted and the log was lost at
// boot (adif_log_init). Puts the log back from the card's copy and the upload
// cursors back to where they were, clamped to what was restored: the restore
// keeps the records' order, so a cursor that had sent N records has sent the
// same N now.
void adif_log_restore_lost_from_sd(void)
{
    if (!s_repair_from_card) return;
    s_repair_from_card = false;
    bool was_lost = s_log_lost;
    s_log_lost = false;
    adif_import_result_t r;
    int added = adif_log_import_from_sd(&r);
    if (added < 0 || (was_lost && added == 0)) {
        ESP_LOGE(TAG, "%s: nothing restored from the card (%d)",
                 was_lost ? "lost log" : "recovered qso.tmp", added);
        if (was_lost) ui_toast("QSO log was lost (storage damage) - the SD card had no copy");
        return;
    }
    if (s_cursors_zeroed) {
        s_cursors_zeroed = false;
        uint32_t n = (uint32_t)adif_log_count();
        settings_set_qrz_uploaded_n(s_lost_cursors[0] < n ? s_lost_cursors[0] : n);
        settings_set_eqsl_uploaded_n(s_lost_cursors[1] < n ? s_lost_cursors[1] : n);
        settings_set_lotw_uploaded_n(s_lost_cursors[2] < n ? s_lost_cursors[2] : n);
        settings_set_cloudlog_uploaded_n(s_lost_cursors[3] < n ? s_lost_cursors[3] : n);
        settings_flush();
    }
    ESP_LOGW(TAG, "%s: %d QSOs restored from the card, %d already present (%d on the card's archive)",
             was_lost ? "lost log" : "recovered qso.tmp", added, r.duplicate, (int)s_archived);
    if (added > 0) {
        char msg[96];
        snprintf(msg, sizeof msg, "QSO log was damaged - restored %d QSOs from the SD card", added);
        ui_toast(msg);
    }
}

// No card in the boot window and the log was lost: say so once.
void adif_log_report_lost_no_card(void)
{
    if (!s_repair_from_card) return;
    s_repair_from_card = false;
    if (!s_log_lost) return;     // a promoted qso.tmp with no card: the boot log says it
    s_log_lost = false;
    ui_toast("QSO log was lost (storage damage) - insert the SD card and use Restore from SD");
}
