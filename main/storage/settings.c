#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "settings.h"
#include "util/format_freq.h"   // #302: g_freq_style, applied on set
#include "util/gpio_relay.h"    // relay polarity, applied on set (same reason)
#include "unit_gps/unit_gps.h"  // PORT.A's other backend - the mode sequencer below
#include "ui.h"                 // CW_CENTER_* - the grid the radio accepts (#359)
#include "cw_decode.h"         // row count, applied on set (wrap modulus, not a draw count)
#include "sd_archive.h"
#include "ft8_msg_guard.h"   // ft8_msg_replace_token - presets follow the identity

#include <string.h>
#include <ctype.h>
#include <strings.h>   // strncasecmp - band names are matched case-INSENSITIVELY
#include <stdint.h>
#include <time.h>   // time(NULL) - power-calibration row timestamp
#include <stdio.h>   // parked per-radio calibration files in /spiffs
#include <errno.h>
#include <unistd.h>  // fsync

#include "esp_log.h"
#include "esp_heap_caps.h"   // the flush snapshot is heaped - see flush_task
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "psram_task.h"
#include "panic_hook.h"   // T138: mark the cache-off stretches

static const char *TAG = "settings";

// NVS namespace and keys. Keys must be <=15 chars per NVS spec.
#define NVS_NS          "qmx"
#define KEY_DB_MIN      "db_min"
#define KEY_DB_MAX      "db_max"
#define KEY_EMA_ALPHA   "ema_alpha"
#define KEY_IQ_ENABLED  "iq_en"
#define KEY_FLAT_MODE   "flat_md"
#define KEY_WIFI_SSID   "wifi_ssid"
#define KEY_MY_CALL     "my_call"
#define KEY_MY_GRID     "my_grid"
#define KEY_MY_STATE    "my_state"
/* Provenance, NOT a user setting: the grid the GPS last wrote into
 * my_grid. gps_autogrid.c needs it to tell "the operator typed over my
 * value" from "we have not written this square yet", and that answer must
 * survive a reboot or the operator's correction is undone a minute after
 * every boot. Deliberately absent from config_io_export() and from the web
 * settings: it is device state, and carrying it to another radio would
 * suppress that radio's first fill. A settings factory reset erases the
 * whole user_nvs partition, so it is forgotten there, which is right. */
#define KEY_GPS_GRID_A  "gps_grid_a"
#define KEY_WIFI_PASS   "wifi_pass"
#define KEY_WIFI_IP     "wifi_ip"
#define KEY_WIFI_MASK   "wifi_mask"
#define KEY_WIFI_GW     "wifi_gw"
#define KEY_WIFI_DNS    "wifi_dns"
#define KEY_LAST_VFO   "last_vfo"
#define KEY_FT8_FREQ   "ft8_freq"
#define KEY_CW_PITCH   "cw_pitch"
#define KEY_COLORMAP   "colormap"
#define KEY_SPECTRUM_H "spec_h"   /* T216: spectrum height in px; waterfall takes the rest */
#define KEY_CW_CAL     "cw_cal"
#define KEY_SB_LOWCUT  "sb_lowcut"
#define KEY_FT4_FREQ   "ft4_freq"
#define KEY_JS8_FREQ   "js8_freq"
#define KEY_ZOOM       "zoom"
#define KEY_BRIGHTNESS "brightness"
#define KEY_LAST_MODE  "last_mode"
#define KEY_LAST_TIME  "last_time"
#define KEY_DATE_SRC   "date_src"   /* who last set the DATE - date_src_t */
#define KEY_GNSS_MBUS  "gnss_mbus"  /* Module GPS v2.1 on the M-Bus (GPIO38) */
#define KEY_CQ_MSG0    "cq_msg0"
#define KEY_CQ_MSG1    "cq_msg1"
#define KEY_CQ_MSG2    "cq_msg2"
#define KEY_CQ_SEL     "cq_sel"
#define KEY_CQ_MAX     "cq_max"
#define KEY_CW_MSG     "cw_msg"    // + digit 0..5 appended at use sites (set A, "General")
#define KEY_CW_MSG_B   "cw_msgb"   // + digit 0..5 appended at use sites (set B, "Contest")
#define KEY_CW_MSG_SET "cw_mset"   // which set is active: 0 = General, 1 = Contest
#define KEY_CW_PARK    "cw_park"
#define KEY_CW_RST_CUT "cw_rst_cut"
#define KEY_CW_SERIAL  "cw_serial"
#define KEY_CW_CONTEST "cw_contest"
#define KEY_CW_SIM     "cw_sim"
#define KEY_CW_PAGE_EN "cw_page_en"
#define KEY_RTTY       "rtty_cfg"
#define KEY_RTTY_CONTEST "rtty_contest"
#define KEY_HOUND_MODE "hound_md"
#define KEY_ONBOARDED  "onboarded"
#define KEY_FT8_FILT   "ft8_filt"
#define KEY_CW_PROF     "cw_prof"   /* CW profiles blob (#359) */
#define KEY_TUNE_SNAP   "tune_snap"  /* tap-to-tune grid, Hz (#347) */
#define KEY_KBD_BIND   "kbd_bind"
#define KEY_WIFI_ENABLED "wifi_en"
#define KEY_QMX_GPS      "qmx_gps"
#define KEY_QMX_TPUSH    "qmx_tpush"
#define KEY_FREQ_KP_CALC "freq_kp_calc"
#define KEY_FREQ_KP_DX   "freq_kp_dx"
#define KEY_FREQ_KP_DY   "freq_kp_dy"
#define KEY_FREQ_KP_SMALL "freq_kp_small"
#define KEY_PASSBAND_HZ   "passband_hz"
#define KEY_QRZ_KEY      "qrz_key"
#define KEY_QRZ_UPLOADED "qrz_upl_n"
#define KEY_EQSL_USER    "eqsl_user"
#define KEY_EQSL_PSWD    "eqsl_pswd"
#define KEY_QRZ_LU_USER  "qrz_lu_user"
#define KEY_QRZ_LU_PASS  "qrz_lu_pass"
#define KEY_HQ_USER      "hamqth_user"  /* HamQTH lookup, States (issue 25) */
#define KEY_HQ_PASS      "hamqth_pass"
#define KEY_EQSL_UPLOADED "eqsl_upl_n"
#define KEY_CL_URL       "cl_url"
#define KEY_CL_KEY       "cl_key"
#define KEY_CL_STATION   "cl_stn"
#define KEY_CL_UPLOADED  "cl_upl_n"
#define KEY_RX_AUD_EN    "rx_aud_en"
#define KEY_BINAURAL     "binaural_en"
#define KEY_WEBRADIO_EN  "webradio_en"
#define KEY_RX_AUD_VOL   "rx_aud_vol"
#define KEY_WF_BLACK     "wf_black"
#define KEY_WF_CONTRAST  "wf_contr"
#define KEY_WF_BLEND     "wf_blend"
#define KEY_WF_WINDOW    "wf_window"
#define KEY_WF_SPEED     "wf_speed"   /* LEGACY 1..4x multiplier - read once, then never written again */
#define KEY_WF_ROWS      "wf_rows"    /* waterfall rows per second, 1..40 */
#define KEY_SPEC_PEAK    "spec_peak"  /* spectrum peak-hold window, seconds, 0 = off */
#define KEY_CW_PEAK      "cw_peak"    /* CW audio peak filter width, Hz, 0 = off */
#define KEY_DISP_FLIP    "disp_flip"
#define KEY_QMX_VOL      "qmx_vol_db"
#define KEY_CW_TX_OFF    "cw_tx_off"
#define KEY_CW_SEND_WPM  "cw_send_wpm"
#define KEY_CW_KS_REST   "cw_ks_rest"
#define KEY_CQ_LISTEN    "cq_listen"
#define KEY_SWR_LIMIT    "swr_lim"
#define KEY_JS8_SUBMODE  "js8_sub"
#define KEY_JS8_ALT_SUB  "js8_altsub"
#define KEY_RXA_GAIN     "rxa_gain"
#define KEY_RXA_PWIDTH   "rxa_pw"
#define KEY_RXA_PBLEND   "rxa_pb"
#define KEY_RXA_POVLP    "rxa_po"
#define KEY_RXA_ATTACK   "rxa_atk"
#define KEY_RXA_RELEASE  "rxa_rel"
#define KEY_RXA_AGCOFF   "rxa_agcoff"
#define KEY_RXA_AMBW     "rxa_ambw"
#define KEY_HP_MUTE      "hp_mute"
#define KEY_ACT_TYPE     "act_type"
#define KEY_ACT_REF      "act_ref"
#define KEY_ACT_SIG      "act_sig"
#define KEY_BP_REGION    "bp_region"
#define KEY_DISTANCE_MILES "dist_miles"
#define KEY_FREQ_SEP       "freq_sep"
#define KEY_CW_DECODE       "cw_dec_en"
#define KEY_LOG_VIEW_ALL    "log_vw_all"  /* ADIF window: Today/All, sticky (T113) */
#define KEY_CW_ROWS         "cw_dec_rows" /* rows of decoded CW drawn, 2 or 4 */
#define KEY_RIT_PILL_SHOW  "rit_pill"
#define KEY_STILL_VIEW     "still_vw"
/* "still_note" (KEY_STILL_NOTICE) retired 2026-11-28 with the one-time still
 * display window. Units keep the stale u8 in NVS; nothing reads it. Never reuse
 * the key name. */
#define KEY_SPUR_SUP       "spur_sup"
#define KEY_FT8_EARLY_DEC  "ft8_earlydec"
#define KEY_GREYLIST_EN    "greylist_en"
#define KEY_TXBAND_OFF     "txband_off"
#define KEY_TXSUBNET       "txsubnet"   /* T206 TX interlock, POSITIVE */
#define KEY_PSKREP_EN      "pskrep_en"
#define KEY_PSK_RX_EN      "pskrx_en"
#define KEY_BT_MOUSE_EN    "btmouse_en"
#define KEY_CLUSTER_EN     "cluster_en"
#define KEY_SPOTS_MODE_FLT "spot_modeflt"
#define KEY_SPOTS_EN       "spots_en"
#define KEY_RBN_EN         "rbn_en"
#define KEY_SPOTMAP_EN     "spotmap_en"
#define KEY_SOTA_EN        "sota_en"
#define KEY_OTA_AUTODL     "ota_autodl"
#define KEY_DRAWER_EXPERT  "drw_expert"
#define KEY_WIFI_KNOWN     "wifi_known"
#define KEY_WIFI_PREF_SSID "wifi_pref"   // designated-preferred SSID, empty = none
#define KEY_WIFI_STATIC_SSID "wifi_stssid" // the SSID the static IP belongs to, empty = unbound
#define KEY_TX_TONE_HZ     "tx_tone_hz"
#define KEY_TX_TONE_HOLD   "tx_tone_hold"
#define KEY_FT8_SYNC_LINES "ft8_sync_ln"
#define KEY_FIELD_DAY_EN   "fd_en"
#define KEY_FD_CLASS       "fd_class"
#define KEY_FD_SECTION     "fd_sect"
#define KEY_SIM_MODE       "sim_mode"
#define KEY_WSPR_DIAL      "wspr_dial"
#define KEY_WSPR_TX_EN     "wspr_tx_en"
#define KEY_WSPR_DUTY      "wspr_duty"
#define KEY_WSPR_BURST     "wspr_burst"
#define KEY_WSPR_SCHED_V   "wspr_schedv"   /* 1 = tx/rx cycle counts; absent = old "1 in N" + bursts */
#define KEY_WSPR_DBM       "wspr_dbm"
#define KEY_WSPR_PARED     "wspr_pared"
#define KEY_WSPR_PASAVE    "wspr_pasave"
#define KEY_WSPR_DCLRST    "wspr_dclrst"   /* T219: pre-WSPR PA voltage owed on leave */
#define KEY_PWR_CAL        "pwrcal"
#define KEY_RADIO_UID      "radiouid"   /* UI; of the radio the table above belongs to */
#define KEY_PWR_TARGET     "pwrtarget"
#define KEY_PA_CEILING     "pacap"
#define KEY_WSPR_TONE      "wsprtone"
#define KEY_WSPR_DUMP      "wspr_dump"
#define KEY_WSPR_HOPM      "wspr_hopm"
#define KEY_WSPR_HOPE      "wspr_hope"
#define KEY_FT8_HOPM       "ft8_hopm"
#define KEY_FT8_HOPDW      "ft8_hopdw"
#define KEY_FT8_CQPAR      "ft8_cqpar"
#define KEY_FT8_HOPSPL     "ft8_hopspl"
#define KEY_WSPR_HOPST     "wspr_hopst"
#define KEY_WSPR_EN        "wspr_en"
#define KEY_WSPR_NET       "wspr_net"
#define KEY_FT8_OP_MODE    "ft8_op_mode"
#define KEY_CHARGE_LIM_EN  "chg_lim_en"
#define KEY_CHARGE_LIM_PCT "chg_lim_pct"
#define KEY_RELAY_PIN      "relay_pin"
#define KEY_RELAY_LEVEL    "relay_lvl"
#define KEY_RELAY_MS       "relay_ms"
#define KEY_RELAY_SOLO     "relay_solo"
#define KEY_PORT_A_MODE    "port_a_mode"
#define KEY_RX_SOURCE      "rx_source"
#define KEY_LINEIN_GAIN    "linein_gain"
#define KEY_RESMON_EN      "resmon_en"
#define KEY_RESMON_DX      "resmon_dx"
#define KEY_RESMON_DY      "resmon_dy"
#define KEY_DISP_SLEEP     "disp_sleep"
#define KEY_LOTW_DXCC      "lotw_dxcc"
#define KEY_LOTW_CQZ       "lotw_cqz"
#define KEY_LOTW_ITUZ      "lotw_ituz"
#define KEY_LOTW_STATE     "lotw_state"
#define KEY_LOTW_COUNTY    "lotw_cnty"
#define KEY_LOTW_UPLOADED  "lotw_upl_n"

// Defaults — must match the runtime defaults used elsewhere.
#define DEF_DB_MIN      (-130.0f)
#define DEF_DB_MAX      (-30.0f)
#define DEF_EMA_ALPHA   (0.4f)
#define DEF_IQ_ENABLED  (true)
#define DEF_FLAT_MODE   (true)
#define DEF_CW_PITCH    (700)
/* Per-unit CW display trim. Was -60, which came in with the commit that first
 * read the CW offset from the radio over CAT - i.e. it was calibrated BEFORE
 * that reading existed, and then never revisited. It is now measurably wrong:
 * with it, a signal on Roy KI0ER's 7.060.000 shows at 7.060.040 (see the CW
 * display-offset quirk in CLAUDE.md, which does the arithmetic). Zero is the
 * honest default - the slider stays, for genuine per-unit trimming. */
#define DEF_CW_CAL      (0)
#define DEF_ZOOM        (1.0f)
#define DEF_COLORMAP    (0)  // Thermal
/* T216. 200 is what every device shipped with before the split could move,
 * so an upgrade keeps the layout people already have. */
#define DEF_SPECTRUM_H  (200)
#define DEF_BRIGHTNESS  (100)
#define DEF_LAST_MODE     (0)
#define DEF_WIFI_ENABLED  (true)
#define DEF_RX_AUD_EN     (false)
#define DEF_BINAURAL      (false)   /* an upgrade must not change anyone's audio */
/* ⭐ TRUE, unlike RX audio. The codec can only be opened at boot, so this
 * flag is what decides whether the web-radio player has an output at all
 * later in the session - defaulting it off would mean the feature does
 * nothing until the operator finds a setting and reboots, which is how the
 * player first failed on the bench. Turn it off to keep the I2S/DMA claim
 * off a unit that uses neither. */
#define DEF_WEBRADIO_EN   (true)
#define DEF_RX_AUD_VOL    (60)
#define DEF_WF_BLACK      (9.0f)
#define DEF_WF_CONTRAST   (45.0f)
#define DEF_WF_BLEND      (100)
#define DEF_WF_WINDOW     (0)
#define DEF_CW_ROWS       (4)    /* four since 2026-10-15 (Sam W7STF); Bryan N0LUF may pick 2 */
#ifndef DEF_WF_ROWS   /* #ifndef: an off-device build with frames to spare sets 20 */
#define DEF_WF_ROWS       (10)   /* rows/s - the rate the waterfall has always run at */
#endif
#define DEF_SPEC_PEAK     (0)    /* peak hold OFF until asked for - it costs 25 KB of PSRAM */
#define DEF_CW_PEAK       (0)    /* CW peak filter OFF - it changes how the radio SOUNDS */
#define DEF_CHARGE_LIM_EN  (false)
#define DEF_CHARGE_LIM_PCT (80)
#define DEF_RELAY_PIN      (53)
#define DEF_RELAY_LEVEL    (true)   /* active HIGH */
#define DEF_RELAY_MS       (1000)
#define DEF_RELAY_SOLO     (false)  /* both pads driven - what every unit has done */

// Debounce: how long we wait after the last change before flushing.
#define DEBOUNCE_MS     500

// ---- Dirty set ---------------------------------------------------------------
// Which fields have changed since the last flush.
//
// This was a uint64_t bitmask until v1.3.4, and by then every one of its 64 bits
// was spoken for - so the next setting that wanted to persist simply could not,
// and the workaround (sharing a bit with an unrelated field, as the LoTW
// state/county fields do) only works for values that are always written
// together. A wider integer wasn't an option either: riscv32 GCC has no
// __int128. So the set is now a word array addressed by plain BIT INDEX, with
// room to grow by changing one number.
//
// Consequence to remember: every DIRTY_* below is an INDEX, not a mask. Never
// write `dirty & DIRTY_X` - use dirty_test(). The struct type makes the old
// bitwise spelling a compile error rather than a silently-wrong test, which is
// what makes this refactor safe to do to 65 call sites at once.
//
// Adding a setting: give it the next free index, bump DIRTY_WORDS if you cross a
// 32-bit boundary past the end, and add the bit to s_config_export_bits[] if
// config_io_export() actually writes the field.
/* ⚠ The "62 spare" this line used to claim was stale: bits ran to 123 of 128,
 * so four were left, and the four RX-audio settings added 2026-09-21 would have
 * taken every one of them while the comment still said 62. Bumped to 5 words
 * rather than land the next person on a full bitmap behind a wrong number.
 * Cost is 4 bytes. Recount before trusting this figure again. */
#define DIRTY_WORDS      6                        /* 192 bits; highest used 170, 21 spare */
#define DIRTY_BITS_MAX   (DIRTY_WORDS * 32)

typedef struct { uint32_t w[DIRTY_WORDS]; } dirty_t;

static inline void dirty_set(dirty_t *d, int bit)
{
    if (bit >= 0 && bit < DIRTY_BITS_MAX) d->w[bit >> 5] |= 1u << (bit & 31);
}

static inline bool dirty_test(const dirty_t *d, int bit)
{
    if (bit < 0 || bit >= DIRTY_BITS_MAX) return false;
    return ((d->w[bit >> 5] >> (bit & 31)) & 1u) != 0;
}

static inline void dirty_clear_bit(dirty_t *d, int bit)
{
    if (bit >= 0 && bit < DIRTY_BITS_MAX) d->w[bit >> 5] &= ~(1u << (bit & 31));
}

static inline void dirty_clear_all(dirty_t *d)
{
    for (int i = 0; i < DIRTY_WORDS; i++) d->w[i] = 0;
}

static inline bool dirty_any(const dirty_t *d)
{
    for (int i = 0; i < DIRTY_WORDS; i++) if (d->w[i]) return true;
    return false;
}

// True if any bit in `bits` (a list of indices) is set - the replacement for
// the old `dirty & SOME_MASK` idiom.
static inline bool dirty_test_any(const dirty_t *d, const uint8_t *bits, size_t n)
{
    for (size_t i = 0; i < n; i++) if (dirty_test(d, bits[i])) return true;
    return false;
}

#define DIRTY_DB_MIN     0
#define DIRTY_DB_MAX     1
#define DIRTY_EMA_ALPHA  2
#define DIRTY_IQ_ENABLED 3
#define DIRTY_FLAT_MODE  7
#define DIRTY_WIFI_SSID  4
#define DIRTY_WIFI_PASS  5
#define DIRTY_LAST_VFO  6
#define DIRTY_CW_PITCH  8
#define DIRTY_COLORMAP  9
#define DIRTY_MY_CALL   10
#define DIRTY_MY_GRID   11
#define DIRTY_CW_CAL    12
#define DIRTY_ZOOM      13
#define DIRTY_BRIGHTNESS 14
#define DIRTY_LAST_MODE  15
#define DIRTY_LAST_TIME  16
#define DIRTY_CQ_MSG0    17
#define DIRTY_CQ_MSG1    18
#define DIRTY_CQ_MSG2    19
#define DIRTY_CQ_SEL     20
// Bit 21 was the last free bit back when this was a 64-bit mask - spending it
// (v1.3.3) is what finally forced the widening above. The LoTW state/county
// fields still share DIRTY_LOTW_DXCC, not because bits are scarce now but
// because those three are only ever written together.
#define DIRTY_QMX_VOL      21
#define DIRTY_ONBOARDED    22
#define DIRTY_FT8_FILT     23
#define DIRTY_WIFI_ENABLED 24
#define DIRTY_QMX_GPS      25
#define DIRTY_FREQ_KP_CALC 26
#define DIRTY_QRZ_KEY      27
#define DIRTY_QRZ_UPLOADED 28
#define DIRTY_EQSL_USER     29
#define DIRTY_EQSL_PSWD     30
#define DIRTY_EQSL_UPLOADED 31
/* Cloudlog / Wavelog (#171) - self-hosted upload target */
#define DIRTY_CL_URL        91
#define DIRTY_CL_KEY        92
#define DIRTY_CL_STATION    93
#define DIRTY_CL_UPLOADED   94
#define DIRTY_RX_AUD_EN     32
/* 154: the next free index - tools/check_dirty_bits.py prints the free list
 * every build and is the authority on it, never a number written in prose. */
#define DIRTY_BINAURAL     154
#define DIRTY_RX_AUD_VOL    33
#define DIRTY_WF_BLACK      34
#define DIRTY_WF_CONTRAST   35
#define DIRTY_WF_BLEND      36
#define DIRTY_WF_WINDOW     37
#define DIRTY_DISP_FLIP     38
#define DIRTY_BP_REGION     40
#define DIRTY_DISTANCE_MILES 41
#define DIRTY_FREQ_SEP       113   /* #302 */
#define DIRTY_RIT_PILL_SHOW  88
#define DIRTY_SPUR_SUP       89
#define DIRTY_QMX_TPUSH      90
#define DIRTY_FT8_SYNC_LINES 42
#define DIRTY_FIELD_DAY_EN   43
#define DIRTY_FD_CLASS       44
#define DIRTY_FD_SECTION     45
#define DIRTY_SIM_MODE       46
/* WSPR. ⚠ This comment used to read "96 was the highest index in use", which
 * was true when this branch was cut and stopped being true when main took 97
 * for DIRTY_DRAWER_EXPERT. A hand-maintained note about what is free is
 * exactly the thing that goes stale across a merge - the build check is the
 * authority now, not this line. */
#define DIRTY_WSPR_DIAL      97
#define DIRTY_WSPR_TX_EN     98
#define DIRTY_WSPR_DUTY      99
#define DIRTY_WSPR_DBM      100
#define DIRTY_WSPR_DUMP     101
#define DIRTY_WSPR_HOPM     102
#define DIRTY_WSPR_HOPE     103
#define DIRTY_WSPR_EN       105   /* 104 is DIRTY_DRAWER_EXPERT */
#define DIRTY_WSPR_NET      106
#define DIRTY_FT8_OP_MODE    47
#define DIRTY_FREQ_KP_POS    48
#define DIRTY_FREQ_KP_SMALL  49
#define DIRTY_PASSBAND_HZ    50
#define DIRTY_FT8_FREQ       51
#define DIRTY_CHARGE_LIM_EN  52
#define DIRTY_CHARGE_LIM_PCT 53
#define DIRTY_RESMON_EN      54
#define DIRTY_RESMON_POS     55
#define DIRTY_LOTW_DXCC      56
#define DIRTY_LOTW_CQZ       57
#define DIRTY_LOTW_ITUZ      58
#define DIRTY_LOTW_UPLOADED  59
#define DIRTY_DISP_SLEEP     60
#define DIRTY_FT8_EARLY_DEC  61
#define DIRTY_GREYLIST_EN    62
#define DIRTY_PSKREP_EN      63
// --- past the old 64-bit ceiling (the whole point of DIRTY_WORDS) ---
#define DIRTY_TX_TONE_HZ     64
#define DIRTY_TX_TONE_HOLD   65
// 67..74 are RESERVED for the CW page on branch feat/cw-page (CW_MSG0..5,
// CW_PARK, CW_SIM). Do not reuse them here or the two branches collide on
// merge and settings land in the wrong fields.
#define DIRTY_SPOTS_EN       75
#define DIRTY_RBN_EN         76
#define DIRTY_WIFI_KNOWN     77
#define DIRTY_CQ_MAX_CALLS   66
#define DIRTY_CW_MSG0        67   // ..72 = slots 0..5 (contiguous, indexed math below)
#define DIRTY_CW_MSG5        72
#define DIRTY_CW_PARK        73
#define DIRTY_CW_SIM         74   // not config-exported, same as sim_mode_en
// 78 and up: after the CW-page reservation above. The CW TX offset lives on
// main (it is a tuning behaviour, not part of the CW page), so it deliberately
// does NOT take one of the reserved 67..74.
#define DIRTY_CW_TX_OFFSET   78
#define DIRTY_CQ_LISTEN      79
#define DIRTY_SWR_LIMIT      80
#define DIRTY_JS8_SUBMODE   140   /* JS8 Fast/Turbo/Slow selector */
#define DIRTY_RXA_AMBW      141   /* AM demodulator bandwidth (Tab5's own, not the radio's) */
// One bit for both activation fields: they are only ever written together by
// settings_set_activation(), so a second bit would buy nothing.
#define DIRTY_ACTIVATION     81
#define DIRTY_PSK_RX_EN      82
#define DIRTY_BT_MOUSE_EN    83
#define DIRTY_CLUSTER_EN     84
#define DIRTY_SPOTS_MODE_FLT 85
#define DIRTY_SOTA_EN        86
#define DIRTY_HOUND_MODE     87
#define DIRTY_KBD_BIND       95   /* #233 user-defined keyboard shortcuts */
#define DIRTY_OTA_AUTODL     96   /* #239 quiet background download of a new release */
/* ⛔ 104, NOT 97. It WAS 97 on main, and the WSPR block below had already
 * taken 97 on its own branch - so merging the two produced two settings
 * sharing one bit, silently: both defines survive a merge, the compiler is
 * happy, and nothing at runtime complains. tools/check_dirty_bits.py now
 * fails the build on this, because nothing else was ever going to notice. */
#define DIRTY_DRAWER_EXPERT 104   /* Basic/Expert drawer choice, remembered */
#define DIRTY_WSPR_PA       107   /* #290 WSPR PA-voltage guard + the value to restore */
#define DIRTY_STILL_VIEW    108   /* #298 spectrum holds still, VFO moves */
/* 109 was DIRTY_STILL_NOTICE, retired 2026-11-28 - free for reuse. */
#define DIRTY_WIFI_STATIC   110   /* static IP/mask/gw/DNS - one set, one bit */
#define DIRTY_CW_DECODE     111   /* decoded-CW line on the panadapter */
#define DIRTY_TUNE_SNAP     115   /* tap-to-tune grid (#347) */
#define DIRTY_CW_PROFILES   114   /* CW profiles blob (#359) - 113 is DIRTY_FREQ_SEP */
#define DIRTY_GPIO_RELAY    112   /* relay pin + level + duration, always set together */
#define DIRTY_QRZ_LU_USER   116   /* QRZ Callbook (XML) lookup username, spot map */
#define DIRTY_QRZ_LU_PASS   117   /* QRZ Callbook (XML) lookup password, spot map */
#define DIRTY_SPOTMAP_EN    118   /* spot map + its three self-spot feeds */
#define DIRTY_PWR_CAL        119  /* power calibration table (Calibrate Power) - NOT in config export, see the type's comment */
#define DIRTY_PWR_TARGET     120  /* operator's own per-band Output power target - a preference, unlike DIRTY_PWR_CAL */
#define DIRTY_PA_CEILING     139  /* operator's own PA-voltage ceiling - see pa_ceiling_x10 in settings.h */
#define DIRTY_WF_SPEED       121
#define DIRTY_WSPR_BURST     122  /* consecutive cycles per scheduled WSPR transmission */
#define DIRTY_WSPR_TONE      123  /* pinned WSPR TX tone, 0 = random per burst */
#define DIRTY_RXA_GAIN       124  /* RX audio AGC ceiling - the Gain slider */
#define DIRTY_RXA_PWIDTH     125  /* panoramic split: stereo width */
#define DIRTY_RXA_PBLEND     126  /* panoramic split: cross-feed */
#define DIRTY_RXA_POVLP      127  /* panoramic split: filter overlap */
/* ⚠ NOT added to s_config_export_bits[] below - config_io_export()/import()
 * would need a matching field, and that is a separate, wider change than
 * this feature needs tonight. A restored config therefore does NOT carry the
 * preferred network; it must be re-set on each unit. Worth doing properly
 * later, not silently skipped - see the commit message. */
#define DIRTY_WIFI_PREF       128  /* designated-preferred WiFi network */
#define DIRTY_RXA_ATTACK      129  /* AGC attack time, ms */
#define DIRTY_RXA_RELEASE     130  /* AGC release time, ms */
#define DIRTY_RXA_AGCOFF      131  /* AGC bypass */
#define DIRTY_HP_MUTE         132  /* speaker auto-mute on headphones */
#define DIRTY_WIFI_STATIC_SSID 133 /* which SSID the static IP is for */
#define DIRTY_DATE_SRC        134  /* date provenance byte (royord #18) */
/* 135, not 134: ericmoritz' PORT.A branch and the date-provenance byte were
 * written against the same tree and both took the next free bit. These are
 * runtime bitmap indices only - nothing on flash carries them, the NVS KEY
 * strings do - so renumbering here costs nothing. 24 spare. */
#define DIRTY_PORT_A_MODE     135  /* PORT.A owner: relay | unit_gps (#15) */
#define DIRTY_GNSS_MBUS       136  /* M-Bus GNSS receiver enable */
#define DIRTY_RX_SOURCE       137  /* RX input source: qmx_usb | line_in */
#define DIRTY_LINEIN_GAIN     138  /* line-in analogue gain, dB */
/* 142, not 139: tools/check_dirty_bits.py refused the build because 139 is
   DIRTY_PA_CEILING, defined elsewhere in this file. The "spare" counts in
   the comments above had gone stale - the checker is the authority. */
#define DIRTY_CW_ROWS         142  /* rows of decoded CW drawn */
#define DIRTY_TXBAND_OFF      143  /* TX band guard disabled (T48) */
#define DIRTY_TXSUBNET        162  /* TX subnet interlock (T206) */
#define DIRTY_SPECTRUM_H      163  /* T216 spectrum/waterfall split height, px */
#define DIRTY_FT8_HOPM        164  /* FT8/FT4 receive band-hop mask */
#define DIRTY_FT8_HOPDW       165  /* FT8/FT4 hop stay, minutes */
#define DIRTY_FT8_CQPAR       166  /* TXCQ period: any / even / odd */
#define DIRTY_FT8_HOPSPL      167  /* hop CQ split: EVEN 1st half, ODD 2nd */
#define DIRTY_WSPR_HOPST      168  /* WSPR hop stay, 2-min cycles */
#define DIRTY_HQ_USER         169  /* HamQTH lookup username, States (issue 25) */
#define DIRTY_HQ_PASS         170  /* HamQTH lookup password */
#define DIRTY_CW_SEND_WPM     171  /* F36 */
#define DIRTY_CW_KS_REST      172  /* F36 */
#define DIRTY_MY_STATE        144  /* US state, for the directed-CQ filter */
#define DIRTY_SPEC_PEAK       145  /* spectrum peak-hold window (A4) */
#define DIRTY_CW_PEAK         146  /* CW audio peak filter width (A4) */
#define DIRTY_LOG_VIEW_ALL    147  /* ADIF window Today/All, sticky (T113) */
#define DIRTY_SB_LOWCUT       148  /* T90 SSB auto-tune low-cut trim */
#define DIRTY_FT4_FREQ        149  /* T89 per-sub-mode preset frequency */
#define DIRTY_JS8_FREQ        150  /* T89 per-sub-mode preset frequency */
#define DIRTY_JS8_ALT_SUB     151  /* T132 duty-cycled alternate-submode decode */
#define DIRTY_WEBRADIO_EN     152  /* web-radio player: open the codec at boot */
/* 153, not 152: the web-radio switch and the CW-page gate were written on
   two branches against the same tree and both took 152. main had it first,
   so the CW gate moved. Runtime bitmap indices only - nothing on flash
   carries them, the NVS KEY strings do - and tools/check_dirty_bits.py is
   the authority on what is free. */
#define DIRTY_CW_PAGE_EN      153  /* master switch for the CW page - default OFF */
#define DIRTY_CW_MSG_B        155  /* all 6 slots of macro set B "Contest", ONE bit - only
                                       5 free when this was added, unlike cw_msg's six (67..72) */
#define DIRTY_CW_MSG_SET      156
#define DIRTY_CW_RST_CUT      157  /* active macro set toggle: 0 = General, 1 = Contest */
#define DIRTY_CW_SERIAL        158  /* {SERIAL} macro - next contest serial to send */
#define DIRTY_CW_CONTEST       159  /* contest name/ID */
#define DIRTY_RTTY             160  /* R019 RTTY receive settings blob - first bit of word 6 */
#define DIRTY_RTTY_CONTEST     161  /* R030 RTTY contest blob */

// Bits that actually affect config_io_export()'s output (storage/config_io.c).
// Bookkeeping bits like DIRTY_LAST_TIME (rewritten by the continuous time-sync
// correction, throttled to ~5 min in write_to_rtc_and_nvs() - this comment
// claimed ~15 s while the Unit-GPS path was in fact writing it EVERY SECOND,
// measured on the bench 2026-10-09) and DIRTY_LAST_MODE are NOT in
// here on purpose: re-mirroring qmx-config.txt to the SD card produces an
// identical file (those fields aren't part of the export), so doing it on
// their account is pure waste — and worse, SD card I/O competes with the
// WiFi co-processor's SDIO link for the same shared SDMMC host peripheral
// (see CLAUDE.md "SD-card screenshot save REMOVED"), so an unnecessary
// every-15-seconds SD write was a standing, unintentional trigger for that
// same hazard. Keep this list in sync with config_io_export()'s fields.
static const uint8_t s_config_export_bits[] = {
    DIRTY_OTA_AUTODL,
    DIRTY_DB_MIN, DIRTY_DB_MAX, DIRTY_EMA_ALPHA, DIRTY_IQ_ENABLED,
    DIRTY_FLAT_MODE, DIRTY_WIFI_SSID, DIRTY_WIFI_PASS, DIRTY_CW_PITCH,
    DIRTY_COLORMAP, DIRTY_SPECTRUM_H, DIRTY_MY_CALL, DIRTY_MY_GRID, DIRTY_MY_STATE, DIRTY_CW_CAL,
    DIRTY_ZOOM, DIRTY_BRIGHTNESS, DIRTY_CQ_MSG0, DIRTY_CQ_MSG1,
    DIRTY_CQ_MSG2, DIRTY_CQ_SEL, DIRTY_ONBOARDED, DIRTY_FT8_FILT,
    DIRTY_WIFI_ENABLED, DIRTY_QMX_GPS, DIRTY_FREQ_KP_CALC,
    DIRTY_QRZ_KEY, DIRTY_QRZ_LU_USER, DIRTY_QRZ_LU_PASS, DIRTY_HQ_USER, DIRTY_HQ_PASS, DIRTY_EQSL_USER, DIRTY_EQSL_PSWD,
    DIRTY_CL_URL, DIRTY_CL_KEY, DIRTY_CL_STATION,
    DIRTY_WF_BLACK, DIRTY_WF_CONTRAST, DIRTY_WF_BLEND, DIRTY_WF_WINDOW,
    DIRTY_DISP_FLIP, DIRTY_QMX_VOL, DIRTY_RX_AUD_VOL, DIRTY_CHARGE_LIM_EN,
    DIRTY_CHARGE_LIM_PCT, DIRTY_GPIO_RELAY, DIRTY_FREQ_SEP,
    DIRTY_LOTW_DXCC, DIRTY_LOTW_CQZ, DIRTY_LOTW_ITUZ, DIRTY_DISP_SLEEP,
    DIRTY_TX_TONE_HZ, DIRTY_TX_TONE_HOLD, DIRTY_CQ_MAX_CALLS, DIRTY_JS8_SUBMODE,
    DIRTY_CW_MSG0, DIRTY_CW_MSG0 + 1, DIRTY_CW_MSG0 + 2, DIRTY_CW_MSG0 + 3,
    DIRTY_CW_MSG0 + 4, DIRTY_CW_MSG5, DIRTY_CW_PARK,
    DIRTY_SPOTS_EN, DIRTY_RBN_EN, DIRTY_SPOTMAP_EN, DIRTY_WIFI_KNOWN, DIRTY_CW_TX_OFFSET, DIRTY_CW_SEND_WPM,
    DIRTY_CQ_LISTEN, DIRTY_SWR_LIMIT, DIRTY_PSK_RX_EN, DIRTY_BT_MOUSE_EN,
    DIRTY_CLUSTER_EN, DIRTY_SOTA_EN, DIRTY_HOUND_MODE,
    DIRTY_WSPR_EN,   /* joins because config_io_export() now prints wspr_enabled */
    DIRTY_CW_PAGE_EN,   /* same - config_io_export() prints cw_page_enabled */
    DIRTY_RTTY,         /* config_io_export() prints the rtty_* lines */
    DIRTY_RTTY_CONTEST, /* ...and the rtty_contest_* lines */
    DIRTY_STILL_VIEW,   /* #298 - config_io_export() carries still_spectrum */
    /* RX audio: a level the operator set by ear belongs in a config backup for
     * the same reason the power calibration does - nobody can recreate it from
     * memory. config_io_export() prints all four. */
    DIRTY_RXA_GAIN, DIRTY_RXA_PWIDTH, DIRTY_RXA_PBLEND, DIRTY_RXA_POVLP,
    DIRTY_RXA_ATTACK, DIRTY_RXA_RELEASE, DIRTY_RXA_AGCOFF, DIRTY_RXA_AMBW,
    DIRTY_HP_MUTE,
    DIRTY_WIFI_STATIC_SSID,
    DIRTY_PORT_A_MODE,   /* config_io_export() prints port_a_mode; the import
                          * must land in the same mode the file left behind */
    /* The restored unit must come up on the SAME input it was backed up on.
     * A config file that silently moved a board back to the QMX would look
     * like the jack had stopped working. */
    DIRTY_RX_SOURCE, DIRTY_LINEIN_GAIN,
    /* config_io_export() prints these three. FT8_HOPM was missing from this
     * list when it was added (2026-11-25), so a hop-band change did not
     * re-mirror the file. */
    DIRTY_FT8_HOPM, DIRTY_FT8_HOPDW, DIRTY_FT8_CQPAR, DIRTY_FT8_HOPSPL, DIRTY_WSPR_HOPST,
    /* ⛔ DIRTY_LOG_VIEW_ALL is deliberately NOT here, and neither are
     * DIRTY_CW_DECODE / DIRTY_CW_ROWS, although config_io_export() prints all
     * three. They are one-tap view preferences, and an SD mirror write per tap
     * is exactly the unnecessary SDMMC contention the note above is about. The
     * exported file still carries the current value whenever a mirror happens
     * for any other reason, so a backup is never wrong - only occasionally
     * later than the tap. */
};

// ---- Module state ------------------------------------------------------

// Known WiFi networks, most-recently-used first. Deliberately outside
// qmx_settings_t / s_pending so the hot settings_load_all() copies do not carry
// it; see settings.h. Loaded in settings_init(), written on DIRTY_WIFI_KNOWN.
static EXT_RAM_BSS_ATTR wifi_known_t s_known[WIFI_KNOWN_MAX];
static int          s_known_n = 0;

// Designated-preferred WiFi network (Randy N4OPI, 2026-09-23: multiple sites
// with overlapping remembered SSIDs, and roam_to_known_if_present() in wifi.c
// picks whichever is LOUDEST on a reboot, not whichever he actually wants -
// "beyond my control as to which network it will connect to"). Empty string =
// no preference, today's exact RSSI-based behaviour, unchanged. Deliberately
// its own static + accessor, same reasoning as s_known above: wifi.c's roam
// path runs on the system event task's <3 KB stack and must not pull in a
// settings_load_all() copy of the ~1 KB qmx_settings_t just for one string.
static char s_wifi_pref_ssid[33] = {0};
/* The SSID the stored static IP was made for. Empty = not yet bound; it is
 * bound on the first connection where the static config is actually used.
 * Randy N4OPI, 2026-09-26: a static address had NO network context, so
 * moving to another WLAN applied an address from the old one - the unit
 * associates and then has no usable route, and the Tab5 just shows "Off". */
static char s_wifi_static_ssid[33] = {0};

static bool             s_ready          = false;
static nvs_handle_t     s_nvs            = 0;
static SemaphoreHandle_t s_mutex         = NULL;
static dirty_t          s_dirty          = {0};
static qmx_settings_t   s_pending;       // staged values awaiting flush
static TickType_t       s_last_change_tick = 0;
static TaskHandle_t     s_flush_task     = NULL;

/* ---- Urgent writes: flush_task commits them, the caller never does -------
 * Two values must reach NVS at once, not after the 500 ms debounce, because a
 * reset inside that window strands the radio at a reduced Max. PA voltage:
 * wspr_pa_saved_x10 (the retired guard) and wspr_dclrst (T219). Both used to
 * call nvs_set + nvs_commit in the CALLER, and some callers run on "cat_poll",
 * a 4 KB internal-RAM stack (cat.c): wspr_pa_decl_note_prior(),
 * wspr_pa_decl_restore_check(), wspr_pa_guard_periodic_check() and
 * wspr_pa_guard_reclaim_on_link(). An NVS write is one of the deepest paths in
 * the firmware (-fstack-usage, IDF 5.4.4: Page::writeItem 112, cmpItem 128,
 * findItem 112, esp_flash_write 112 ...), and stack overflows have cost this
 * project several crash loops - settings_flush itself twice, see below.
 * So the setters only stage the value and wake flush_task, which has a 7.5 KB
 * stack and is already the NVS writer. settings_urgent_sync() lets a caller
 * that must not race the radio write wait for the commit (T219, 2026-11-25). */
#define URG_WSPR_PASAVE  (1u << 0)
#define URG_WSPR_DCLRST  (1u << 1)
static uint32_t s_urgent          = 0;   /* bits still to write; under s_mutex */
static uint32_t s_urgent_req_gen  = 0;   /* bumped per request; under s_mutex */
static volatile uint32_t s_urgent_done_gen = 0;   /* last gen committed */

/* T219 record, see settings_get_wspr_decl_restore(). Loaded in settings_init. */
static uint32_t s_wspr_dclrst     = 0;

// ---- Internal helpers --------------------------------------------------
static float u32_to_float(uint32_t u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static uint32_t float_to_u32(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static bool nvs_get_float(const char *key, float *out)
{
    uint32_t raw;
    esp_err_t err = nvs_get_u32(s_nvs, key, &raw);
    if (err != ESP_OK) return false;
    *out = u32_to_float(raw);
    return true;
}

static void nvs_set_float(const char *key, float v)
{
    nvs_set_u32(s_nvs, key, float_to_u32(v));
}

static void load_from_nvs(qmx_settings_t *out);

// ---- Flush task --------------------------------------------------------
// Runs forever, wakes every 100 ms, writes to NVS once the dirty set is
// older than DEBOUNCE_MS. Cheap to leave running; only allocates a
// 1.5kB stack.
//
// ⛔ THE SNAPSHOT IS HEAPED, NOT A LOCAL, AND MUST STAY THAT WAY.
// qmx_settings_t is over a kilobyte and grows every time a setting is added.
// As a local it sat on this task's 3072-byte stack alongside an ESP_LOG's
// ~1 KB vfprintf frame, which left no room and was NOT obviously wrong at any
// single point in its history - it fit at 912 bytes and overflowed at 1192,
// so the commit that broke it was simply the one that happened to add a field.
// Serial-captured 2026-09-01 as a Stack protection fault in "settings_flush"
// on EVERY page swipe (a swipe writes last_ui_mode, which wakes this task).
// One PSRAM allocation for the life of the task costs nothing and makes the
// next field free. Same rule as ft8_tx.c and ft8_qso.c: kB-scale structs do
// not go on stacks. See CLAUDE.md's note on the v0.20.1 pounce crash.
static void flush_task(void *arg)
{
    (void)arg;
    qmx_settings_t *const snap = heap_caps_malloc(sizeof(qmx_settings_t),
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snap) {
        ESP_LOGE(TAG, "flush task: no memory for the settings snapshot - settings will NOT persist");
        vTaskDelete(NULL);
        return;
    }
    while (1) {
        /* 100 ms poll as before; an urgent write wakes it at once. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (!s_ready) continue;

        uint32_t urg = 0, urg_gen = 0, dclrst = 0;
        uint16_t pasave = 0;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        urg = s_urgent;  s_urgent = 0;
        urg_gen = s_urgent_req_gen;
        dclrst  = s_wspr_dclrst;
        pasave  = s_pending.wspr_pa_saved_x10;
        xSemaphoreGive(s_mutex);
        if (urg) {
            esp_err_t e = ESP_OK, e2;
            if (urg & URG_WSPR_PASAVE) e = nvs_set_u16(s_nvs, KEY_WSPR_PASAVE, pasave);
            if (urg & URG_WSPR_DCLRST) {
                e2 = dclrst ? nvs_set_u32(s_nvs, KEY_WSPR_DCLRST, dclrst)
                            : nvs_erase_key(s_nvs, KEY_WSPR_DCLRST);
                if (e2 == ESP_ERR_NVS_NOT_FOUND) e2 = ESP_OK;  /* erasing what was never there */
                if (e == ESP_OK) e = e2;
            }
            panic_hook_crumb_enter("nvs:settings-commit");
            e2 = nvs_commit(s_nvs);
            panic_hook_crumb_exit();
            if (e == ESP_OK) e = e2;
            if (e != ESP_OK) ESP_LOGW(TAG, "nvs (urgent %02lx) failed: 0x%x", (unsigned long)urg, e);
            s_urgent_done_gen = urg_gen;
        } else {
            s_urgent_done_gen = urg_gen;   /* nothing staged: every request is done */
        }

        dirty_t dirty_local = {0};
        bool do_flush = false;

        if (xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
            if (dirty_any(&s_dirty)) {
                TickType_t age = xTaskGetTickCount() - s_last_change_tick;
                if (age >= pdMS_TO_TICKS(DEBOUNCE_MS)) {
                    dirty_local = s_dirty;
                    *snap = s_pending;
                    dirty_clear_all(&s_dirty);
                    do_flush = true;
                }
            }
            xSemaphoreGive(s_mutex);
        }

        if (!do_flush) continue;

        // We hold no mutex now — NVS writes can be slow.
        if (dirty_test(&dirty_local, DIRTY_DB_MIN))     nvs_set_float(KEY_DB_MIN,    snap->db_min);
        if (dirty_test(&dirty_local, DIRTY_DB_MAX))     nvs_set_float(KEY_DB_MAX,    snap->db_max);
        if (dirty_test(&dirty_local, DIRTY_EMA_ALPHA))  nvs_set_float(KEY_EMA_ALPHA, snap->ema_alpha);
        if (dirty_test(&dirty_local, DIRTY_IQ_ENABLED)) nvs_set_u8(s_nvs, KEY_IQ_ENABLED, snap->iq_enabled ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FLAT_MODE))  nvs_set_u8(s_nvs, KEY_FLAT_MODE,  snap->flat_mode    ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_WIFI_SSID))  nvs_set_str(s_nvs, KEY_WIFI_SSID, snap->wifi_ssid);
        if (dirty_test(&dirty_local, DIRTY_MY_CALL))    nvs_set_str(s_nvs, KEY_MY_CALL,   snap->my_callsign);
        if (dirty_test(&dirty_local, DIRTY_MY_GRID))    nvs_set_str(s_nvs, KEY_MY_GRID,   snap->my_grid);
        if (dirty_test(&dirty_local, DIRTY_MY_STATE))   nvs_set_str(s_nvs, KEY_MY_STATE,  snap->my_state);
        if (dirty_test(&dirty_local, DIRTY_WIFI_PASS))  nvs_set_str(s_nvs, KEY_WIFI_PASS, snap->wifi_pass);
        if (dirty_test(&dirty_local, DIRTY_LAST_VFO))  nvs_set_u32(s_nvs, KEY_LAST_VFO, snap->last_vfo_hz);
        if (dirty_test(&dirty_local, DIRTY_FT8_FREQ))  nvs_set_u32(s_nvs, KEY_FT8_FREQ, snap->ft8_freq_hz);
        if (dirty_test(&dirty_local, DIRTY_CW_PITCH))  nvs_set_u16(s_nvs, KEY_CW_PITCH, snap->cw_pitch_hz);
        if (dirty_test(&dirty_local, DIRTY_CW_CAL))    nvs_set_i16(s_nvs, KEY_CW_CAL,   snap->cw_cal_hz);
        if (dirty_test(&dirty_local, DIRTY_SB_LOWCUT)) nvs_set_u16(s_nvs, KEY_SB_LOWCUT, snap->sb_lowcut_hz);
        if (dirty_test(&dirty_local, DIRTY_FT4_FREQ))  nvs_set_u32(s_nvs, KEY_FT4_FREQ,  snap->ft4_freq_hz);
        if (dirty_test(&dirty_local, DIRTY_JS8_FREQ))  nvs_set_u32(s_nvs, KEY_JS8_FREQ,  snap->js8_freq_hz);
        if (dirty_test(&dirty_local, DIRTY_ZOOM)) {
            uint32_t bits; memcpy(&bits, &snap->zoom_factor, 4);
            nvs_set_u32(s_nvs, KEY_ZOOM, bits);
        }
        if (dirty_test(&dirty_local, DIRTY_COLORMAP))  nvs_set_u8(s_nvs, KEY_COLORMAP, snap->colormap_idx);
        if (dirty_test(&dirty_local, DIRTY_SPECTRUM_H)) nvs_set_u16(s_nvs, KEY_SPECTRUM_H, snap->spectrum_h);
        if (dirty_test(&dirty_local, DIRTY_BRIGHTNESS)) nvs_set_u8(s_nvs, KEY_BRIGHTNESS, snap->brightness_pct);
        if (dirty_test(&dirty_local, DIRTY_LAST_MODE))  nvs_set_u8(s_nvs, KEY_LAST_MODE,  snap->last_ui_mode);
        if (dirty_test(&dirty_local, DIRTY_LAST_TIME))  nvs_set_u32(s_nvs, KEY_LAST_TIME, snap->last_unix_time);
        if (dirty_test(&dirty_local, DIRTY_DATE_SRC))   nvs_set_u8(s_nvs,  KEY_DATE_SRC,  snap->date_src);
        if (dirty_test(&dirty_local, DIRTY_GNSS_MBUS))  nvs_set_u8(s_nvs,  KEY_GNSS_MBUS, snap->gnss_mbus_en);
        if (dirty_test(&dirty_local, DIRTY_CQ_MSG0))    nvs_set_str(s_nvs, KEY_CQ_MSG0, snap->cq_msg[0]);
        if (dirty_test(&dirty_local, DIRTY_CQ_MSG1))    nvs_set_str(s_nvs, KEY_CQ_MSG1, snap->cq_msg[1]);
        if (dirty_test(&dirty_local, DIRTY_CQ_MSG2))    nvs_set_str(s_nvs, KEY_CQ_MSG2, snap->cq_msg[2]);
        if (dirty_test(&dirty_local, DIRTY_CQ_SEL))     nvs_set_u8(s_nvs, KEY_CQ_SEL, snap->cq_sel);
        if (dirty_test(&dirty_local, DIRTY_CQ_MAX_CALLS)) nvs_set_u8(s_nvs, KEY_CQ_MAX, snap->cq_max_calls);
        for (int i = 0; i < 6; i++) {
            if (dirty_test(&dirty_local, DIRTY_CW_MSG0 + i)) {
                char k[12];
                snprintf(k, sizeof(k), KEY_CW_MSG "%d", i);
                nvs_set_str(s_nvs, k, snap->cw_msg[i]);
            }
        }
        if (dirty_test(&dirty_local, DIRTY_CW_MSG_B)) {
            // ONE bit for all 6, unlike set A's six (DIRTY_CW_MSG0..72) - only
            // 5 dirty bits were free when this set was added. Costs 6 NVS
            // writes whenever ANY slot of this set is edited, instead of 1;
            // the editor saves all 6 fields together anyway, so this never
            // fires more often than set A's six already did per edit.
            for (int i = 0; i < 6; i++) {
                char k[12];
                snprintf(k, sizeof(k), KEY_CW_MSG_B "%d", i);
                nvs_set_str(s_nvs, k, snap->cw_msg_b[i]);
            }
        }
        if (dirty_test(&dirty_local, DIRTY_CW_MSG_SET)) nvs_set_u8(s_nvs, KEY_CW_MSG_SET, snap->cw_msg_set);
        if (dirty_test(&dirty_local, DIRTY_CW_PARK)) nvs_set_str(s_nvs, KEY_CW_PARK, snap->cw_park);
        if (dirty_test(&dirty_local, DIRTY_CW_RST_CUT)) nvs_set_u8(s_nvs, KEY_CW_RST_CUT, snap->cw_rst_cut_nines ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_CW_SERIAL)) nvs_set_u16(s_nvs, KEY_CW_SERIAL, snap->cw_serial_next);
        if (dirty_test(&dirty_local, DIRTY_CW_CONTEST)) nvs_set_str(s_nvs, KEY_CW_CONTEST, snap->cw_contest_name);
        if (dirty_test(&dirty_local, DIRTY_CW_SIM))  nvs_set_u8(s_nvs, KEY_CW_SIM, snap->cw_sim_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_CW_PAGE_EN)) nvs_set_u8(s_nvs, KEY_CW_PAGE_EN, snap->cw_page_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_RTTY))       nvs_set_blob(s_nvs, KEY_RTTY, &snap->rtty, sizeof(snap->rtty));
        if (dirty_test(&dirty_local, DIRTY_RTTY_CONTEST))
            nvs_set_blob(s_nvs, KEY_RTTY_CONTEST, &snap->rtty_contest, sizeof(snap->rtty_contest));
        if (dirty_test(&dirty_local, DIRTY_HOUND_MODE))   nvs_set_u8(s_nvs, KEY_HOUND_MODE, snap->hound_mode);
        if (dirty_test(&dirty_local, DIRTY_CQ_LISTEN))    nvs_set_u8(s_nvs, KEY_CQ_LISTEN, snap->cq_listen_every);
        if (dirty_test(&dirty_local, DIRTY_ONBOARDED))  nvs_set_u8(s_nvs, KEY_ONBOARDED, snap->onboarded ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FT8_FILT))     nvs_set_blob(s_nvs, KEY_FT8_FILT, &snap->ft8_filters, sizeof(snap->ft8_filters));
        if (dirty_test(&dirty_local, DIRTY_CW_PROFILES))  nvs_set_blob(s_nvs, KEY_CW_PROF, s_pending.cw_profile, sizeof(s_pending.cw_profile));
        if (dirty_test(&dirty_local, DIRTY_TUNE_SNAP))    nvs_set_u16(s_nvs, KEY_TUNE_SNAP, s_pending.tune_snap_hz);
        if (dirty_test(&dirty_local, DIRTY_KBD_BIND))     nvs_set_blob(s_nvs, KEY_KBD_BIND, &snap->kbd_bindings, sizeof(snap->kbd_bindings));
        if (dirty_test(&dirty_local, DIRTY_PWR_CAL))      nvs_set_blob(s_nvs, KEY_PWR_CAL, &snap->pwr_cal, sizeof(snap->pwr_cal));
        if (dirty_test(&dirty_local, DIRTY_PWR_TARGET))   nvs_set_blob(s_nvs, KEY_PWR_TARGET, &snap->pwr_target, sizeof(snap->pwr_target));
        if (dirty_test(&dirty_local, DIRTY_PA_CEILING))   nvs_set_u16(s_nvs, KEY_PA_CEILING, snap->pa_ceiling_x10);
        if (dirty_test(&dirty_local, DIRTY_WIFI_ENABLED)) nvs_set_u8(s_nvs, KEY_WIFI_ENABLED, snap->wifi_enabled ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_QMX_GPS))      nvs_set_u8(s_nvs, KEY_QMX_GPS,      snap->qmx_gps      ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_QMX_TPUSH))    nvs_set_u8(s_nvs, KEY_QMX_TPUSH,    snap->qmx_time_pushed ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FREQ_KP_CALC)) nvs_set_u8(s_nvs, KEY_FREQ_KP_CALC, snap->freq_kp_calc ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FREQ_KP_POS)) {
            nvs_set_i16(s_nvs, KEY_FREQ_KP_DX, snap->freq_kp_dx);
            nvs_set_i16(s_nvs, KEY_FREQ_KP_DY, snap->freq_kp_dy);
        }
        if (dirty_test(&dirty_local, DIRTY_FREQ_KP_SMALL)) nvs_set_u8(s_nvs, KEY_FREQ_KP_SMALL, snap->freq_kp_small ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_PASSBAND_HZ))   nvs_set_u32(s_nvs, KEY_PASSBAND_HZ, snap->passband_width_hz);
        if (dirty_test(&dirty_local, DIRTY_QRZ_KEY))      nvs_set_str(s_nvs, KEY_QRZ_KEY, snap->qrz_api_key);
        if (dirty_test(&dirty_local, DIRTY_QRZ_UPLOADED)) nvs_set_u32(s_nvs, KEY_QRZ_UPLOADED, snap->qrz_uploaded_n);
        if (dirty_test(&dirty_local, DIRTY_EQSL_USER))     nvs_set_str(s_nvs, KEY_EQSL_USER, snap->eqsl_user);
        if (dirty_test(&dirty_local, DIRTY_EQSL_PSWD))     nvs_set_str(s_nvs, KEY_EQSL_PSWD, snap->eqsl_pswd);
        if (dirty_test(&dirty_local, DIRTY_QRZ_LU_USER))   nvs_set_str(s_nvs, KEY_QRZ_LU_USER, snap->qrz_lookup_user);
        if (dirty_test(&dirty_local, DIRTY_QRZ_LU_PASS))   nvs_set_str(s_nvs, KEY_QRZ_LU_PASS, snap->qrz_lookup_pass);
        if (dirty_test(&dirty_local, DIRTY_HQ_USER))       nvs_set_str(s_nvs, KEY_HQ_USER, snap->hamqth_user);
        if (dirty_test(&dirty_local, DIRTY_HQ_PASS))       nvs_set_str(s_nvs, KEY_HQ_PASS, snap->hamqth_pass);
        if (dirty_test(&dirty_local, DIRTY_EQSL_UPLOADED)) nvs_set_u32(s_nvs, KEY_EQSL_UPLOADED, snap->eqsl_uploaded_n);
        if (dirty_test(&dirty_local, DIRTY_CL_URL))      nvs_set_str(s_nvs, KEY_CL_URL, snap->cloudlog_url);
        if (dirty_test(&dirty_local, DIRTY_CL_KEY))      nvs_set_str(s_nvs, KEY_CL_KEY, snap->cloudlog_key);
        if (dirty_test(&dirty_local, DIRTY_CL_STATION))  nvs_set_str(s_nvs, KEY_CL_STATION, snap->cloudlog_station);
        if (dirty_test(&dirty_local, DIRTY_CL_UPLOADED)) nvs_set_u32(s_nvs, KEY_CL_UPLOADED, snap->cloudlog_uploaded_n);
        if (dirty_test(&dirty_local, DIRTY_RX_AUD_EN))  nvs_set_u8(s_nvs, KEY_RX_AUD_EN,  snap->rx_audio_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_BINAURAL))   nvs_set_u8(s_nvs, KEY_BINAURAL,   snap->binaural_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_WEBRADIO_EN)) nvs_set_u8(s_nvs, KEY_WEBRADIO_EN, snap->webradio_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_RX_AUD_VOL)) nvs_set_u8(s_nvs, KEY_RX_AUD_VOL, snap->rx_audio_vol);
        if (dirty_test(&dirty_local, DIRTY_WF_BLACK))    nvs_set_float(KEY_WF_BLACK,    snap->wf_black_db);
        if (dirty_test(&dirty_local, DIRTY_WF_CONTRAST)) nvs_set_float(KEY_WF_CONTRAST, snap->wf_contrast_db);
        if (dirty_test(&dirty_local, DIRTY_WF_BLEND))    nvs_set_u8(s_nvs, KEY_WF_BLEND,  snap->wf_floor_blend);
        if (dirty_test(&dirty_local, DIRTY_WF_WINDOW))   nvs_set_u8(s_nvs, KEY_WF_WINDOW, snap->wf_window);
        if (dirty_test(&dirty_local, DIRTY_WF_SPEED))    nvs_set_u8(s_nvs, KEY_WF_ROWS,   snap->wf_rows_per_s);
        if (dirty_test(&dirty_local, DIRTY_SPEC_PEAK))   nvs_set_u8(s_nvs, KEY_SPEC_PEAK, snap->spec_peak_s);
        if (dirty_test(&dirty_local, DIRTY_CW_PEAK))     nvs_set_u16(s_nvs, KEY_CW_PEAK,  snap->cw_peak_hz);
        if (dirty_test(&dirty_local, DIRTY_DISP_FLIP))   nvs_set_u8(s_nvs, KEY_DISP_FLIP, snap->display_flip ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_QMX_VOL))     nvs_set_u8(s_nvs, KEY_QMX_VOL,   snap->qmx_vol_db);
        if (dirty_test(&dirty_local, DIRTY_CW_TX_OFFSET)) nvs_set_i16(s_nvs, KEY_CW_TX_OFF, snap->cw_tx_offset_hz);
        if (dirty_test(&dirty_local, DIRTY_CW_SEND_WPM)) nvs_set_u8(s_nvs, KEY_CW_SEND_WPM, snap->cw_send_wpm);
        if (dirty_test(&dirty_local, DIRTY_CW_KS_REST)) nvs_set_u8(s_nvs, KEY_CW_KS_REST, snap->cw_ks_restore);
        if (dirty_test(&dirty_local, DIRTY_SWR_LIMIT))    nvs_set_u8(s_nvs, KEY_SWR_LIMIT, snap->swr_limit_x10);
        if (dirty_test(&dirty_local, DIRTY_JS8_SUBMODE)) nvs_set_u8(s_nvs, KEY_JS8_SUBMODE, snap->js8_submode);
        if (dirty_test(&dirty_local, DIRTY_JS8_ALT_SUB)) nvs_set_u8(s_nvs, KEY_JS8_ALT_SUB, snap->js8_alt_submode);
        if (dirty_test(&dirty_local, DIRTY_RXA_GAIN))     nvs_set_u8(s_nvs, KEY_RXA_GAIN,   snap->rxaud_gain_d10);
        if (dirty_test(&dirty_local, DIRTY_RXA_PWIDTH))   nvs_set_u8(s_nvs, KEY_RXA_PWIDTH, snap->rxaud_pan_width_x10);
        if (dirty_test(&dirty_local, DIRTY_RXA_PBLEND))   nvs_set_u8(s_nvs, KEY_RXA_PBLEND, snap->rxaud_pan_blend_x100);
        if (dirty_test(&dirty_local, DIRTY_RXA_POVLP))    nvs_set_u8(s_nvs, KEY_RXA_POVLP,  snap->rxaud_pan_ovlp_x100);
        if (dirty_test(&dirty_local, DIRTY_RXA_ATTACK))   nvs_set_u8(s_nvs, KEY_RXA_ATTACK, snap->rxaud_agc_attack_ms);
        if (dirty_test(&dirty_local, DIRTY_RXA_RELEASE))  nvs_set_u16(s_nvs, KEY_RXA_RELEASE, snap->rxaud_agc_release_ms);
        if (dirty_test(&dirty_local, DIRTY_RXA_AGCOFF))   nvs_set_u8(s_nvs, KEY_RXA_AGCOFF, snap->rxaud_agc_off ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_RXA_AMBW))     nvs_set_u8(s_nvs, KEY_RXA_AMBW,   snap->rxaud_am_half_bw_h100);
        if (dirty_test(&dirty_local, DIRTY_HP_MUTE))      nvs_set_u8(s_nvs, KEY_HP_MUTE, snap->hp_mute_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_ACTIVATION)) {
            nvs_set_u8(s_nvs, KEY_ACT_TYPE, snap->act_type);
            nvs_set_str(s_nvs, KEY_ACT_REF, snap->act_ref);
            nvs_set_str(s_nvs, KEY_ACT_SIG, snap->act_sig);
        }
        if (dirty_test(&dirty_local, DIRTY_BP_REGION))   nvs_set_u8(s_nvs, KEY_BP_REGION, snap->bandplan_region);
        if (dirty_test(&dirty_local, DIRTY_DISTANCE_MILES)) nvs_set_u8(s_nvs, KEY_DISTANCE_MILES, snap->distance_in_miles ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FREQ_SEP))       nvs_set_u8(s_nvs, KEY_FREQ_SEP, snap->freq_sep_style);
        if (dirty_test(&dirty_local, DIRTY_CW_DECODE)) nvs_set_u8(s_nvs, KEY_CW_DECODE, snap->cw_decode_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_LOG_VIEW_ALL)) nvs_set_u8(s_nvs, KEY_LOG_VIEW_ALL, snap->log_view_all ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_CW_ROWS))   nvs_set_u8(s_nvs, KEY_CW_ROWS,   snap->cw_decode_rows);
        if (dirty_test(&dirty_local, DIRTY_RIT_PILL_SHOW)) nvs_set_u8(s_nvs, KEY_RIT_PILL_SHOW, snap->rit_pill_show ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_STILL_VIEW))   nvs_set_u8(s_nvs, KEY_STILL_VIEW,   snap->still_view ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_SPUR_SUP))      nvs_set_u8(s_nvs, KEY_SPUR_SUP, snap->spur_mode);
        if (dirty_test(&dirty_local, DIRTY_FT8_EARLY_DEC)) nvs_set_u8(s_nvs, KEY_FT8_EARLY_DEC, snap->ft8_early_decode ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_GREYLIST_EN))   nvs_set_u8(s_nvs, KEY_GREYLIST_EN,   snap->greylist_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_TXBAND_OFF))    nvs_set_u8(s_nvs, KEY_TXBAND_OFF,    snap->tx_band_guard_off ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_TXSUBNET))      nvs_set_u8(s_nvs, KEY_TXSUBNET,      snap->tx_subnet_interlock ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_PSKREP_EN))     nvs_set_u8(s_nvs, KEY_PSKREP_EN,     snap->pskreporter_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_PSK_RX_EN))     nvs_set_u8(s_nvs, KEY_PSK_RX_EN,     snap->psk_rx_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_BT_MOUSE_EN))   nvs_set_u8(s_nvs, KEY_BT_MOUSE_EN,   snap->bt_mouse_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_CLUSTER_EN))    nvs_set_u8(s_nvs, KEY_CLUSTER_EN,    snap->cluster_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_SPOTS_MODE_FLT)) nvs_set_u8(s_nvs, KEY_SPOTS_MODE_FLT, snap->spots_mode_filter ? 1 : 0);
    if (dirty_test(&dirty_local, DIRTY_SPOTS_EN))      nvs_set_u8(s_nvs, KEY_SPOTS_EN,      snap->spots_en ? 1 : 0);
    if (dirty_test(&dirty_local, DIRTY_RBN_EN))        nvs_set_u8(s_nvs, KEY_RBN_EN,        snap->rbn_en ? 1 : 0);
    if (dirty_test(&dirty_local, DIRTY_SOTA_EN))       nvs_set_u8(s_nvs, KEY_SOTA_EN,       snap->sota_en ? 1 : 0);
    if (dirty_test(&dirty_local, DIRTY_OTA_AUTODL))    nvs_set_u8(s_nvs, KEY_OTA_AUTODL,    snap->ota_autodl ? 1 : 0);
    if (dirty_test(&dirty_local, DIRTY_DRAWER_EXPERT)) nvs_set_u8(s_nvs, KEY_DRAWER_EXPERT, snap->drawer_expert ? 1 : 0);
    if (dirty_test(&dirty_local, DIRTY_WIFI_KNOWN)) {
        // Known-network list: not part of s_pending (see settings.h), so take a
        // consistent copy under the mutex before writing it out.
        // STATIC: this runs on the settings_flush task, whose stack is 3 KB, and
        // this array is ~590 bytes. Only that one task reaches this code, so a
        // file-local scratch is safe. (Learned the hard way on 2026-08-05: the
        // stack version crash-looped with a stack-protection fault here AND in
        // the system event task.)
        static EXT_RAM_BSS_ATTR wifi_known_t kn[WIFI_KNOWN_MAX];
        uint8_t kn_n;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        memcpy(kn, s_known, sizeof(kn));
        kn_n = (uint8_t)s_known_n;
        xSemaphoreGive(s_mutex);
        nvs_set_blob(s_nvs, KEY_WIFI_KNOWN, kn, (size_t)kn_n * sizeof(wifi_known_t));
    }
    if (dirty_test(&dirty_local, DIRTY_WIFI_PREF)) {
        char pref[33];
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        snprintf(pref, sizeof(pref), "%s", s_wifi_pref_ssid);
        xSemaphoreGive(s_mutex);
        nvs_set_str(s_nvs, KEY_WIFI_PREF_SSID, pref);
    }
    if (dirty_test(&dirty_local, DIRTY_WIFI_STATIC_SSID)) {
        char own[33];
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        snprintf(own, sizeof(own), "%s", s_wifi_static_ssid);
        xSemaphoreGive(s_mutex);
        nvs_set_str(s_nvs, KEY_WIFI_STATIC_SSID, own);
    }
        if (dirty_test(&dirty_local, DIRTY_TX_TONE_HZ))    nvs_set_u16(s_nvs, KEY_TX_TONE_HZ,   snap->tx_tone_hz);
        if (dirty_test(&dirty_local, DIRTY_TX_TONE_HOLD))  nvs_set_u8(s_nvs, KEY_TX_TONE_HOLD,  snap->tx_tone_hold ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FT8_SYNC_LINES)) nvs_set_u8(s_nvs, KEY_FT8_SYNC_LINES, snap->ft8_sync_lines ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FIELD_DAY_EN)) nvs_set_u8(s_nvs, KEY_FIELD_DAY_EN, snap->field_day_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FD_CLASS))     nvs_set_str(s_nvs, KEY_FD_CLASS, snap->fd_class);
        if (dirty_test(&dirty_local, DIRTY_FD_SECTION))   nvs_set_str(s_nvs, KEY_FD_SECTION, snap->fd_section);
        if (dirty_test(&dirty_local, DIRTY_SIM_MODE))     nvs_set_u8(s_nvs, KEY_SIM_MODE, snap->sim_mode_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_WSPR_DIAL))    nvs_set_u32(s_nvs, KEY_WSPR_DIAL, snap->wspr_dial_hz);
        if (dirty_test(&dirty_local, DIRTY_WSPR_TX_EN))   nvs_set_u8(s_nvs, KEY_WSPR_TX_EN, snap->wspr_tx_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_WSPR_DUTY))  { nvs_set_u8(s_nvs, KEY_WSPR_DUTY, snap->wspr_rx_cycles);
                                                          nvs_set_u8(s_nvs, KEY_WSPR_SCHED_V, 1); }
        if (dirty_test(&dirty_local, DIRTY_WSPR_BURST)) { nvs_set_u8(s_nvs, KEY_WSPR_BURST, snap->wspr_tx_cycles);
                                                          nvs_set_u8(s_nvs, KEY_WSPR_SCHED_V, 1); }
        if (dirty_test(&dirty_local, DIRTY_WSPR_DBM))     nvs_set_i8(s_nvs, KEY_WSPR_DBM, snap->wspr_tx_dbm);
        if (dirty_test(&dirty_local, DIRTY_WSPR_TONE))    nvs_set_u16(s_nvs, KEY_WSPR_TONE, snap->wspr_tx_tone_hz);
        if (dirty_test(&dirty_local, DIRTY_WSPR_PA)) {
            nvs_set_u8(s_nvs, KEY_WSPR_PARED, snap->wspr_pa_reduce ? 1 : 0);
            nvs_set_u16(s_nvs, KEY_WSPR_PASAVE, snap->wspr_pa_saved_x10);
        }
        if (dirty_test(&dirty_local, DIRTY_WSPR_DUMP))    nvs_set_u8(s_nvs, KEY_WSPR_DUMP, snap->wspr_dump_cycles);
        if (dirty_test(&dirty_local, DIRTY_WSPR_HOPM))    nvs_set_u16(s_nvs, KEY_WSPR_HOPM, snap->wspr_hop_mask);
        if (dirty_test(&dirty_local, DIRTY_WSPR_HOPE))    nvs_set_u8(s_nvs, KEY_WSPR_HOPE, snap->wspr_hop_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FT8_HOPM))     nvs_set_u16(s_nvs, KEY_FT8_HOPM, snap->ft8_hop_mask);
        if (dirty_test(&dirty_local, DIRTY_FT8_HOPDW))    nvs_set_u8(s_nvs, KEY_FT8_HOPDW, snap->ft8_hop_dwell_min);
        if (dirty_test(&dirty_local, DIRTY_FT8_CQPAR))    nvs_set_i8(s_nvs, KEY_FT8_CQPAR, snap->ft8_cq_parity);
        if (dirty_test(&dirty_local, DIRTY_FT8_HOPSPL))   nvs_set_u8(s_nvs, KEY_FT8_HOPSPL, snap->ft8_hop_cq_split ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_WSPR_HOPST))   nvs_set_u8(s_nvs, KEY_WSPR_HOPST, snap->wspr_hop_stay_cycles);
        if (dirty_test(&dirty_local, DIRTY_WSPR_EN))      nvs_set_u8(s_nvs, KEY_WSPR_EN,   snap->wspr_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_WSPR_NET))     nvs_set_u8(s_nvs, KEY_WSPR_NET,  snap->wspr_net_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_FT8_OP_MODE))  nvs_set_u8(s_nvs, KEY_FT8_OP_MODE, snap->ft8_op_mode);
        if (dirty_test(&dirty_local, DIRTY_CHARGE_LIM_EN))  nvs_set_u8(s_nvs, KEY_CHARGE_LIM_EN,  snap->charge_limit_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_CHARGE_LIM_PCT)) nvs_set_u8(s_nvs, KEY_CHARGE_LIM_PCT, snap->charge_limit_pct);
        if (dirty_test(&dirty_local, DIRTY_GPIO_RELAY)) {
            nvs_set_u8 (s_nvs, KEY_RELAY_PIN,   snap->gpio_relay_pin);
            nvs_set_u8 (s_nvs, KEY_RELAY_LEVEL, snap->gpio_relay_level ? 1 : 0);
            nvs_set_u16(s_nvs, KEY_RELAY_MS,    snap->gpio_relay_ms);
            nvs_set_u8 (s_nvs, KEY_RELAY_SOLO,  snap->gpio_relay_solo ? 1 : 0);
        }
        if (dirty_test(&dirty_local, DIRTY_PORT_A_MODE))
            nvs_set_u8(s_nvs, KEY_PORT_A_MODE, snap->port_a_mode);
        if (dirty_test(&dirty_local, DIRTY_RX_SOURCE))
            nvs_set_u8(s_nvs, KEY_RX_SOURCE, snap->rx_source);
        if (dirty_test(&dirty_local, DIRTY_LINEIN_GAIN))
            nvs_set_u8(s_nvs, KEY_LINEIN_GAIN, snap->line_in_gain_db);
        if (dirty_test(&dirty_local, DIRTY_RESMON_EN))  nvs_set_u8(s_nvs, KEY_RESMON_EN, snap->resmon_en ? 1 : 0);
        if (dirty_test(&dirty_local, DIRTY_RESMON_POS)) {
            nvs_set_i16(s_nvs, KEY_RESMON_DX, snap->resmon_dx);
            nvs_set_i16(s_nvs, KEY_RESMON_DY, snap->resmon_dy);
        }
        if (dirty_test(&dirty_local, DIRTY_DISP_SLEEP))    nvs_set_u8(s_nvs, KEY_DISP_SLEEP, snap->display_sleep_min);
        // State/county ride DIRTY_LOTW_DXCC: the dirty bitmap is full (bits
        // 0-63 all allocated) and all three are only ever written together, so
        // one bit covers them. Re-writing an unchanged dxcc costs nothing.
        if (dirty_test(&dirty_local, DIRTY_LOTW_DXCC)) {
            nvs_set_str(s_nvs, KEY_LOTW_DXCC,   snap->lotw_dxcc);
            nvs_set_str(s_nvs, KEY_LOTW_STATE,  snap->lotw_state);
            nvs_set_str(s_nvs, KEY_LOTW_COUNTY, snap->lotw_county);
        }
        // One bit for all four: they are only ever set together, and a
        // partially-applied network configuration is not a state worth being
        // able to reach.
        if (dirty_test(&dirty_local, DIRTY_WIFI_STATIC)) {
            nvs_set_str(s_nvs, KEY_WIFI_IP,   snap->wifi_ip);
            nvs_set_str(s_nvs, KEY_WIFI_MASK, snap->wifi_mask);
            nvs_set_str(s_nvs, KEY_WIFI_GW,   snap->wifi_gw);
            nvs_set_str(s_nvs, KEY_WIFI_DNS,  snap->wifi_dns);
        }
        if (dirty_test(&dirty_local, DIRTY_LOTW_CQZ))      nvs_set_str(s_nvs, KEY_LOTW_CQZ,  snap->lotw_cqz);
        if (dirty_test(&dirty_local, DIRTY_LOTW_ITUZ))     nvs_set_str(s_nvs, KEY_LOTW_ITUZ, snap->lotw_ituz);
        if (dirty_test(&dirty_local, DIRTY_LOTW_UPLOADED)) nvs_set_u32(s_nvs, KEY_LOTW_UPLOADED, snap->lotw_uploaded_n);

        /* T138: an NVS commit is a flash write with the cache off, and this
         * one fires within 100 ms of any changed setting - so it is the stretch
         * a TOUCH can put on the bus, which is the shape Michael KZ4LY's crash
         * report has ("it crashed when I touched the Tab5"). Marked, not
         * accused: a crumb here at the next boot is evidence, the hypothesis
         * on its own was not. */
        panic_hook_crumb_enter("nvs:settings-commit");
        esp_err_t err = nvs_commit(s_nvs);
        panic_hook_crumb_exit();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "nvs_commit failed: 0x%x", err);
        } else {
            ESP_LOGI(TAG, "flushed dirty=%08lx%08lx%08lx%08lx",
                     (unsigned long)dirty_local.w[3], (unsigned long)dirty_local.w[2],
                     (unsigned long)dirty_local.w[1], (unsigned long)dirty_local.w[0]);
            // Only re-mirror to SD if something that's actually IN the
            // exported file changed — see s_config_export_bits[] above.
            if (dirty_test_any(&dirty_local, s_config_export_bits,
                               sizeof(s_config_export_bits))) {
                sd_archive_mark_config_dirty();
            }
        }
    }
}

/* Stage done by the caller under s_mutex; this marks it and wakes the writer. */
static void urgent_kick_locked(uint32_t bit)
{
    s_urgent |= bit;
    s_urgent_req_gen++;
}

bool settings_urgent_sync(uint32_t timeout_ms)
{
    if (!s_ready || !s_flush_task) return false;
    if (xTaskGetCurrentTaskHandle() == s_flush_task) return true;   /* would wait on itself */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint32_t want = s_urgent_req_gen;
    xSemaphoreGive(s_mutex);
    TickType_t t0 = xTaskGetTickCount();
    while ((int32_t)(s_urgent_done_gen - want) < 0) {
        if (xTaskGetTickCount() - t0 >= pdMS_TO_TICKS(timeout_ms)) return false;
        xTaskNotifyGive(s_flush_task);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return true;
}

// ---- Public API --------------------------------------------------------
void settings_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) {
        ESP_LOGE(TAG, "mutex create failed");
        return;
    }

    esp_err_t err = nvs_flash_init_partition("user_nvs");
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase_partition("user_nvs"));
        err = nvs_flash_init_partition("user_nvs");
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "user_nvs init failed: 0x%x", err);
        return;
    }
    err = nvs_open_from_partition("user_nvs", NVS_NS, NVS_READWRITE, &s_nvs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs_open failed: 0x%x — settings will not persist", err);
        return;
    }

    s_ready = true;

    // Seed s_pending from NVS so the setters' "unchanged, skip write" checks
    // compare against the persisted value, not a zero-initialized struct.
    // Without this, the first call to a setter in a session that happens to
    // match the zero/default value (e.g. settings_set_last_ui_mode(0) when
    // NVS already holds 1) is wrongly treated as a no-op and never written.
    load_from_nvs(&s_pending);
    {   /* T219 record: read here, never lazily - its readers run on cat_poll. */
        uint32_t raw = 0;
        if (nvs_get_u32(s_nvs, KEY_WSPR_DCLRST, &raw) == ESP_OK) s_wspr_dclrst = raw;
    }

    // Spawn the debounced flush task. Low priority — IO, not real-time.
    /* 3072 -> 4608: measured 2026-09-06 with only 232 BYTES of headroom left
       (/api/cmd {"action":"stacks"}), which is one deep call from writing past
       the end - and with CANARY-only checking that write would corrupt a
       neighbour silently rather than fault here. This task already caused a
       crash loop once by taking settings_load_all() on its stack, and CLAUDE.md
       records its bound as 3064 B from that crash dump. The stack is in PSRAM
       (psram_task_create), so the extra 1.5 KB costs no internal RAM. */
    // 4608 -> 7680: that 4608 was itself a bump from a prior crash, measured
    // with only 232 B headroom left. qmx_settings_t grew ~1350 B total this
    // session (#pwrcal) - generous this time, not incremental, after a
    // +1024 bump undershot on the same bug class elsewhere (sd_archive).
    // This task takes a full qmx_settings_t (`snap`) on its own stack every
    // flush cycle.
    s_flush_task = psram_task_create(flush_task, "settings_flush", 7680, NULL, 3, tskNO_AFFINITY);
    ESP_LOGI(TAG, "ready");
}

// Read persisted values straight from NVS (defaults for anything unset).
// Used to seed s_pending at init. Most callers should use settings_load_all(),
// which returns the live staged state (includes not-yet-flushed changes).
static void load_from_nvs(qmx_settings_t *out)
{
    if (!out) return;

    // Start from defaults; overlay whatever NVS has.
    out->db_min     = DEF_DB_MIN;
    out->db_max     = DEF_DB_MAX;
    out->ema_alpha  = DEF_EMA_ALPHA;
    out->iq_enabled = DEF_IQ_ENABLED;
    out->flat_mode  = DEF_FLAT_MODE;
    out->last_vfo_hz = 0;
    out->ft8_freq_hz = 14074000;   // 20m FT8 — sane default so FT8 never opens on an inherited odd VFO
    out->ft4_freq_hz = 14080000;   // 20m FT4 calling frequency (T89)
    out->js8_freq_hz = 14078000;   // 20m JS8 calling frequency (T89)
    out->cw_pitch_hz = DEF_CW_PITCH;
    out->cw_cal_hz   = DEF_CW_CAL;
    out->sb_lowcut_hz = 300;   /* T90: the common SSB transmit low cut */
    out->rit_pill_show = true;   // opt-OUT, so it must be set here and not left zeroed
    /* 500 Hz is today's SSB/digital grid, so an existing unit's behaviour does
       not change when this setting appears. Must be set here, not left zeroed -
       a zeroed default would silently turn snapping OFF for everyone (#347). */
    out->tune_snap_hz = 500;
    /* Decoded CW is ON by default - it is the point of the feature - so like
       rit_pill_show it is an opt-OUT and must be set here, not left zeroed. */
    out->cw_decode_en = true;
    /* log_view_all stays false: the window opens on Today, which is what the
       10-QSO activation count is for. Left zeroed on purpose and noted here
       so the next reader does not take the absence for an oversight. */
    out->cw_decode_rows = DEF_CW_ROWS;
    /* #298: the still display is the DEFAULT. Anyone who prefers the old
     * dial-centred view turns it off in the drawer or web Settings. */
    out->still_view = true;      // opt-OUT, same reason as the line above
    // Spur suppression is opt-IN for now: it nudges the dial 25 Hz to learn a
    // frequency, which is a visible side effect, and it is out with the beta
    // testers before it can be a default.
    out->spur_mode = 0;
    out->zoom_factor = DEF_ZOOM;
    out->colormap_idx = DEF_COLORMAP;
    out->spectrum_h   = DEF_SPECTRUM_H;
    out->brightness_pct = DEF_BRIGHTNESS;
    out->last_ui_mode = DEF_LAST_MODE;
    out->last_unix_time = 0;
    out->date_src       = 0;   /* nobody we trust - the date gets questioned */
    out->gnss_mbus_en   = 0;   /* no M-Bus receiver unless the operator says so */
    out->cq_msg[0][0] = '\0';
    out->cq_msg[1][0] = '\0';
    out->cq_msg[2][0] = '\0';
    out->cq_sel = 0;
    out->cq_max_calls = 0;
    // CW keyer memory defaults: usable out of the box, editable in place.
    // {MYCALL}/{PARK} expand at send time (cw_screen_view.c) so the defaults
    // work for every operator without baking a callsign in.
    strcpy(out->cw_msg[0], "CQ CQ DE {MYCALL} {MYCALL} K");
    strcpy(out->cw_msg[1], "CQ POTA DE {MYCALL} {MYCALL} K");
    /* ⛔ M3 AND M4 NAME THE STATION, because a direct tap and the NEXT
     * button used to send different things from the same memory. NEXT
     * prefixed the captured call (cw_qso.c compose()); tapping M3 on the
     * pane keyed a bare "UR 599 599 BK" addressed to nobody, which on a busy
     * band is a report anyone might take as theirs. With {CALL} in the text
     * both paths send the same words, and compose() skips its prefix when
     * it sees the macro so the call is not sent twice.
     *
     * ⚠ The cost, stated rather than discovered: these two now REFUSE when
     * no station has been captured, with "station (tap the card)". That is
     * already how the NEXT ladder behaved - it returned false without a
     * target - so this makes the direct tap agree with it rather than
     * inventing a new rule. */
    strcpy(out->cw_msg[2], "{CALL} UR 599 599 BK");
    strcpy(out->cw_msg[3], "{CALL} TU 73 EE");
    strcpy(out->cw_msg[4], "AGN AGN BK");
    strcpy(out->cw_msg[5], "QRZ? DE {MYCALL} K");
    // Set B defaults, "Contest" - same structure, 5NN instead of 599 (decided
    // 2026-11-02, see memory/project_cw_macro_set_selector_decided.md).
    // {SERIAL} built 2026-11-03 (T151) - M3 now sends a real serial exchange
    // instead of repeating 5NN where the number belongs; still just a
    // starting point, not a finished contest sheet for every exchange format.
    strcpy(out->cw_msg_b[0], "CQ CQ TEST DE {MYCALL} {MYCALL} K");
    strcpy(out->cw_msg_b[1], "CQ TEST DE {MYCALL} {MYCALL} TEST");
    strcpy(out->cw_msg_b[2], "{CALL} 5NN {SERIAL} BK");
    strcpy(out->cw_msg_b[3], "{CALL} TU 73 EE");
    strcpy(out->cw_msg_b[4], "AGN AGN BK");
    strcpy(out->cw_msg_b[5], "QRZ? DE {MYCALL} K");
    out->cw_msg_set = 0;   // General first - the set that already had real use
    /* ⚠ NO DEFAULT USES {PARK}, and that is on purpose after looking at what
     * it would cost. expand_macros() REFUSES a message whose macro has no
     * value, so putting {PARK} in M2 would stop "CQ POTA" working for
     * everyone who is not activating - a worse failure than the park not
     * being offered. M2 also still says POTA literally; a {PROG} macro taking
     * the word from the running activation has the same refusal problem when
     * nothing is running. Both want an operator decision, not a default. */
    out->cw_park[0] = '\0';
    out->cw_rst_cut_nines = false;
    out->cw_serial_next = 1;
    out->cw_contest_name[0] = '\0';
    out->cw_sim_en = false;
    /* ON from v1.24.0 (operator). It still has no abort for a message in
     * flight - see cw_screen_view.c's header. Shipped as a beta until the
     * operator dropped the label (2026-11-15); the docs state the gap
     * plainly instead. */
    out->cw_page_en = true;
    out->hound_mode   = 0;   // off: Hound changes TX behaviour, so it is opt-in
    out->cq_listen_every = 0;
    out->onboarded = false;
    out->wifi_enabled = DEF_WIFI_ENABLED;
    out->qmx_gps = false;
    out->qmx_time_pushed = false;
    out->freq_kp_calc = false;
    out->freq_kp_dx = 0;
    out->freq_kp_dy = 0;
    out->freq_kp_small = false;
    out->passband_width_hz = 0;
    out->qrz_api_key[0] = '\0';
    out->qrz_uploaded_n = 0;
    out->qrz_lookup_user[0] = '\0';
    out->qrz_lookup_pass[0] = '\0';
    out->hamqth_user[0] = '\0';
    out->hamqth_pass[0] = '\0';
    out->eqsl_user[0] = '\0';
    out->eqsl_pswd[0] = '\0';
    out->eqsl_uploaded_n = 0;
    out->cloudlog_url[0] = '\0';
    out->cloudlog_key[0] = '\0';
    out->cloudlog_station[0] = '\0';
    out->cloudlog_uploaded_n = 0;
    out->rx_audio_en  = DEF_RX_AUD_EN;
    out->binaural_en  = DEF_BINAURAL;
    out->webradio_en  = DEF_WEBRADIO_EN;
    out->rx_audio_vol = DEF_RX_AUD_VOL;
    out->wf_black_db    = DEF_WF_BLACK;
    out->wf_contrast_db = DEF_WF_CONTRAST;
    out->wf_floor_blend = DEF_WF_BLEND;
    out->wf_window      = DEF_WF_WINDOW;
    out->wf_rows_per_s  = DEF_WF_ROWS;
    out->spec_peak_s    = DEF_SPEC_PEAK;
    out->cw_peak_hz     = DEF_CW_PEAK;
    out->display_flip   = false;
    out->qmx_vol_db     = 20;   // fallback slider position only - never sent at boot
    out->ft8_early_decode = true; // on by default (WSJT-X-style fast pounce timing)
    out->greylist_en = false;     // opt-in ("Allow grey-listing", Filter modal)
    out->tx_band_guard_off = false;   // guard ON by default - see settings.h
    out->tx_subnet_interlock = false; // interlock OFF by default - see tx_subnet.h
    // ON by default: contributing reception reports is the norm for FT8
    // software (WSJT-X ships PSK Reporter spotting enabled) and the data is
    // inherently public ham activity. Disclosed in the release notes + manual;
    // the FT8 drawer checkbox turns it off. Inert until callsign+grid are set.
    out->pskreporter_en = true;
    out->psk_rx_en      = false;   // opt-in, see settings.h
    out->bt_mouse_en    = false;   // opt-in, see settings.h
    out->cluster_en     = false;   // opt-in, see settings.h
    out->spots_mode_filter = true;  // ON by default, see settings.h
    // Spots on by default: it is read-only use of a public API, and a feature
    // that draws on the spectrum has to be visible to be discovered. Costs
    // nothing until WiFi is up.
    out->spots_en = true;
    out->rbn_en   = false;   // opt-in: a continuous telnet firehose on a fragile link
    /* ⛔ NEVER PERSISTED ANY MORE - see settings_set_spotmap_en()'s own comment.
     * Always false at boot: the feeds start only when the SELFSPOTTER overlay
     * is actually opened. */
    out->spotmap_en = false;
    out->sota_en  = false;   // opt-in: somebody else's hobby server, see settings.h
    // #239: ON, and the repeat runs are in. Under the exact failing recipe -
    // FT8 with the radio streaming ~48,000 pairs/s and a ~5 minute download -
    // the verify took the hardware watchdog 4 times out of 4 while internal
    // free at verify sat between 8.5 and 11.7 KB. After 14 KB of cold buffers
    // moved to PSRAM it passed twice at 304 s and 328 s with 14.8 and 14.5 KB
    // free, and the MINIMUM free over the whole run went from 2.5 KB to over
    // 10 KB. Same conditions, one variable, opposite result, repeated.
    //
    // Still a real setting, and it must stay one: this pulls 3.3 MB, which is
    // not free on the phone hotspot a POTA operator is using.
    out->ota_autodl = true;
    out->drawer_expert = false;   // a new operator starts on Basic
    out->tx_tone_hz   = 1500;     // conventional FT8 default; = FT8_TX_CQ_DEFAULT_FREQ_HZ
    out->tx_tone_hold = false;    // auto-pick a clear slot, as it always did
    out->bandplan_region = 0;     // 0 = auto (derive from grid)
    // SWR protection ON by default at 3.0:1. The QMX has no SWR foldback of
    // its own on a digital burst, and an FT8 transmission is 12.7 s of key-down
    // into whatever is connected - a disconnected or wrong-band antenna is the
    // normal way this goes wrong in the field. 3.0 is high enough not to trip
    // on a merely mediocre match; the drawer can raise it or turn it off.
    out->swr_limit_x10 = 30;
    out->js8_submode   = 0;    /* Normal - what every station runs */
    /* T132: the alternate submode to ALSO decode, on a duty cycle.
     * 255 (JS8_ALT_OFF) = off, and it is off by default because Fast,
     * Turbo and Slow have never been exchanged with a real JS8Call
     * station - only our own encoder and decoder agree. It costs CPU on
     * core 1 and it must earn that on air first. */
    out->js8_alt_submode = 255;
    /* Defaults mirror rx_audio.h's documented ones (200 / 1.8 / 0.15 / 0.30),
     * which are the values tuned on the air 2026-09-20. */
    out->rxaud_gain_d10       = 20;
    out->rxaud_pan_width_x10  = 18;
    out->rxaud_pan_blend_x100 = 15;
    out->rxaud_pan_ovlp_x100  = 30;
    out->rxaud_agc_attack_ms  = 3;
    out->rxaud_am_half_bw_h100 = 30;   /* 3000 Hz half-bw = a 6 kHz wide AM signal */
    out->rxaud_agc_release_ms = 150;
    out->rxaud_agc_off        = false;   /* tracking AGC, as before */
    out->hp_mute_en           = true;    /* what everyone expects */
    out->act_type   = 0;          // not activating anything
    out->act_ref[0] = '\0';
    memset(&out->ft8_filters, 0, sizeof(out->ft8_filters));
    // n = 0 means "never configured", which ui.c takes as "use the built-in
    // defaults" rather than "the operator deleted every shortcut".
    memset(&out->kbd_bindings, 0, sizeof(out->kbd_bindings));
    out->field_day_en = false;
    out->fd_class[0]  = '\0';
    out->fd_section[0] = '\0';
    out->sim_mode_en = false;
    out->wspr_dial_hz  = 14095600u;   /* 20 m, the busiest WSPR band */
    out->wspr_tx_en    = false;       /* TX off until deliberately enabled */
    out->wspr_rx_cycles = 4;          /* 1 transmit + 4 receive = 10 min, 20% - the long-standing default */
    out->wspr_tx_cycles = 1;
    out->wspr_tx_dbm   = 23;          /* what the code claimed before this was settable */
    out->wspr_tx_tone_hz = 0;         /* 0 = random per burst, the default */
    out->wspr_pa_reduce = true;       /* #290 - protecting the finals is the safe default */
    out->wspr_pa_saved_x10 = 0;       /* nothing outstanding to restore */
    out->wspr_dump_cycles = 0;        /* never dump unless asked */
    out->wspr_hop_mask = 0;           /* nothing ticked until the operator does */
    out->wspr_hop_en   = false;
    out->ft8_hop_mask  = 0;           /* FT8 hopping off until bands are ticked */
    out->ft8_hop_dwell_min = 2;       /* WSJT-X improved's period */
    out->ft8_cq_parity = -1;          /* TXCQ ANY */
    out->ft8_hop_cq_split = false;    /* ANY: the TXCQ setting for the whole stay */
    out->wspr_hop_stay_cycles = 1;    /* one 2-min cycle per band, as before */
    /* LAUNCHED 2026-08-28: the WSPR page is in the swipe cycle by default.
     * It shipped dark behind a seven-tap unlock while the bug rate had not
     * flattened; that is over. Transmitting is still opt-in (wspr_tx_en). */
    out->wspr_en       = true;
    /* ⭐ DEFAULT ON since 2026-11-19, the operator's call: "Never seen it off
     * like this - please make it default on". Reporting is what a WSPR
     * receiver is FOR, and a receiver that hears and says nothing is the
     * surprising state, not the safe one.
     *
     * It reaches only operators who never touched the setting. KEY_WSPR_NET
     * is written solely when DIRTY_WSPR_NET is set - there is no write-all on
     * first boot - so anyone who deliberately switched publishing OFF has a
     * stored 0 that still wins on load. A default change cannot undo a
     * decision somebody made.
     *
     * One gate still stands between this and the air: nothing is sent without
     * a callsign AND grid (status reads "no call/grid"). The heard-twice gate
     * was removed 2026-12-03 on measurement. See net/wsprnet.h. */
    out->wspr_net_en   = true;
    out->ft8_op_mode = 0;     // FT8
    out->charge_limit_en  = DEF_CHARGE_LIM_EN;
    out->charge_limit_pct = DEF_CHARGE_LIM_PCT;
    out->gpio_relay_pin   = DEF_RELAY_PIN;
    out->gpio_relay_level = DEF_RELAY_LEVEL;
    out->gpio_relay_ms    = DEF_RELAY_MS;
    out->gpio_relay_solo  = DEF_RELAY_SOLO;
    /* Absent key == relay. This is the upgrade guarantee: a board that has
     * never heard of the Unit GPS boots with both pins driven exactly as they
     * were before the setting existed (task 2.4's READ BACK check). */
    out->port_a_mode      = PORT_A_MODE_RELAY;
    out->rx_source        = RX_SOURCE_QMX_USB;
    out->line_in_gain_db  = 0;   /* see LINE_IN_GAIN_DB_MAX in settings.h */
    out->freq_sep_style   = 0;   /* #302: the punctuation the Tab5 has always
                                    shown - a stored preference is the only
                                    thing that changes it, so nobody sees a
                                    different readout by upgrading. */
    out->resmon_en = false;
    out->resmon_dx = 0;
    out->resmon_dy = 0;
    out->display_sleep_min = 0;
    out->lotw_dxcc[0] = '\0';
    out->lotw_cqz[0] = '\0';
    out->lotw_ituz[0] = '\0';
    out->lotw_state[0] = '\0';
    out->lotw_county[0] = '\0';
    out->lotw_uploaded_n = 0;

    if (!s_ready) {
        ESP_LOGW(TAG, "load_all: NVS not ready, using defaults");
        return;
    }

    float fv;
    uint8_t u8v;
    uint16_t u16v;
    if (nvs_get_float(KEY_DB_MIN,    &fv)) out->db_min    = fv;
    if (nvs_get_float(KEY_DB_MAX,    &fv)) out->db_max    = fv;
    if (nvs_get_float(KEY_EMA_ALPHA, &fv)) out->ema_alpha = fv;
    if (nvs_get_u8(s_nvs, KEY_IQ_ENABLED, &u8v) == ESP_OK) out->iq_enabled = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_FLAT_MODE,  &u8v) == ESP_OK) out->flat_mode  = (u8v != 0);
    nvs_get_u32(s_nvs, KEY_LAST_VFO, &out->last_vfo_hz);
    nvs_get_u32(s_nvs, KEY_FT8_FREQ, &out->ft8_freq_hz);
    nvs_get_u32(s_nvs, KEY_FT4_FREQ, &out->ft4_freq_hz);
    nvs_get_u32(s_nvs, KEY_JS8_FREQ, &out->js8_freq_hz);
    nvs_get_u16(s_nvs, KEY_CW_PITCH, &out->cw_pitch_hz);
    nvs_get_i16(s_nvs, KEY_CW_CAL,   &out->cw_cal_hz);
    nvs_get_u16(s_nvs, KEY_SB_LOWCUT, &out->sb_lowcut_hz);
    { uint32_t bits = 0; if (nvs_get_u32(s_nvs, KEY_ZOOM, &bits) == ESP_OK) memcpy(&out->zoom_factor, &bits, 4); }
    nvs_get_u8(s_nvs, KEY_COLORMAP, &out->colormap_idx);
    nvs_get_u16(s_nvs, KEY_SPECTRUM_H, &out->spectrum_h);
    nvs_get_u8(s_nvs, KEY_BRIGHTNESS, &out->brightness_pct);
    nvs_get_u8(s_nvs, KEY_LAST_MODE, &out->last_ui_mode);
    nvs_get_u32(s_nvs, KEY_LAST_TIME, &out->last_unix_time);
    /* Absent on an upgrade from a build before this existed, which leaves it
     * 0 and makes the first boot ask once. That is the safe direction. */
    nvs_get_u8(s_nvs, KEY_DATE_SRC, &out->date_src);
    nvs_get_u8(s_nvs, KEY_GNSS_MBUS, &out->gnss_mbus_en);

    // Strings: zero buffers first, then read length-bounded.
    out->wifi_ssid[0] = '\0';
    out->wifi_pass[0] = '\0';
    size_t sz = sizeof(out->wifi_ssid);
    nvs_get_str(s_nvs, KEY_WIFI_SSID, out->wifi_ssid, &sz);
    sz = sizeof(out->wifi_pass);
    nvs_get_str(s_nvs, KEY_WIFI_PASS, out->wifi_pass, &sz);

    // FT8 operator identity
    out->my_callsign[0] = '\0';
    sz = sizeof(out->my_callsign);
    nvs_get_str(s_nvs, KEY_MY_CALL, out->my_callsign, &sz);
    out->my_grid[0] = '\0';
    sz = sizeof(out->my_grid);
    nvs_get_str(s_nvs, KEY_MY_GRID, out->my_grid, &sz);
    out->my_state[0] = 0;
    sz = sizeof(out->my_state);
    nvs_get_str(s_nvs, KEY_MY_STATE, out->my_state, &sz);

    // FT8 CQ presets
    sz = sizeof(out->cq_msg[0]); nvs_get_str(s_nvs, KEY_CQ_MSG0, out->cq_msg[0], &sz);
    sz = sizeof(out->cq_msg[1]); nvs_get_str(s_nvs, KEY_CQ_MSG1, out->cq_msg[1], &sz);
    sz = sizeof(out->cq_msg[2]); nvs_get_str(s_nvs, KEY_CQ_MSG2, out->cq_msg[2], &sz);
    nvs_get_u8(s_nvs, KEY_CQ_SEL, &out->cq_sel);
    if (out->cq_sel > 2) out->cq_sel = 0;
    nvs_get_u8(s_nvs, KEY_CQ_MAX, &out->cq_max_calls);
    for (int i = 0; i < 6; i++) {
        char k[12];
        snprintf(k, sizeof(k), KEY_CW_MSG "%d", i);
        sz = sizeof(out->cw_msg[i]);
        nvs_get_str(s_nvs, k, out->cw_msg[i], &sz);   // absent key keeps the default
        snprintf(k, sizeof(k), KEY_CW_MSG_B "%d", i);
        sz = sizeof(out->cw_msg_b[i]);
        nvs_get_str(s_nvs, k, out->cw_msg_b[i], &sz); // absent key keeps the default
    }
    { uint8_t v8 = 0; if (nvs_get_u8(s_nvs, KEY_CW_MSG_SET, &v8) == ESP_OK) out->cw_msg_set = v8 > 1 ? 0 : v8; }
    sz = sizeof(out->cw_park); nvs_get_str(s_nvs, KEY_CW_PARK, out->cw_park, &sz);
    if (nvs_get_u8(s_nvs, KEY_CW_RST_CUT, &u8v) == ESP_OK) out->cw_rst_cut_nines = (u8v != 0);
    nvs_get_u16(s_nvs, KEY_CW_SERIAL, &out->cw_serial_next);
    out->cw_contest_name[0] = '\0';
    sz = sizeof(out->cw_contest_name);
    nvs_get_str(s_nvs, KEY_CW_CONTEST, out->cw_contest_name, &sz);
    { uint8_t v8 = 0; if (nvs_get_u8(s_nvs, KEY_CW_SIM, &v8) == ESP_OK) out->cw_sim_en = v8 != 0; }
    { uint8_t v8 = 0; if (nvs_get_u8(s_nvs, KEY_CW_PAGE_EN, &v8) == ESP_OK) out->cw_page_en = v8 != 0; }
    /* R019. Exact size or nothing - the pwr_cal rule below: a blob of another
     * shape would land its bytes on the wrong fields. valid stays 0 then and
     * rtty_rx keeps its defaults. */
    { settings_rtty_t r; size_t rsz = sizeof(r);
      if (nvs_get_blob(s_nvs, KEY_RTTY, &r, &rsz) == ESP_OK && rsz == sizeof(r)) out->rtty = r; }
    { settings_rtty_contest_t r; size_t rsz = sizeof(r);
      if (nvs_get_blob(s_nvs, KEY_RTTY_CONTEST, &r, &rsz) == ESP_OK && rsz == sizeof(r)) {
          r.name[sizeof r.name - 1] = 0; r.exch[sizeof r.exch - 1] = 0;
          out->rtty_contest = r;
      } }
    nvs_get_u8(s_nvs, KEY_HOUND_MODE, &out->hound_mode);
    nvs_get_u8(s_nvs, KEY_CQ_LISTEN, &out->cq_listen_every);
    nvs_get_u8(s_nvs, KEY_SWR_LIMIT, &out->swr_limit_x10);
    nvs_get_u8(s_nvs, KEY_JS8_SUBMODE, &out->js8_submode);
    nvs_get_u8(s_nvs, KEY_JS8_ALT_SUB, &out->js8_alt_submode);
    nvs_get_u8(s_nvs, KEY_RXA_GAIN,   &out->rxaud_gain_d10);
    nvs_get_u8(s_nvs, KEY_RXA_PWIDTH, &out->rxaud_pan_width_x10);
    nvs_get_u8(s_nvs, KEY_RXA_PBLEND, &out->rxaud_pan_blend_x100);
    nvs_get_u8(s_nvs, KEY_RXA_POVLP,  &out->rxaud_pan_ovlp_x100);
    nvs_get_u8(s_nvs, KEY_RXA_ATTACK,  &out->rxaud_agc_attack_ms);
    nvs_get_u8(s_nvs, KEY_RXA_AMBW,    &out->rxaud_am_half_bw_h100);
    nvs_get_u16(s_nvs, KEY_RXA_RELEASE, &out->rxaud_agc_release_ms);
    { uint8_t b; if (nvs_get_u8(s_nvs, KEY_RXA_AGCOFF, &b) == ESP_OK) out->rxaud_agc_off = (b != 0); }
    { uint8_t b; if (nvs_get_u8(s_nvs, KEY_HP_MUTE,    &b) == ESP_OK) out->hp_mute_en     = (b != 0); }
    nvs_get_u8(s_nvs, KEY_ACT_TYPE, &out->act_type);
    out->act_sig[0] = '\0';
    sz = sizeof(out->act_sig);
    nvs_get_str(s_nvs, KEY_ACT_SIG, out->act_sig, &sz);
    out->act_ref[0] = '\0';
    sz = sizeof(out->act_ref);
    nvs_get_str(s_nvs, KEY_ACT_REF, out->act_ref, &sz);
    if (!out->act_ref[0]) out->act_type = 0;   // a reference-less activation is none

    if (nvs_get_u8(s_nvs, KEY_ONBOARDED,  &u8v) == ESP_OK) out->onboarded  = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_WIFI_ENABLED, &u8v) == ESP_OK) out->wifi_enabled = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_QMX_GPS,      &u8v) == ESP_OK) out->qmx_gps      = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_QMX_TPUSH,    &u8v) == ESP_OK) out->qmx_time_pushed = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_FREQ_KP_CALC, &u8v) == ESP_OK) out->freq_kp_calc = (u8v != 0);
    {
        int16_t i16v;
        if (nvs_get_i16(s_nvs, KEY_FREQ_KP_DX, &i16v) == ESP_OK) out->freq_kp_dx = i16v;
        if (nvs_get_i16(s_nvs, KEY_FREQ_KP_DY, &i16v) == ESP_OK) out->freq_kp_dy = i16v;
    }
    if (nvs_get_u8(s_nvs, KEY_FREQ_KP_SMALL, &u8v) == ESP_OK) out->freq_kp_small = (u8v != 0);
    {
        uint32_t u32v;
        if (nvs_get_u32(s_nvs, KEY_PASSBAND_HZ, &u32v) == ESP_OK) out->passband_width_hz = u32v;
    }
    out->qrz_api_key[0] = '\0';
    sz = sizeof(out->qrz_api_key);
    nvs_get_str(s_nvs, KEY_QRZ_KEY, out->qrz_api_key, &sz);
    nvs_get_u32(s_nvs, KEY_QRZ_UPLOADED, &out->qrz_uploaded_n);
    out->qrz_lookup_user[0] = '\0';
    sz = sizeof(out->qrz_lookup_user);
    nvs_get_str(s_nvs, KEY_QRZ_LU_USER, out->qrz_lookup_user, &sz);
    out->qrz_lookup_pass[0] = '\0';
    sz = sizeof(out->qrz_lookup_pass);
    nvs_get_str(s_nvs, KEY_QRZ_LU_PASS, out->qrz_lookup_pass, &sz);
    out->hamqth_user[0] = '\0';
    sz = sizeof(out->hamqth_user);
    nvs_get_str(s_nvs, KEY_HQ_USER, out->hamqth_user, &sz);
    out->hamqth_pass[0] = '\0';
    sz = sizeof(out->hamqth_pass);
    nvs_get_str(s_nvs, KEY_HQ_PASS, out->hamqth_pass, &sz);
    out->eqsl_user[0] = '\0';
    sz = sizeof(out->eqsl_user);
    nvs_get_str(s_nvs, KEY_EQSL_USER, out->eqsl_user, &sz);
    out->eqsl_pswd[0] = '\0';
    sz = sizeof(out->eqsl_pswd);
    nvs_get_str(s_nvs, KEY_EQSL_PSWD, out->eqsl_pswd, &sz);
    nvs_get_u32(s_nvs, KEY_EQSL_UPLOADED, &out->eqsl_uploaded_n);
    out->cloudlog_url[0] = '\0';
    sz = sizeof(out->cloudlog_url);
    nvs_get_str(s_nvs, KEY_CL_URL, out->cloudlog_url, &sz);
    out->cloudlog_key[0] = '\0';
    sz = sizeof(out->cloudlog_key);
    nvs_get_str(s_nvs, KEY_CL_KEY, out->cloudlog_key, &sz);
    out->cloudlog_station[0] = '\0';
    sz = sizeof(out->cloudlog_station);
    nvs_get_str(s_nvs, KEY_CL_STATION, out->cloudlog_station, &sz);
    nvs_get_u32(s_nvs, KEY_CL_UPLOADED, &out->cloudlog_uploaded_n);

    if (nvs_get_u8(s_nvs, KEY_RX_AUD_EN, &u8v) == ESP_OK) out->rx_audio_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_BINAURAL, &u8v) == ESP_OK) out->binaural_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_WEBRADIO_EN, &u8v) == ESP_OK) out->webradio_en = (u8v != 0);
    nvs_get_u8(s_nvs, KEY_RX_AUD_VOL, &out->rx_audio_vol);

    if (nvs_get_float(KEY_WF_BLACK,    &fv)) out->wf_black_db    = fv;
    if (nvs_get_float(KEY_WF_CONTRAST, &fv)) out->wf_contrast_db = fv;
    nvs_get_u8(s_nvs, KEY_WF_BLEND,  &out->wf_floor_blend);
    nvs_get_u8(s_nvs, KEY_WF_WINDOW, &out->wf_window);
    /* Waterfall rate: rows/s now, a 1..4x multiplier before. Read the new key
     * first; only if it has never been written does the legacy key decide,
     * x10 to turn a multiplier into rows/s. One-way and unambiguous - once
     * KEY_WF_ROWS exists the legacy value is ignored for good, so a stored 4
     * can never be read as "4 rows/s" on one boot and "40" on the next. */
    if (nvs_get_u8(s_nvs, KEY_WF_ROWS, &out->wf_rows_per_s) != ESP_OK) {
        uint8_t legacy = 0;
        if (nvs_get_u8(s_nvs, KEY_WF_SPEED, &legacy) == ESP_OK &&
            legacy >= 1 && legacy <= 4) {
            out->wf_rows_per_s = (uint8_t)(legacy * 10);
        }
    }
    if (out->wf_floor_blend > 100) out->wf_floor_blend = 100;
    if (out->wf_window > 2)        out->wf_window = 0;
    /* 0 = off is a legal STORED value too, or the setting would not survive
     * a reboot - and the waterfall rate already has history there. Only a
     * value above the range is nonsense worth replacing. */
    if (out->wf_rows_per_s > 40) out->wf_rows_per_s = DEF_WF_ROWS;
    if (nvs_get_u8(s_nvs, KEY_SPEC_PEAK, &out->spec_peak_s) != ESP_OK)
        out->spec_peak_s = DEF_SPEC_PEAK;
    if (out->spec_peak_s > 60) out->spec_peak_s = DEF_SPEC_PEAK;
    if (nvs_get_u16(s_nvs, KEY_CW_PEAK, &out->cw_peak_hz) != ESP_OK)
        out->cw_peak_hz = DEF_CW_PEAK;
    if (out->cw_peak_hz && (out->cw_peak_hz < 40 || out->cw_peak_hz > 1000))
        out->cw_peak_hz = DEF_CW_PEAK;
    if (nvs_get_u8(s_nvs, KEY_DISP_FLIP, &u8v) == ESP_OK) out->display_flip = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_QMX_VOL, &u8v) == ESP_OK) out->qmx_vol_db = (u8v <= 199) ? u8v : 199;
    {
        int16_t i16v;
        if (nvs_get_i16(s_nvs, KEY_CW_TX_OFF, &i16v) == ESP_OK) {
            if (i16v >  1000) i16v =  1000;
            if (i16v < -1000) i16v = -1000;
            out->cw_tx_offset_hz = i16v;
        }
    }
    if (nvs_get_u8(s_nvs, KEY_CW_SEND_WPM, &u8v) == ESP_OK) out->cw_send_wpm = (u8v >= 5 && u8v <= 40) ? u8v : 0;
    if (nvs_get_u8(s_nvs, KEY_CW_KS_REST, &u8v) == ESP_OK) out->cw_ks_restore = u8v;
    if (nvs_get_u8(s_nvs, KEY_BP_REGION, &u8v) == ESP_OK) out->bandplan_region = (u8v <= 3) ? u8v : 0;
    if (nvs_get_u8(s_nvs, KEY_DISTANCE_MILES, &u8v) == ESP_OK) out->distance_in_miles = (u8v != 0);
    /* Anything other than the two known styles falls back to the historical
       one rather than printing something nobody has seen. */
    if (nvs_get_u8(s_nvs, KEY_FREQ_SEP, &u8v) == ESP_OK) out->freq_sep_style = (u8v <= 1) ? u8v : 0;
    if (nvs_get_u8(s_nvs, KEY_CW_DECODE, &u8v) == ESP_OK) out->cw_decode_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_LOG_VIEW_ALL, &u8v) == ESP_OK) out->log_view_all = (u8v != 0);
    /* Only 2 or 4 are offered; anything else on flash is a value this build
       does not know, so it falls back to the default rather than being
       clamped into a shape the UI cannot show. */
    if (nvs_get_u8(s_nvs, KEY_CW_ROWS, &u8v) == ESP_OK && (u8v == 2 || u8v == 4))
        out->cw_decode_rows = u8v;
    if (nvs_get_u8(s_nvs, KEY_RIT_PILL_SHOW, &u8v) == ESP_OK) out->rit_pill_show = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_STILL_VIEW,   &u8v) == ESP_OK) out->still_view = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_SPUR_SUP, &u8v) == ESP_OK) out->spur_mode = (u8v <= 2) ? u8v : 0;
    if (nvs_get_u8(s_nvs, KEY_FT8_EARLY_DEC, &u8v) == ESP_OK) out->ft8_early_decode = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_GREYLIST_EN, &u8v) == ESP_OK) out->greylist_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_TXBAND_OFF, &u8v) == ESP_OK) out->tx_band_guard_off = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_TXSUBNET, &u8v) == ESP_OK) out->tx_subnet_interlock = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_PSKREP_EN, &u8v) == ESP_OK) out->pskreporter_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_PSK_RX_EN, &u8v) == ESP_OK) out->psk_rx_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_BT_MOUSE_EN, &u8v) == ESP_OK) out->bt_mouse_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_CLUSTER_EN, &u8v) == ESP_OK) out->cluster_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_SPOTS_MODE_FLT, &u8v) == ESP_OK) out->spots_mode_filter = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_SPOTS_EN, &u8v) == ESP_OK) out->spots_en = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_RBN_EN,   &u8v) == ESP_OK) out->rbn_en   = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_SOTA_EN,  &u8v) == ESP_OK) out->sota_en  = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_OTA_AUTODL, &u8v) == ESP_OK) out->ota_autodl = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_DRAWER_EXPERT, &u8v) == ESP_OK) out->drawer_expert = (u8v != 0);
    if (nvs_get_u16(s_nvs, KEY_TX_TONE_HZ, &u16v) == ESP_OK) out->tx_tone_hz = u16v;
    if (nvs_get_u8(s_nvs, KEY_TX_TONE_HOLD, &u8v) == ESP_OK) out->tx_tone_hold = (u8v != 0);
    if (nvs_get_u8(s_nvs, KEY_FT8_SYNC_LINES, &u8v) == ESP_OK) out->ft8_sync_lines = (u8v != 0);

    sz = sizeof(out->ft8_filters);
    nvs_get_blob(s_nvs, KEY_FT8_FILT, &out->ft8_filters, &sz);
    nvs_get_u16(s_nvs, KEY_TUNE_SNAP, &out->tune_snap_hz);
    { size_t psz = sizeof(out->cw_profile);
      nvs_get_blob(s_nvs, KEY_CW_PROF, out->cw_profile, &psz); }
    sz = sizeof(out->kbd_bindings);
    nvs_get_blob(s_nvs, KEY_KBD_BIND, &out->kbd_bindings, &sz);
    if (out->kbd_bindings.n > KBD_BINDINGS_MAX) out->kbd_bindings.n = 0;  /* corrupt/older blob */
    /* PWRCAL_STEPS 23 -> 45 (2026-09-15, finer resolution above the QMX's
     * own ~100 mW PC; readback floor) changed pwr_cal_band_t's own byte
     * layout, not just the table's overall length - each row is now a
     * DIFFERENT size, so an old 23-step blob's bytes land on the wrong
     * field boundaries throughout, not just past some trailing cutoff.
     * nvs_get_blob() with a capacity LARGER than what is actually stored
     * still succeeds, silently copying the old bytes into the front of the
     * new (zero-initialised, since s_pending is a static/.bss struct)
     * destination - misread as the new layout, that is live garbage: a
     * non-zero watts_x100[] entry born from noise passes
     * power_cal_voltage_for_dbm()'s own "!= 0" check and could return a
     * fabricated voltage_x10 for CAT to write to the radio. Same "never
     * fabricate" rule as everywhere else calibration data is read - discard
     * anything that is not exactly today's shape rather than trust a
     * partial, misaligned copy. Same precedent as kbd_bindings.n above. */
    sz = sizeof(out->pwr_cal);
    nvs_get_blob(s_nvs, KEY_PWR_CAL, &out->pwr_cal, &sz);
    if (sz != sizeof(out->pwr_cal)) {
        memset(&out->pwr_cal, 0, sizeof(out->pwr_cal));
        ESP_LOGW(TAG, "pwr_cal: stored blob is %u B, expected %u B - discarding "
                      "(an older PWRCAL_STEPS shape); recalibrate to restore it",
                 (unsigned)sz, (unsigned)sizeof(out->pwr_cal));
    }
    sz = sizeof(out->pwr_target);
    nvs_get_blob(s_nvs, KEY_PWR_TARGET, &out->pwr_target, &sz);

    /* Absent means no ceiling, which is the default and the behaviour every
     * build since v1.16.0 has had - so an upgrade changes nothing until the
     * operator sets one. */
    nvs_get_u16(s_nvs, KEY_PA_CEILING, &out->pa_ceiling_x10);

    // Known-network list. Stored as a blob of exactly the used entries, so the
    // returned size gives the count back. A short/absent blob just means "none
    // remembered yet" - never an error worth reporting.
    {
        size_t ksz = sizeof(s_known);
        memset(s_known, 0, sizeof(s_known));
        s_known_n = 0;
        if (nvs_get_blob(s_nvs, KEY_WIFI_KNOWN, s_known, &ksz) == ESP_OK) {
            int n = (int)(ksz / sizeof(wifi_known_t));
            if (n > WIFI_KNOWN_MAX) n = WIFI_KNOWN_MAX;
            // Drop anything with an empty SSID: a truncated or hand-edited blob
            // must not leave a blank entry that the roam scan would try to match.
            for (int i = 0; i < n; i++)
                if (s_known[i].ssid[0]) s_known[s_known_n++] = s_known[i];
        }
    }

    // Designated-preferred network - see s_wifi_pref_ssid's declaration.
    {
        s_wifi_pref_ssid[0] = '\0';
        size_t psz = sizeof(s_wifi_pref_ssid);
        nvs_get_str(s_nvs, KEY_WIFI_PREF_SSID, s_wifi_pref_ssid, &psz);
    }

    // Which SSID the stored static IP belongs to - see s_wifi_static_ssid.
    {
        s_wifi_static_ssid[0] = '\0';
        size_t ssz = sizeof(s_wifi_static_ssid);
        nvs_get_str(s_nvs, KEY_WIFI_STATIC_SSID, s_wifi_static_ssid, &ssz);
    }

    if (nvs_get_u8(s_nvs, KEY_FIELD_DAY_EN, &u8v) == ESP_OK) out->field_day_en = (u8v != 0);
    out->fd_class[0] = '\0';
    sz = sizeof(out->fd_class);
    nvs_get_str(s_nvs, KEY_FD_CLASS, out->fd_class, &sz);
    out->fd_section[0] = '\0';
    sz = sizeof(out->fd_section);
    nvs_get_str(s_nvs, KEY_FD_SECTION, out->fd_section, &sz);

    if (nvs_get_u8(s_nvs, KEY_SIM_MODE, &u8v) == ESP_OK) out->sim_mode_en = (u8v != 0);
    { uint32_t u32v; if (nvs_get_u32(s_nvs, KEY_WSPR_DIAL, &u32v) == ESP_OK) out->wspr_dial_hz = u32v;
      /* ⛔ ONE-TIME MIGRATION: the old 60 m WSPR dial transmitted OUT OF BAND.
       *
       * 5287200 emits at 5288600-5288800, about 63 kHz below the bottom of 60 m
       * in every IARU region (Wolfgang DF1KZ, 2026-10-21 - checked against our
       * own bandplan.c, see main/ui/wspr_screen_view.c's kBands). Correcting
       * the table alone fixes NOBODY who has already chosen 60 m: their
       * selection is this stored u32, and WSPR is one of the six sites that
       * can key the radio with nobody deciding.
       *
       * So the stored value is moved, not just the menu. Narrow on purpose -
       * it matches that one wrong number and nothing else, so an operator who
       * has deliberately tuned somewhere unusual is untouched.
       *
       * ⚠ It is NOT written back here; load must not write. The next save
       * carries it, and until then the corrected value is what the radio is
       * tuned to, which is the part that matters. */
      if (out->wspr_dial_hz == 5287200u) {
          out->wspr_dial_hz = 5364700u;
          ESP_LOGW(TAG, "WSPR 60 m dial 5.287200 was out of band in every region "
                        "- moved to 5.364700 MHz");
      } }
    if (nvs_get_u8(s_nvs, KEY_WSPR_TX_EN, &u8v) == ESP_OK) out->wspr_tx_en = (u8v != 0);
    /* ---- WSPR schedule: two cycle counts, migrated from "1 in N" + bursts ----
     *
     * ⛔ THE STORED BYTES ARE AMBIGUOUS WITHOUT THE VERSION MARKER, and this
     * field has already changed meaning once before (percentage -> "1 in N",
     * 2026-09-12), so reinterpreting in place is exactly the trap that
     * migration was written to avoid. A stored duty of 5 means "one cycle in
     * five", i.e. FOUR receive cycles - read as the new field directly it would
     * become five, and every unit would quietly slip from a 10-minute period to
     * 12 with nothing to see.
     *
     * The mapping is exact rather than approximate: the old period was
     * duty + bursts - 1, and tx = bursts, rx = duty - 1 reproduces it
     * cycle-for-cycle. A unit that upgrades keeps the schedule it had.
     *
     * duty == 0 was the dropdown's "Receive only" row, which is now
     * wspr_tx_cycles == 0. */
    {
        uint8_t ver = 0;
        (void)nvs_get_u8(s_nvs, KEY_WSPR_SCHED_V, &ver);
        uint8_t stored_rx = 0, stored_tx = 0;
        bool have_rx = (nvs_get_u8(s_nvs, KEY_WSPR_DUTY,  &stored_rx) == ESP_OK);
        bool have_tx = (nvs_get_u8(s_nvs, KEY_WSPR_BURST, &stored_tx) == ESP_OK);

        if (ver >= 1) {
            if (have_rx) out->wspr_rx_cycles = (stored_rx >= 1 && stored_rx <= 20) ? stored_rx : 4;
            if (have_tx) out->wspr_tx_cycles = (stored_tx <= 4) ? stored_tx : 1;
        } else if (have_rx || have_tx) {
            /* Old semantics. The 2026-09-12 percentage migration ran on read
             * and was never version-stamped, so a unit can still hold a raw
             * percentage here; fold that in first, with the same exhaustive
             * table, then convert to cycle counts. */
            uint8_t duty = have_rx ? stored_rx : 5;
            static const uint8_t legacy_from[] = { 10, 20, 33, 50 };
            static const uint8_t legacy_to[]   = { 10,  5,  3,  2 };
            for (size_t i = 0; i < sizeof(legacy_from); i++)
                if (duty == legacy_from[i]) { duty = legacy_to[i]; break; }

            uint8_t bursts = (have_tx && stored_tx >= 1 && stored_tx <= 4) ? stored_tx : 1;
            if (duty == 0) {
                out->wspr_tx_cycles = 0;            /* the old "Receive only" row */
                out->wspr_rx_cycles = 4;
            } else {
                if (duty < 2)  duty = 2;            /* period 1 would be continuous TX */
                if (duty > 21) duty = 21;
                out->wspr_tx_cycles = bursts;
                out->wspr_rx_cycles = (uint8_t)(duty - 1);
            }
        }
    }
    { int8_t i8v; if (nvs_get_i8(s_nvs, KEY_WSPR_DBM, &i8v) == ESP_OK) out->wspr_tx_dbm = i8v; }
    { uint16_t u16v; if (nvs_get_u16(s_nvs, KEY_WSPR_TONE, &u16v) == ESP_OK) out->wspr_tx_tone_hz = u16v; }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_WSPR_PARED, &u8v) == ESP_OK) out->wspr_pa_reduce = (u8v != 0); }
    { uint16_t u16v; if (nvs_get_u16(s_nvs, KEY_WSPR_PASAVE, &u16v) == ESP_OK) out->wspr_pa_saved_x10 = u16v; }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_WSPR_DUMP, &u8v) == ESP_OK) out->wspr_dump_cycles = u8v; }
    { uint16_t u16v; if (nvs_get_u16(s_nvs, KEY_WSPR_HOPM, &u16v) == ESP_OK) out->wspr_hop_mask = u16v; }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_WSPR_HOPE, &u8v) == ESP_OK) out->wspr_hop_en = (u8v != 0); }
    { uint16_t u16v; if (nvs_get_u16(s_nvs, KEY_FT8_HOPM, &u16v) == ESP_OK) out->ft8_hop_mask = u16v; }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_FT8_HOPDW, &u8v) == ESP_OK) out->ft8_hop_dwell_min = u8v; }
    { int8_t i8v; if (nvs_get_i8(s_nvs, KEY_FT8_CQPAR, &i8v) == ESP_OK) out->ft8_cq_parity = (i8v == 0 || i8v == 1) ? i8v : -1; }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_FT8_HOPSPL, &u8v) == ESP_OK) out->ft8_hop_cq_split = (u8v != 0); }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_WSPR_HOPST, &u8v) == ESP_OK) out->wspr_hop_stay_cycles = (u8v >= 1 && u8v <= 30) ? u8v : 1; }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_WSPR_EN,   &u8v) == ESP_OK) out->wspr_en   = (u8v != 0); }
    { uint8_t u8v; if (nvs_get_u8(s_nvs, KEY_WSPR_NET,  &u8v) == ESP_OK) out->wspr_net_en = (u8v != 0); }
    if (nvs_get_u8(s_nvs, KEY_FT8_OP_MODE, &u8v) == ESP_OK) out->ft8_op_mode = u8v;
    if (nvs_get_u8(s_nvs, KEY_CHARGE_LIM_EN, &u8v) == ESP_OK) out->charge_limit_en = (u8v != 0);
    nvs_get_u8(s_nvs, KEY_CHARGE_LIM_PCT, &out->charge_limit_pct);
    if (out->charge_limit_pct < 50 || out->charge_limit_pct > 100) out->charge_limit_pct = DEF_CHARGE_LIM_PCT;
    {
        uint8_t rp = out->gpio_relay_pin, rl = out->gpio_relay_level ? 1 : 0;
        nvs_get_u8(s_nvs, KEY_RELAY_PIN, &rp);
        nvs_get_u8(s_nvs, KEY_RELAY_LEVEL, &rl);
        nvs_get_u16(s_nvs, KEY_RELAY_MS, &out->gpio_relay_ms);
        // gpio_relay.c whitelists 53/54 and would refuse anything else at
        // pulse time, so a stored value outside it could never fire - keep
        // the form honest by falling back to the default instead.
        out->gpio_relay_pin   = (rp == 53 || rp == 54) ? rp : DEF_RELAY_PIN;
        out->gpio_relay_level = (rl != 0);
        if (out->gpio_relay_ms < 50 || out->gpio_relay_ms > 5000) out->gpio_relay_ms = DEF_RELAY_MS;
        /* Absent key == both pads driven, so an upgrade changes nothing. */
        uint8_t rs = DEF_RELAY_SOLO ? 1 : 0;
        nvs_get_u8(s_nvs, KEY_RELAY_SOLO, &rs);
        out->gpio_relay_solo = (rs != 0);
    }
    {
        // 0 when the key was never written, so "no key" and "relay" are the
        // same value on purpose - see port_a_mode_normalize().
        uint8_t pm = 0;
        nvs_get_u8(s_nvs, KEY_PORT_A_MODE, &pm);
        out->port_a_mode = port_a_mode_normalize(pm);
    }
    {
        /* 0 when the key was never written, which is the QMX - so an upgrade,
         * a wiped NVS and a deliberate "use the radio" are one value. The
         * normalize also catches a source a NEWER build offered before the
         * operator downgraded: it resolves to the radio rather than leaving a
         * board with no receiver at all. */
        uint8_t rs = 0;
        nvs_get_u8(s_nvs, KEY_RX_SOURCE, &rs);
        out->rx_source = rx_source_normalize(rs);
        uint8_t lg = 0;
        nvs_get_u8(s_nvs, KEY_LINEIN_GAIN, &lg);
        out->line_in_gain_db = line_in_gain_db_normalize(lg);
    }
    if (nvs_get_u8(s_nvs, KEY_RESMON_EN, &u8v) == ESP_OK) out->resmon_en = (u8v != 0);
    nvs_get_i16(s_nvs, KEY_RESMON_DX, &out->resmon_dx);
    nvs_get_i16(s_nvs, KEY_RESMON_DY, &out->resmon_dy);
    if (nvs_get_u8(s_nvs, KEY_DISP_SLEEP, &u8v) == ESP_OK) out->display_sleep_min = u8v;
    sz = sizeof(out->lotw_dxcc);
    nvs_get_str(s_nvs, KEY_LOTW_DXCC, out->lotw_dxcc, &sz);
    sz = sizeof(out->lotw_cqz);
    nvs_get_str(s_nvs, KEY_LOTW_CQZ, out->lotw_cqz, &sz);
    sz = sizeof(out->lotw_ituz);
    nvs_get_str(s_nvs, KEY_LOTW_ITUZ, out->lotw_ituz, &sz);
    sz = sizeof(out->lotw_state);
    nvs_get_str(s_nvs, KEY_LOTW_STATE, out->lotw_state, &sz);
    sz = sizeof(out->lotw_county);
    nvs_get_str(s_nvs, KEY_LOTW_COUNTY, out->lotw_county, &sz);
    nvs_get_u32(s_nvs, KEY_LOTW_UPLOADED, &out->lotw_uploaded_n);
    out->wifi_ip[0] = out->wifi_mask[0] = out->wifi_gw[0] = out->wifi_dns[0] = '\0';
    sz = sizeof(out->wifi_ip);   nvs_get_str(s_nvs, KEY_WIFI_IP,   out->wifi_ip,   &sz);
    sz = sizeof(out->wifi_mask); nvs_get_str(s_nvs, KEY_WIFI_MASK, out->wifi_mask, &sz);
    sz = sizeof(out->wifi_gw);   nvs_get_str(s_nvs, KEY_WIFI_GW,   out->wifi_gw,   &sz);
    sz = sizeof(out->wifi_dns);  nvs_get_str(s_nvs, KEY_WIFI_DNS,  out->wifi_dns,  &sz);

    ESP_LOGI(TAG, "loaded: db=[%.1f..%.1f] ema=%.2f iq=%d",
             out->db_min, out->db_max, out->ema_alpha, out->iq_enabled);
}

/* ⛔ A RUNTIME STACK GUARD WAS TRIED HERE AND REMOVED. Do not re-add it.
 *
 * The idea was sound - callers keep putting this multi-hundred-byte struct on
 * a task that has no room for it, and the rule in CLAUDE.md only ever gets
 * consulted AFTER the crash. So a check was added here to name the offending
 * task in the log.
 *
 * It made things worse, twice, in one session (2026-09-06):
 *   1. It called pxTaskGetStackStart()/pcTaskGetName() before the scheduler
 *      was running - settings_load_all() runs during early boot - and put the
 *      device into a BOOT LOOP.
 *   2. Fixed that, and the check's own frame (plus the ESP_LOGE argument
 *      marshalling when it fires) then overflowed `dxcluster`, a task that was
 *      already close to its limit. It crashed precisely the tasks it existed
 *      to protect.
 *
 * The lesson is about WHERE the check belongs, not whether to check: anything
 * on this path costs stack in every caller, and the callers at risk are by
 * definition the ones with none to spare. A check for this bug class must cost
 * ZERO runtime stack - i.e. a build-time grep, or the count-don't-log pattern
 * the USB patches use (util/usb_patch_counters.c) reported from a task known
 * to be roomy. Not here.
 *
 * The narrow accessors are the real fix and they stay: settings_get_upload_cursors(),
 * settings_get_spots_lane(), settings_get_wifi_static(), settings_wifi_known_count(). */
static EXT_RAM_BSS_ATTR qmx_settings_t s_spare_buf;

qmx_settings_t *settings_buf_alloc(void)
{
    qmx_settings_t *p = heap_caps_calloc(1, sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) return p;
    ESP_LOGE(TAG, "settings buffer: no memory, using the shared spare");
    return &s_spare_buf;
}

void settings_buf_free(qmx_settings_t **p)
{
    if (p && *p && *p != &s_spare_buf) heap_caps_free(*p);
}

void settings_load_all(qmx_settings_t *out)
{
    if (!out) return;
    // Return the live staged state: it's seeded from NVS at init and updated
    // by every setter, so it reflects changes immediately - even before the
    // debounced flush writes them to flash. (Re-reading NVS here would return
    // stale values for up to DEBOUNCE_MS after a set.)
    if (s_ready && s_mutex) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        *out = s_pending;
        xSemaphoreGive(s_mutex);
        return;
    }
    load_from_nvs(out);  // not initialised yet: defaults + whatever NVS has
}

static void mark_dirty(int bit)
{
    if (!s_ready) return;
    if (xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
        dirty_set(&s_dirty, bit);
        s_last_change_tick = xTaskGetTickCount();
        xSemaphoreGive(s_mutex);
    }
}

void settings_set_db_min(float v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.db_min = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DB_MIN);
}

void settings_set_db_max(float v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.db_max = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DB_MAX);
}

void settings_set_ema_alpha(float v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.ema_alpha = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_EMA_ALPHA);
}

void settings_set_iq_enabled(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.iq_enabled = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_IQ_ENABLED);
}

void settings_set_flat_mode(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.flat_mode = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FLAT_MODE);
}

void settings_flush(void)
{
    if (!s_ready) return;
    // Force the debounce timer to expire on next tick.
    if (xSemaphoreTake(s_mutex, portMAX_DELAY) == pdTRUE) {
        s_last_change_tick = 0;
        xSemaphoreGive(s_mutex);
    }
    // Give the flush task a chance to run. Not deterministic, but
    // usually enough.
    vTaskDelay(pdMS_TO_TICKS(200));
}
void settings_set_wifi_ssid(const char *ssid)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (ssid) {
        strncpy(s_pending.wifi_ssid, ssid, sizeof(s_pending.wifi_ssid) - 1);
        s_pending.wifi_ssid[sizeof(s_pending.wifi_ssid) - 1] = '\0';
    } else {
        s_pending.wifi_ssid[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WIFI_SSID);
}

void settings_set_wifi_pass(const char *pass)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (pass) {
        strncpy(s_pending.wifi_pass, pass, sizeof(s_pending.wifi_pass) - 1);
        s_pending.wifi_pass[sizeof(s_pending.wifi_pass) - 1] = '\0';
    } else {
        s_pending.wifi_pass[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WIFI_PASS);
}

void settings_set_last_vfo(uint32_t hz)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.last_vfo_hz == hz) {
        xSemaphoreGive(s_mutex);
        return;  // unchanged, skip the dirty/flush cycle
    }
    s_pending.last_vfo_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_LAST_VFO);
}

void settings_set_ft8_freq_hz(uint32_t hz)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_freq_hz == hz) {
        xSemaphoreGive(s_mutex);
        return;  // unchanged, skip the dirty/flush cycle
    }
    s_pending.ft8_freq_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_FREQ);
}

void settings_set_cw_pitch_hz(uint16_t hz)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_pitch_hz == hz) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.cw_pitch_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_PITCH);
}

void settings_set_colormap_idx(uint8_t idx)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.colormap_idx == idx) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.colormap_idx = idx;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_COLORMAP);
}

void settings_set_spectrum_h(uint16_t px)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.spectrum_h == px) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.spectrum_h = px;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SPECTRUM_H);
}

void settings_set_brightness_pct(uint8_t pct)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.brightness_pct == pct) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.brightness_pct = pct;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_BRIGHTNESS);
}

void settings_set_last_ui_mode(uint8_t mode)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.last_ui_mode == mode) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.last_ui_mode = mode;
    // 64-bit mask: ~(1u<<15) is a 32-bit value that would zero-extend and clear
    // the upper dirty bits (e.g. rx_audio, bits 32/33). Cast keeps them intact.
    dirty_clear_bit(&s_dirty, DIRTY_LAST_MODE);  // written synchronously below; nothing left for flush_task
    xSemaphoreGive(s_mutex);

    // Write immediately rather than via the debounced flush task: a mode
    // toggle is a rare, deliberate action, and if it's followed quickly by
    // a reset (e.g. a firmware flash), the 500ms debounce window can lose
    // it, leaving the device booting back into the mode the user just left.
    nvs_set_u8(s_nvs, KEY_LAST_MODE, mode);
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs_commit (last_ui_mode) failed: 0x%x", err);
    }
}

void settings_set_last_unix_time(uint32_t unix_sec)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.last_unix_time == unix_sec) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.last_unix_time = unix_sec;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_LAST_TIME);
}

void settings_set_date_src(uint8_t src)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.date_src == src) {
        xSemaphoreGive(s_mutex);
        return;
    }
    s_pending.date_src = src;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DATE_SRC);
}

/* The FT8 CQ presets store literal text, so an identity change must carry
 * into them or every preset keeps sending the old call/grid (2026-11-27:
 * bench1 set to OZ1LAV/P still called "CQ OZ1LAV JO65"). Caller holds
 * s_mutex; returns a bit per preset that changed. */
/* Bumped whenever the text the CQ button shows may have changed: a preset,
 * the selection, or the identity an empty slot / a rewritten preset carries.
 * ft8_screen_view.c polls it on taskLVGL - a setter may run on the HTTP task
 * and must not touch an LVGL object (2026-11-27: after a web callsign change
 * the button still read "CQ OZ1LAV/P"). */
static volatile uint32_t s_cq_label_gen;
uint32_t settings_get_cq_label_gen(void) { return s_cq_label_gen; }

static unsigned presets_follow_identity(const char *from, const char *to)
{
    unsigned changed = 0;
    for (int i = 0; i < 3; i++)
        if (ft8_msg_replace_token(s_pending.cq_msg[i], sizeof s_pending.cq_msg[i], from, to))
            changed |= 1u << i;
    return changed;
}

static void mark_presets_dirty(unsigned changed)
{
    for (int i = 0; i < 3; i++)
        if (changed & (1u << i)) mark_dirty(DIRTY_CQ_MSG0 + i);
}

void settings_set_my_callsign(const char *call)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char old[sizeof s_pending.my_callsign];
    memcpy(old, s_pending.my_callsign, sizeof old);
    if (call) {
        strncpy(s_pending.my_callsign, call, sizeof(s_pending.my_callsign) - 1);
        s_pending.my_callsign[sizeof(s_pending.my_callsign) - 1] = '\0';
    } else {
        s_pending.my_callsign[0] = '\0';
    }
    const unsigned changed = presets_follow_identity(old, s_pending.my_callsign);
    if (strcmp(old, s_pending.my_callsign) != 0) s_cq_label_gen++;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_MY_CALL);
    mark_presets_dirty(changed);
}

void settings_set_my_grid(const char *grid)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    /* Presets carry the 4-character square (ft8_cq_modal.c cuts it to four),
     * so old and new are compared at that length. The GPS writes this setter
     * too, so a portable station's CQ follows its square. */
    char old4[5], new4[5];
    snprintf(old4, sizeof old4, "%.4s", s_pending.my_grid);
    if (grid) {
        strncpy(s_pending.my_grid, grid, sizeof(s_pending.my_grid) - 1);
        s_pending.my_grid[sizeof(s_pending.my_grid) - 1] = '\0';
    } else {
        s_pending.my_grid[0] = '\0';
    }
    snprintf(new4, sizeof new4, "%.4s", s_pending.my_grid);
    const unsigned changed = (strlen(old4) == 4 && strlen(new4) == 4)
                           ? presets_follow_identity(old4, new4) : 0;
    if (strcmp(old4, new4) != 0) s_cq_label_gen++;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_MY_GRID);
    mark_presets_dirty(changed);
}

/* Upper-cased and clamped to two letters on the way in, so the comparison in
 * ft8_cq_direction() never has to care how it was typed. Empty clears it. */
void settings_set_my_state(const char *st)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.my_state[0] = '\0';
    if (st && st[0] && st[1]) {
        s_pending.my_state[0] = (char)toupper((unsigned char)st[0]);
        s_pending.my_state[1] = (char)toupper((unsigned char)st[1]);
        s_pending.my_state[2] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_MY_STATE);
}

void settings_set_cq_msg(uint8_t idx, const char *text)
{
    if (!s_ready || idx > 2) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_cq_label_gen++;
    if (text) {
        strncpy(s_pending.cq_msg[idx], text, sizeof(s_pending.cq_msg[idx]) - 1);
        s_pending.cq_msg[idx][sizeof(s_pending.cq_msg[idx]) - 1] = '\0';
    } else {
        s_pending.cq_msg[idx][0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(idx == 0 ? DIRTY_CQ_MSG0 : idx == 1 ? DIRTY_CQ_MSG1 : DIRTY_CQ_MSG2);
}

void settings_set_cq_sel(uint8_t idx)
{
    if (!s_ready || idx > 2) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cq_sel == idx) { xSemaphoreGive(s_mutex); return; }
    s_pending.cq_sel = idx;
    s_cq_label_gen++;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CQ_SEL);
}

void settings_set_cq_max_calls(uint8_t n)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cq_max_calls == n) { xSemaphoreGive(s_mutex); return; }
    s_pending.cq_max_calls = n;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CQ_MAX_CALLS);
}

void settings_set_cw_msg(uint8_t idx, const char *text)
{
    if (!s_ready || idx > 5) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char buf[sizeof(s_pending.cw_msg[0])] = {0};
    if (text) { strncpy(buf, text, sizeof(buf) - 1); }
    if (strcmp(s_pending.cw_msg[idx], buf) == 0) { xSemaphoreGive(s_mutex); return; }
    strcpy(s_pending.cw_msg[idx], buf);
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_MSG0 + idx);
}

// Explicit-set sibling for the CW editor, which knows which set it is
// showing and must not guess from s_pending.cw_msg_set (that would make a
// save land in whichever set a web/CAT write happened to switch to mid-edit).
// set==0 behaves exactly like settings_set_cw_msg(); config_io.c's import
// keeps calling that one directly, so set A's NVS round-trip is unchanged.
void settings_set_cw_msg_for_set(uint8_t set, uint8_t idx, const char *text)
{
    if (set == 0) { settings_set_cw_msg(idx, text); return; }
    if (!s_ready || idx > 5) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char buf[sizeof(s_pending.cw_msg_b[0])] = {0};
    if (text) { strncpy(buf, text, sizeof(buf) - 1); }
    if (strcmp(s_pending.cw_msg_b[idx], buf) == 0) { xSemaphoreGive(s_mutex); return; }
    strcpy(s_pending.cw_msg_b[idx], buf);
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_MSG_B);   // one bit for the whole set, see its #define
}

void settings_set_cw_msg_set(uint8_t set)
{
    if (!s_ready || set > 1) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_msg_set == set) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_msg_set = set;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_MSG_SET);
}

void settings_set_cw_park(const char *park)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    char buf[sizeof(s_pending.cw_park)] = {0};
    if (park) { strncpy(buf, park, sizeof(buf) - 1); }
    if (strcmp(s_pending.cw_park, buf) == 0) { xSemaphoreGive(s_mutex); return; }
    strcpy(s_pending.cw_park, buf);
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_PARK);
}

void settings_set_cw_rst_cut_nines(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_rst_cut_nines == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_rst_cut_nines = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_RST_CUT);
}

bool settings_get_cw_rst_cut_nines(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.cw_rst_cut_nines;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_cw_serial_next(uint16_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_serial_next == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_serial_next = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_SERIAL);
}

uint16_t settings_get_cw_serial_next(void)
{
    if (!s_ready) return 1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.cw_serial_next;
    xSemaphoreGive(s_mutex);
    return v;
}

uint16_t settings_cw_serial_advance(void)
{
    if (!s_ready) return 1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t sent = s_pending.cw_serial_next;
    s_pending.cw_serial_next = sent + 1;   // wraps past 65535, same as every other u16 counter here
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_SERIAL);
    return sent;
}

void settings_set_cw_contest_name(const char *name)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (name) {
        strncpy(s_pending.cw_contest_name, name, sizeof(s_pending.cw_contest_name) - 1);
        s_pending.cw_contest_name[sizeof(s_pending.cw_contest_name) - 1] = '\0';
    } else {
        s_pending.cw_contest_name[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_CONTEST);
}

void settings_get_cw_contest_name(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(out, out_sz, "%s", s_pending.cw_contest_name);
    xSemaphoreGive(s_mutex);
}

void settings_set_cw_sim_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_sim_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_sim_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_SIM);
}

void settings_get_cw_park(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(out, out_sz, "%s", s_pending.cw_park);
    xSemaphoreGive(s_mutex);
}

void settings_set_cw_page_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_page_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_page_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_PAGE_EN);
}

/* Narrow for the same measured reason as settings_get_cw_sim_en() below:
 * left_drawer_build() and ui_apply_saved_mode_view() both call this, and both
 * run on stacks that a 3.9 kB qmx_settings_t local would overflow. WSPR's
 * equivalent gate does use settings_load_all(), which is a hazard inherited
 * rather than copied - do not follow it here. */
void settings_set_rtty(const settings_rtty_t *r)
{
    if (!s_ready || !r) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool same = memcmp(&s_pending.rtty, r, sizeof(*r)) == 0;
    if (!same) s_pending.rtty = *r;
    xSemaphoreGive(s_mutex);
    if (!same) mark_dirty(DIRTY_RTTY);
}

void settings_set_rtty_contest(const settings_rtty_contest_t *c)
{
    if (!s_ready || !c) return;
    settings_rtty_contest_t v = *c;
    v.name[sizeof v.name - 1] = 0;
    v.exch[sizeof v.exch - 1] = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool same = memcmp(&s_pending.rtty_contest, &v, sizeof v) == 0;
    if (!same) s_pending.rtty_contest = v;
    xSemaphoreGive(s_mutex);
    if (!same) mark_dirty(DIRTY_RTTY_CONTEST);
}

void settings_get_rtty_contest(settings_rtty_contest_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (s_ready) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        *out = s_pending.rtty_contest;
        xSemaphoreGive(s_mutex);
    }
    if (out->serial_next == 0) out->serial_next = 1;
}

void settings_get_rtty(settings_rtty_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = s_pending.rtty;
    xSemaphoreGive(s_mutex);
}

bool settings_get_cw_page_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.cw_page_en;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow (#409): ft8_qso.c's rearm_current() reads this from whatever task
// re-arms a CQ run, which now includes the httpd worker task via the web
// tone-apply path - see settings_get_sim_mode_en()'s comment for the crash
// this class of bug produces.
uint8_t settings_get_cq_max_calls(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.cq_max_calls;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_hound_mode(uint8_t m)
{
    if (!s_ready) return;
    if (m > 2) m = 2;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.hound_mode == m) { xSemaphoreGive(s_mutex); return; }
    s_pending.hound_mode = m;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_HOUND_MODE);
}

void settings_set_onboarded(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.onboarded == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.onboarded = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_ONBOARDED);
}

void settings_set_zoom_factor(float v)
{
    if (v < 1.0f) v = 1.0f;
    if (v > 24.0f) v = 24.0f;
    uint32_t bits; memcpy(&bits, &v, 4);
    uint32_t cur_bits; memcpy(&cur_bits, &s_pending.zoom_factor, 4);
    if (bits == cur_bits) return;
    s_pending.zoom_factor = v;
    mark_dirty(DIRTY_ZOOM);
}
void settings_set_cw_cal_hz(int16_t hz)
{
    if (hz < -200) hz = -200;
    if (hz >  200) hz =  200;
    if (s_pending.cw_cal_hz == hz) {
        return;
    }
    s_pending.cw_cal_hz = hz;
    mark_dirty(DIRTY_CW_CAL);
}

/* T89: one place that maps a sub-mode to its slot. Every caller goes through
 * here, so the three cannot drift apart the way a switch at each call site
 * would. 1 = FT4, 2 = JS8, anything else = FT8. */
uint32_t settings_get_ftx_freq_hz(uint8_t op_mode)
{
    SETTINGS_ON_HEAP(c); settings_load_all(c);
    switch (op_mode) {
        case 1:  return c->ft4_freq_hz;
        case 2:  return c->js8_freq_hz;
        default: return c->ft8_freq_hz;
    }
}
void settings_set_ftx_freq_hz(uint8_t op_mode, uint32_t hz)
{
    switch (op_mode) {
        case 1:
            if (s_pending.ft4_freq_hz == hz) return;
            s_pending.ft4_freq_hz = hz; mark_dirty(DIRTY_FT4_FREQ); break;
        case 2:
            if (s_pending.js8_freq_hz == hz) return;
            s_pending.js8_freq_hz = hz; mark_dirty(DIRTY_JS8_FREQ); break;
        default:
            settings_set_ft8_freq_hz(hz); break;
    }
}

uint16_t settings_get_sb_lowcut_hz(void)
{
    if (!s_ready || !s_mutex) return 300;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.sb_lowcut_hz;
    xSemaphoreGive(s_mutex);
    return v;
}
void settings_set_sb_lowcut_hz(uint16_t hz)
{
    if (hz > 600) hz = 600;
    if (s_pending.sb_lowcut_hz == hz) return;
    s_pending.sb_lowcut_hz = hz;
    mark_dirty(DIRTY_SB_LOWCUT);
}

void settings_set_ft8_filters(const ft8_filters_t *f)
{
    if (!s_ready || !f) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.ft8_filters = *f;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_FILT);
}

// Narrow accessor for ft8_qso_advance()'s busy-abandon (issue #30).
bool settings_get_ft8_keep_calling_busy(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.keep_calling_busy;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow accessor for the decode-row tap (ft8_screen_view.c row_activate),
// on taskLVGL - same reason as settings_get_ft8_skip_tx1() below.
bool settings_get_ft8_tap_auto_work(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.tap_auto_work;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow accessor: ft8_qso_build_manual_reply() reads this on taskLVGL (it's
// called directly from both ft8_screen_view.c's row touch handler and
// ft8_pileup_modal.c's), where a full qmx_settings_t is the stack-overflow
// class fixed elsewhere in this release.
/* Narrow, for ft8_hop.c: it runs on httpd (/api/status) and taskLVGL (the
 * Preset button, 1 Hz). A settings_load_all() there put a 4268 B
 * qmx_settings_t on the stack and crashed httpd (Stack protection fault,
 * bench1 2026-11-25, 7005d57a). */
uint16_t settings_get_wspr_hop_mask(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.wspr_hop_mask;
    xSemaphoreGive(s_mutex);
    return v;
}

uint16_t settings_get_ft8_hop_mask(void)
{
    if (!FT8_HOP_ENABLED) return 0;   /* kill switch - settings.h */
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.ft8_hop_mask;
    xSemaphoreGive(s_mutex);
    return v;
}

uint8_t settings_get_ft8_hop_dwell_min(void)
{
    if (!s_ready) return 2;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.ft8_hop_dwell_min;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_ft8_hop_cq_split(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_hop_cq_split;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_ft8_auto_pileup(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.auto_pileup;
    xSemaphoreGive(s_mutex);
    return v;
}

uint8_t settings_get_wspr_hop_stay_cycles(void)
{
    if (!s_ready) return 1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.wspr_hop_stay_cycles;
    xSemaphoreGive(s_mutex);
    return (v >= 1 && v <= 30) ? v : 1;
}

int settings_get_ft8_cq_parity(void)
{
    if (!s_ready) return -1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int v = s_pending.ft8_cq_parity;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_roster_lotw_only(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.roster_lotw_only;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_roster_wavelog(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.roster_wavelog;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_ft8_robot_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.robot_en;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_ft8_skip_tx1(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.ft8_filters.skip_tx1;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_kbd_bindings(const kbd_bindings_t *b)
{
    if (!s_ready || !b) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.kbd_bindings = *b;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_KBD_BIND);
}

/* ---- per-radio calibration: park and check out -----------------------
 * See settings.h for the why. Everything here runs on whichever task learns
 * the radio's identity (the CAT link task today), so it must not put a table
 * on the stack - both are read and written straight out of s_pending under the
 * mutex, and the file I/O is done in chunks with no big local.
 *
 * ⚠ pwr_target (the per-band watts the operator picked) travels WITH the
 * calibration: a target of "2 W on 20 m" is only meaningful against the curve
 * it was chosen from. The declared power for WSPR does NOT - that is an
 * operator's choice about what to put on the air, not a property of the PA. */
#define PCAL_PARK_MAGIC  0x50434131u   /* "PCA1" */

static void pcal_park_path(char *out, size_t n, const char *uid)
{
    snprintf(out, n, "/spiffs/pcal_%.16s.bin", uid);   /* 16 of the 24 hex chars is
                                                        * already 2^64 of identity,
                                                        * and SPIFFS names are short */
}

/* Caller holds s_mutex. */
/* ⚠ The one SPIFFS writer NOT under spiffs_guard (util/spiffs_guard.h): it
 * runs under s_mutex, and the adif delete paths take s_mutex (cursor updates)
 * while holding the guard, so taking the guard here would be a lock-order
 * deadlock. Its ~2.5 KB fits inside SPIFFS_GUARD_MARGIN, so it cannot use up
 * a QSO's reservation between check and write. */
static void pcal_park_locked(const char *uid)
{
    if (!uid || !uid[0]) return;
    bool any = false;
    for (int i = 0; i < PWRCAL_MAX_BANDS; i++)
        if (s_pending.pwr_cal.bands[i].band[0]) { any = true; break; }
    if (!any) return;                 /* nothing worth a file */

    char path[64];
    pcal_park_path(path, sizeof(path), uid);
    FILE *f = fopen(path, "wb");
    if (!f) { ESP_LOGW(TAG, "pwr_cal: cannot park to %s (errno %d)", path, errno); return; }
    const uint32_t magic = PCAL_PARK_MAGIC;
    bool ok = fwrite(&magic, sizeof(magic), 1, f) == 1
           && fwrite(&s_pending.pwr_cal,    sizeof(s_pending.pwr_cal),    1, f) == 1
           && fwrite(&s_pending.pwr_target, sizeof(s_pending.pwr_target), 1, f) == 1;
    /* fsync, not just fclose - CLAUDE.md records the ADIF/SD case where the
     * bytes sat in the filesystem buffer and the file read back empty. */
    if (ok) { fflush(f); ok = (fsync(fileno(f)) == 0); }
    fclose(f);
    ESP_LOGW(TAG, "pwr_cal: parked this radio's calibration to %s (%s)",
             path, ok ? "ok" : "WRITE FAILED");
}

/* Caller holds s_mutex. Returns true if a parked table was restored. */
static bool pcal_checkout_locked(const char *uid)
{
    char path[64];
    pcal_park_path(path, sizeof(path), uid);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint32_t magic = 0;
    bool ok = fread(&magic, sizeof(magic), 1, f) == 1 && magic == PCAL_PARK_MAGIC
           && fread(&s_pending.pwr_cal,    sizeof(s_pending.pwr_cal),    1, f) == 1
           && fread(&s_pending.pwr_target, sizeof(s_pending.pwr_target), 1, f) == 1;
    fclose(f);
    if (!ok) {
        /* A short or corrupt file must not leave HALF a table in place - that
         * would be one radio's rows mixed with another's, which is exactly the
         * failure this whole feature exists to prevent. */
        memset(&s_pending.pwr_cal,    0, sizeof(s_pending.pwr_cal));
        memset(&s_pending.pwr_target, 0, sizeof(s_pending.pwr_target));
        ESP_LOGE(TAG, "pwr_cal: %s is unreadable - starting this radio uncalibrated", path);
    }
    return ok;
}

bool settings_get_radio_uid(char *out, size_t n)
{
    if (!s_ready || !out || n == 0) return false;
    size_t sz = n;
    out[0] = '\0';
    return nvs_get_str(s_nvs, KEY_RADIO_UID, out, &sz) == ESP_OK && out[0];
}

void settings_radio_identity_changed(const char *uid)
{
    if (!s_ready || !uid || !uid[0]) return;   /* 1_03 has no UI; - never guess */

    char known[40] = {0};
    size_t sz = sizeof(known);
    esp_err_t e = nvs_get_str(s_nvs, KEY_RADIO_UID, known, &sz);

    if (e == ESP_OK && strcmp(known, uid) == 0) return;    /* same radio - nothing to do */

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (e == ESP_OK && known[0]) {
        pcal_park_locked(known);
        const bool restored = pcal_checkout_locked(uid);
        ESP_LOGW(TAG, "pwr_cal: RADIO CHANGED %.16s -> %.16s - %s",
                 known, uid, restored ? "restored this radio's own calibration"
                                      : "no calibration stored for it yet");
    } else {
        /* First time we have ever been able to identify the radio. ADOPT the
         * existing table rather than discarding it: it was measured on
         * whatever is attached now, which on any single-radio station is this
         * radio. Throwing away a calibration the operator spent ten minutes
         * per band on, purely because we only just learned how to name the
         * radio, would be the wrong direction to be wrong in. */
        ESP_LOGW(TAG, "pwr_cal: radio identified as %.16s - adopting the existing "
                      "calibration as belonging to it", uid);
    }
    xSemaphoreGive(s_mutex);

    nvs_set_str(s_nvs, KEY_RADIO_UID, uid);
    nvs_commit(s_nvs);
    mark_dirty(DIRTY_PWR_CAL);
    mark_dirty(DIRTY_PWR_TARGET);
}

void settings_set_pwr_cal_band(const char *band, const uint8_t voltage_x10[PWRCAL_STEPS],
                                const uint16_t watts_x100[PWRCAL_STEPS])
{
    if (!s_ready || !band || !band[0] || !voltage_x10 || !watts_x100) return;
    /* ⛔ A SWEEP WITH NO POINTS CLEARS THE BAND, it does not store an empty row.
     * The config import needs a way to REMOVE a calibration - "20m =" with
     * nothing after it - and a row whose band name is set but whose voltages
     * are all zero is worse than no row: it occupies a slot, it is invisible to
     * the export (which skips rows with no points), and it makes the band look
     * calibrated to anything that only checks band[0]. */
    bool has_point = false;
    for (int k = 0; k < PWRCAL_STEPS; k++) if (voltage_x10[k]) { has_point = true; break; }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    pwr_cal_table_t *t = &s_pending.pwr_cal;
    int slot = -1, oldest = -1;
    for (int i = 0; i < PWRCAL_MAX_BANDS; i++) {
        /* ⛔ CASE-INSENSITIVE. adif_log_band_for_freq() returns "20M", but a
         * config file is hand-edited and "20m" is what anyone would type.
         * strncmp() made those two DIFFERENT bands, so an edited file silently
         * grew a duplicate row the firmware would never look at. Caught on the
         * bench 2026-09-18 by round-tripping the export through the import. */
        if (strncasecmp(t->bands[i].band, band, sizeof(t->bands[i].band)) == 0) { slot = i; break; }
        if (t->bands[i].band[0] == '\0' && slot < 0) slot = i;  // first empty, keep looking for an exact match
        if (oldest < 0 || t->bands[i].cal_unix_time < t->bands[oldest].cal_unix_time) oldest = i;
    }
    if (!has_point) {
        /* Clear an EXISTING row; never allocate a slot just to blank it. */
        if (slot >= 0 && t->bands[slot].band[0]) memset(&t->bands[slot], 0, sizeof(t->bands[slot]));
        xSemaphoreGive(s_mutex);
        mark_dirty(DIRTY_PWR_CAL);
        return;
    }
    if (slot < 0) slot = oldest;  // table full and this band isn't in it - replace the stalest row
    pwr_cal_band_t *row = &t->bands[slot];
    memset(row, 0, sizeof(*row));
    strncpy(row->band, band, sizeof(row->band) - 1);
    memcpy(row->voltage_x10, voltage_x10, sizeof(row->voltage_x10));
    memcpy(row->watts_x100, watts_x100, sizeof(row->watts_x100));
    row->cal_unix_time = (uint32_t)time(NULL);
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_PWR_CAL);
}

bool settings_get_pwr_cal_band(const char *band, uint8_t voltage_x10[PWRCAL_STEPS],
                                uint16_t watts_x100[PWRCAL_STEPS])
{
    if (!s_ready || !band || !band[0]) return false;
    bool found = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const pwr_cal_table_t *t = &s_pending.pwr_cal;
    for (int i = 0; i < PWRCAL_MAX_BANDS; i++) {
        if (strncasecmp(t->bands[i].band, band, sizeof(t->bands[i].band)) == 0) {
            if (voltage_x10) memcpy(voltage_x10, t->bands[i].voltage_x10, sizeof(t->bands[i].voltage_x10));
            if (watts_x100)  memcpy(watts_x100,  t->bands[i].watts_x100,  sizeof(t->bands[i].watts_x100));
            found = true;
            break;
        }
    }
    xSemaphoreGive(s_mutex);
    return found;
}

void settings_set_pwr_target_watts(const char *band, uint16_t watts_x100)
{
    if (!s_ready || !band || !band[0]) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    pwr_target_table_t *t = &s_pending.pwr_target;
    int slot = -1;
    for (int i = 0; i < PWRCAL_MAX_BANDS; i++) {
        /* Case-insensitive for the same reason as the calibration table above. */
        if (strncasecmp(t->bands[i].band, band, sizeof(t->bands[i].band)) == 0) { slot = i; break; }
        if (t->bands[i].band[0] == '\0' && slot < 0) slot = i;
    }
    if (watts_x100 == 0) {
        /* Zero watts is not a target, it is "no preference on this band" - so
           it removes the row rather than storing a target of nothing. */
        if (slot >= 0 && t->bands[slot].band[0]) memset(&t->bands[slot], 0, sizeof(t->bands[slot]));
        xSemaphoreGive(s_mutex);
        mark_dirty(DIRTY_PWR_TARGET);
        return;
    }
    if (slot < 0) slot = 0;   /* table somehow full of distinct bands - overwrite the first rather than drop the write */
    strncpy(t->bands[slot].band, band, sizeof(t->bands[slot].band) - 1);
    t->bands[slot].band[sizeof(t->bands[slot].band) - 1] = '\0';
    t->bands[slot].target_w_x100 = watts_x100;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_PWR_TARGET);
}

bool settings_get_pwr_target_watts(const char *band, uint16_t *watts_x100)
{
    if (!s_ready || !band || !band[0]) return false;
    bool found = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const pwr_target_table_t *t = &s_pending.pwr_target;
    for (int i = 0; i < PWRCAL_MAX_BANDS; i++) {
        if (strncasecmp(t->bands[i].band, band, sizeof(t->bands[i].band)) == 0) {
            if (watts_x100) *watts_x100 = t->bands[i].target_w_x100;
            found = true;
            break;
        }
    }
    xSemaphoreGive(s_mutex);
    return found;
}

void settings_set_wifi_enabled(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.wifi_enabled = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WIFI_ENABLED);
}

void settings_set_qmx_gps(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.qmx_gps = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QMX_GPS);
}

void settings_set_qmx_time_pushed(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.qmx_time_pushed = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QMX_TPUSH);
}

void settings_set_freq_kp_calc(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.freq_kp_calc == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.freq_kp_calc = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FREQ_KP_CALC);
}

void settings_set_freq_kp_pos(int16_t dx, int16_t dy)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.freq_kp_dx == dx && s_pending.freq_kp_dy == dy) { xSemaphoreGive(s_mutex); return; }
    s_pending.freq_kp_dx = dx;
    s_pending.freq_kp_dy = dy;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FREQ_KP_POS);
}

void settings_set_freq_kp_small(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.freq_kp_small == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.freq_kp_small = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FREQ_KP_SMALL);
}

void settings_set_passband_width_hz(uint32_t hz)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.passband_width_hz == hz) { xSemaphoreGive(s_mutex); return; }
    s_pending.passband_width_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_PASSBAND_HZ);
}

void settings_set_webradio_en(bool v)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.webradio_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.webradio_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WEBRADIO_EN);
}

bool settings_get_webradio_en(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.webradio_en;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_binaural_en(bool v)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.binaural_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.binaural_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_BINAURAL);
}

bool settings_get_binaural_en(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.binaural_en;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_rx_audio_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.rx_audio_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.rx_audio_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RX_AUD_EN);
}

void settings_set_rx_audio_vol(uint8_t v)
{
    if (!s_ready) return;
    if (v > 100) v = 100;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.rx_audio_vol == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.rx_audio_vol = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RX_AUD_VOL);
}

void settings_set_qrz_api_key(const char *key)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (key) {
        strncpy(s_pending.qrz_api_key, key, sizeof(s_pending.qrz_api_key) - 1);
        s_pending.qrz_api_key[sizeof(s_pending.qrz_api_key) - 1] = '\0';
    } else {
        s_pending.qrz_api_key[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QRZ_KEY);
}

void settings_set_qrz_uploaded_n(uint32_t n)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.qrz_uploaded_n == n) { xSemaphoreGive(s_mutex); return; }
    s_pending.qrz_uploaded_n = n;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QRZ_UPLOADED);
}

void settings_set_qrz_lookup_user(const char *user)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (user) {
        strncpy(s_pending.qrz_lookup_user, user, sizeof(s_pending.qrz_lookup_user) - 1);
        s_pending.qrz_lookup_user[sizeof(s_pending.qrz_lookup_user) - 1] = '\0';
    } else {
        s_pending.qrz_lookup_user[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QRZ_LU_USER);
}

void settings_set_qrz_lookup_pass(const char *pass)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (pass) {
        strncpy(s_pending.qrz_lookup_pass, pass, sizeof(s_pending.qrz_lookup_pass) - 1);
        s_pending.qrz_lookup_pass[sizeof(s_pending.qrz_lookup_pass) - 1] = '\0';
    } else {
        s_pending.qrz_lookup_pass[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QRZ_LU_PASS);
}

void settings_set_eqsl_user(const char *user)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (user) {
        strncpy(s_pending.eqsl_user, user, sizeof(s_pending.eqsl_user) - 1);
        s_pending.eqsl_user[sizeof(s_pending.eqsl_user) - 1] = '\0';
    } else {
        s_pending.eqsl_user[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_EQSL_USER);
}

void settings_set_eqsl_pswd(const char *pswd)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (pswd) {
        strncpy(s_pending.eqsl_pswd, pswd, sizeof(s_pending.eqsl_pswd) - 1);
        s_pending.eqsl_pswd[sizeof(s_pending.eqsl_pswd) - 1] = '\0';
    } else {
        s_pending.eqsl_pswd[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_EQSL_PSWD);
}

void settings_set_eqsl_uploaded_n(uint32_t n)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.eqsl_uploaded_n == n) { xSemaphoreGive(s_mutex); return; }
    s_pending.eqsl_uploaded_n = n;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_EQSL_UPLOADED);
}

/* ---- Cloudlog / Wavelog (#171) --------------------------------------------
 * The URL is the operator's own server, so unlike every other upload target it
 * is stored rather than compiled in. util/net_guard.c decides, per upload,
 * whether that address may be spoken to in the clear. */
void settings_set_cloudlog_url(const char *url)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (url) {
        strncpy(s_pending.cloudlog_url, url, sizeof(s_pending.cloudlog_url) - 1);
        s_pending.cloudlog_url[sizeof(s_pending.cloudlog_url) - 1] = '\0';
    } else {
        s_pending.cloudlog_url[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CL_URL);
}

void settings_set_cloudlog_key(const char *key)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (key) {
        strncpy(s_pending.cloudlog_key, key, sizeof(s_pending.cloudlog_key) - 1);
        s_pending.cloudlog_key[sizeof(s_pending.cloudlog_key) - 1] = '\0';
    } else {
        s_pending.cloudlog_key[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CL_KEY);
}

void settings_set_cloudlog_station(const char *station_id)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (station_id) {
        strncpy(s_pending.cloudlog_station, station_id, sizeof(s_pending.cloudlog_station) - 1);
        s_pending.cloudlog_station[sizeof(s_pending.cloudlog_station) - 1] = '\0';
    } else {
        s_pending.cloudlog_station[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CL_STATION);
}

void settings_set_cloudlog_uploaded_n(uint32_t n)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cloudlog_uploaded_n == n) { xSemaphoreGive(s_mutex); return; }
    s_pending.cloudlog_uploaded_n = n;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CL_UPLOADED);
}

void settings_set_wf_black_db(float db)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.wf_black_db = db;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WF_BLACK);
}

void settings_set_wf_contrast_db(float db)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.wf_contrast_db = db;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WF_CONTRAST);
}

void settings_set_wf_floor_blend(uint8_t pct)
{
    if (!s_ready) return;
    if (pct > 100) pct = 100;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wf_floor_blend == pct) { xSemaphoreGive(s_mutex); return; }
    s_pending.wf_floor_blend = pct;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WF_BLEND);
}

void settings_set_wf_window(uint8_t idx)
{
    if (!s_ready) return;
    if (idx > 2) idx = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wf_window == idx) { xSemaphoreGive(s_mutex); return; }
    s_pending.wf_window = idx;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WF_WINDOW);
}

uint8_t settings_get_wf_rows_per_s(void)
{
    if (!s_ready) return DEF_WF_ROWS;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.wf_rows_per_s;
    xSemaphoreGive(s_mutex);
    return v;
}

float settings_get_ema_alpha(void)
{
    if (!s_ready) return DEF_EMA_ALPHA;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    float v = s_pending.ema_alpha;
    xSemaphoreGive(s_mutex);
    return v;
}

uint16_t settings_get_spectrum_h(void)
{
    if (!s_ready) return DEF_SPECTRUM_H;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.spectrum_h;
    xSemaphoreGive(s_mutex);
    return v;
}

uint8_t settings_get_spec_peak_s(void)
{
    if (!s_ready) return DEF_SPEC_PEAK;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.spec_peak_s;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_spec_peak_s(uint8_t secs)
{
    if (!s_ready) return;
    /* Out of range falls back to OFF rather than to a window nobody asked
     * for - the same rule the rows/s setter below states, and 0 is a valid
     * value here too. */
    if (secs > 60) secs = DEF_SPEC_PEAK;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.spec_peak_s == secs) { xSemaphoreGive(s_mutex); return; }
    s_pending.spec_peak_s = secs;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SPEC_PEAK);
}

uint16_t settings_get_cw_peak_hz(void)
{
    if (!s_ready) return DEF_CW_PEAK;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.cw_peak_hz;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_cw_peak_hz(uint16_t hz)
{
    if (!s_ready) return;
    if (hz && hz < 40) hz = 40;
    if (hz > 1000)     hz = DEF_CW_PEAK;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_peak_hz == hz) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_peak_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_PEAK);
}

void settings_set_wf_rows_per_s(uint8_t rows)
{
    if (!s_ready) return;
    /* ⛔ 0 = OFF IS VALID. This clamp used to read `rows < 1 || rows > 40`
     * and silently substituted DEF_WF_ROWS, which is how a POST of 0 came
     * back `{"ok":true}` with the stored value still 10 - measured on the
     * bench 2026-10-22, after the clamps in render.c and webserver.c had
     * already been lifted. Two of four were fixed and the API reported
     * success for the other two, which is the worst shape a guard can take.
     * An out-of-range value still falls back rather than being stored. */
    if (rows > 40) rows = DEF_WF_ROWS;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wf_rows_per_s == rows) { xSemaphoreGive(s_mutex); return; }
    s_pending.wf_rows_per_s = rows;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WF_SPEED);
}

void settings_set_display_flip(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.display_flip == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.display_flip = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DISP_FLIP);
}

void settings_set_qmx_vol_db(uint8_t db)
{
    if (!s_ready) return;
    if (db > 199) db = 199;   // CAT_AF_GAIN_DB_MAX; not including cat.h here
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.qmx_vol_db == db) { xSemaphoreGive(s_mutex); return; }
    s_pending.qmx_vol_db = db;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_QMX_VOL);
}

void settings_set_cw_tx_offset_hz(int16_t hz)
{
    if (!s_ready) return;
    if (hz >  1000) hz =  1000;
    if (hz < -1000) hz = -1000;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_tx_offset_hz == hz) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_tx_offset_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_TX_OFFSET);
}

void settings_set_cw_send_wpm(uint8_t wpm)
{
    if (!s_ready) return;
    if (wpm) wpm = wpm < 5 ? 5 : wpm > 40 ? 40 : wpm;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_send_wpm == wpm) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_send_wpm = wpm;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_SEND_WPM);
}

uint8_t settings_get_cw_send_wpm(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.cw_send_wpm;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_cw_ks_restore(uint8_t wpm_p1)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_ks_restore == wpm_p1) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_ks_restore = wpm_p1;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_KS_REST);
}

uint8_t settings_get_cw_ks_restore(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.cw_ks_restore;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_cq_listen_every(uint8_t n)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cq_listen_every == n) { xSemaphoreGive(s_mutex); return; }
    s_pending.cq_listen_every = n;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CQ_LISTEN);
}

// Narrow, same reason as settings_get_cq_max_calls() (#409).
uint8_t settings_get_cq_listen_every(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.cq_listen_every;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_cluster_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cluster_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.cluster_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CLUSTER_EN);
}

void settings_set_spots_mode_filter(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.spots_mode_filter == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.spots_mode_filter = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SPOTS_MODE_FLT);
}

void settings_set_bt_mouse_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.bt_mouse_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.bt_mouse_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_BT_MOUSE_EN);
}

void settings_set_psk_rx_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.psk_rx_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.psk_rx_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_PSK_RX_EN);
}

void settings_set_activation(uint8_t type, const char *ref)
{
    if (!s_ready) return;
    char clean[16];
    clean[0] = '\0';
    if (ref) {
        // Trim and upper-case: references are case-insensitive in both schemes
        // but the log should carry the canonical form, and an operator typing
        // on glass in a field leaves stray spaces.
        while (*ref == ' ') ref++;
        size_t n = 0;
        while (*ref && n < sizeof(clean) - 1) {
            char c = *ref++;
            clean[n++] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        while (n > 0 && clean[n - 1] == ' ') n--;
        clean[n] = '\0';
    }
    /* ⛔ THE BOUND IS THE TABLE, NOT A LITERAL 2. This read `type > 2` and
     * silently turned every programme past SOTA into "not activating", so
     * WWFF, IOTA, GMA, WCA and WWBOTA built, drew their buttons and did
     * nothing at all. Found by exercising the API after the build passed -
     * the build could not see it, and neither could reading the UI code.
     * settings_activation_type_count() rather than ACT_N because the table
     * is defined further down this file. */
    if (type >= settings_activation_type_count() || !clean[0]) {
        type = 0; clean[0] = '\0';
    }
    if (type == SETTINGS_ACT_OTHER) {        // "Other" needs a programme name
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        bool named = s_pending.act_sig[0] != '\0';
        xSemaphoreGive(s_mutex);
        if (!named) { type = 0; clean[0] = '\0'; }
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool same = (s_pending.act_type == type) && (strcmp(s_pending.act_ref, clean) == 0);
    if (same) { xSemaphoreGive(s_mutex); return; }
    s_pending.act_type = type;
    strncpy(s_pending.act_ref, clean, sizeof(s_pending.act_ref) - 1);
    s_pending.act_ref[sizeof(s_pending.act_ref) - 1] = '\0';
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_ACTIVATION);
}

uint8_t settings_get_activation_type(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t t = s_pending.act_type;
    bool has_ref = s_pending.act_ref[0] != '\0';
    xSemaphoreGive(s_mutex);
    return has_ref ? t : 0;
}

void settings_get_my_callsign(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(out, out_sz, "%s", s_pending.my_callsign);
    xSemaphoreGive(s_mutex);
}

bool settings_get_activation_ref(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return false;
    out[0] = '\0';
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool on = (s_pending.act_type != 0) && (s_pending.act_ref[0] != '\0');
    if (on) snprintf(out, out_sz, "%s", s_pending.act_ref);
    xSemaphoreGive(s_mutex);
    return on;
}

/* ⭐ THE PROGRAMME TABLE. One place, because three things have to agree about
 * every entry: the word that goes in ADIF MY_SIG, the dedicated ADIF field
 * (where one exists), and how many contacts make the activation count.
 *
 * ⛔ THE DEDICATED FIELD IS NOT COSMETIC. ADIF 3.1.6 makes MY_SIG a free-text
 * String with no enumeration, so any programme can be written there - but
 * POTA, SOTA, WWFF and IOTA ALSO have their own fields (MY_POTA_REF,
 * MY_SOTA_REF, MY_WWFF_REF, MY_IOTA), and those are what the SOTA, WWFF and
 * IOTA uploaders read. MY_SIG alone is enough for POTA's own uploader and for
 * nothing else, so both are written. GMA, WCA and WWBOTA have no ADIF field of
 * their own and travel as MY_SIG/MY_SIG_INFO only, which is what their log
 * checkers expect.
 *
 * ⚠ The targets are the programme's own rule, not ours: POTA 10, SOTA 4,
 * WWFF 44. The rest publish no single number, and 0 means the panel shows the
 * count without claiming a threshold - inventing one would tell an operator he
 * can go home when the programme says otherwise.
 *
 * ⛔ IDS ARE PERSISTED IN NVS (act_type). Append only; never renumber. 1 and 2
 * were POTA and SOTA before the others existed and must stay where they are,
 * or a unit updated mid-activation changes programme under the operator. */
static const struct {
    const char *sig;      /* ADIF MY_SIG */
    const char *field;    /* dedicated ADIF field, NULL when the programme has none */
    const char *hint;     /* reference format, for the entry field's placeholder */
    const char *desc;     /* what the programme is, one line for the Activation window */
    uint8_t     target;   /* contacts for a valid activation, 0 = no published number */
} k_act[] = {
    { NULL,     NULL,          NULL,        NULL, 0 },   /* 0 = not activating */
    { "POTA",   "MY_POTA_REF", "DL-0123",
      "Parks on the Air - national, state and regional parks.", 10 },
    { "SOTA",   "MY_SOTA_REF", "OZ/SJ-001",
      "Summits on the Air - mountain tops, scored by height.", 4 },
    { "WWFF",   "MY_WWFF_REF", "DLFF-0123",
      "World Wide Flora & Fauna - nature reserves and protected land.", 44 },
    { "IOTA",   "MY_IOTA",     "EU-005",
      "Islands on the Air - islands and island groups, run by the RSGB.", 0 },
    { "GMA",    NULL,          "DL/BE-001",
      "Global Mountain Activity - summits, huts and castles worldwide.", 0 },
    { "WCA",    NULL,          "DL-00123",
      "World Castles Award - castles and fortifications.", 0 },
    { "WWBOTA", NULL,          "DL-00123",
      "Bunkers on the Air - military bunkers and defence works.", 0 },
    /* 8 = SETTINGS_ACT_OTHER: any other programme, its name kept in act_sig. */
    { "Other",  NULL,          "reference",
      "Any other programme - pick the place under Places nearby.", 0 },
    /* 9.. : one per kind of place. No ADIF field of their own, so MY_SIG. */
    { "LLOTA",  NULL,          "LLDK-0001",
      "Lagos y Lagunas on the Air - lakes and lagoons.", 0 },
    { "ARLHS",  NULL,          "DEN-001",
      "Amateur Radio Lighthouse Society - lighthouses.", 0 },
    { "BOTA",   NULL,          "reference",
      "Beaches on the Air - beaches.", 0 },
    { "MOTA",   NULL,          "X12345",
      "Mills on the Air - windmills and watermills.", 0 },
    { "Towers", NULL,          "DKR-0001",
      "Towers on the Air - lookout and other towers.", 0 },
    { "HOTA",   NULL,          "DK-H0001",
      "History on the Air - historic sites.", 0 },
    { "SIOTA",  NULL,          "VK-ABC1",
      "Silos on the Air - grain silos.", 0 },
    { "PARC",   NULL,          "DK-HO-0070",
      "Protected Area Radio Community - protected areas.", 0 },
    { "PPOTA",  NULL,          "reference",
      "Pueblos y Parajes on the Air - towns and villages.", 0 },
    { "BIWOTA", NULL,          "reference",
      "British Inland Waterways on the Air - canals and rivers.", 0 },
    { "Railways", NULL,        "reference",
      "Railways on the Air - railways and stations.", 0 },
    { "Toilets", NULL,         "reference",
      "Toilets on the Air - public toilets.", 0 },
};
#define ACT_N ((uint8_t)(sizeof(k_act) / sizeof(k_act[0])))

uint8_t settings_activation_type_count(void) { return ACT_N; }

void settings_set_activation_sig(const char *sig)
{
    if (!s_ready || !sig) return;
    char clean[10];
    size_t n = 0;
    for (; *sig && n < sizeof clean - 1; sig++)
        if ((unsigned char)*sig > ' ' && (unsigned char)*sig < 127 && *sig != '<')
            clean[n++] = *sig;
    clean[n] = '\0';
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool same = !strcmp(s_pending.act_sig, clean);
    if (!same) strcpy(s_pending.act_sig, clean);
    xSemaphoreGive(s_mutex);
    if (!same) mark_dirty(DIRTY_ACTIVATION);
}

const char *settings_activation_sig_name_for(uint8_t type)
{
    if (type == SETTINGS_ACT_OTHER && s_ready) {
        static char name[10];
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        snprintf(name, sizeof name, "%s", s_pending.act_sig);
        xSemaphoreGive(s_mutex);
        if (name[0]) return name;
    }
    return (type > 0 && type < ACT_N) ? k_act[type].sig : NULL;
}

const char *settings_activation_other_label(void)
{
    const char *name = settings_activation_sig_name_for(SETTINGS_ACT_OTHER);
    for (uint8_t t = 1; name && t < ACT_N; t++)
        if (t != SETTINGS_ACT_OTHER && !strcmp(k_act[t].sig, name)) return "Other";
    return name;
}

const char *settings_activation_ref_hint(uint8_t type)
{
    return (type > 0 && type < ACT_N) ? k_act[type].hint : NULL;
}

const char *settings_activation_desc(uint8_t type)
{
    return (type > 0 && type < ACT_N) ? k_act[type].desc : NULL;
}

const char *settings_activation_adif_field(void)
{
    uint8_t t = settings_get_activation_type();
    return (t > 0 && t < ACT_N) ? k_act[t].field : NULL;
}

uint8_t settings_activation_target(void)
{
    uint8_t t = settings_get_activation_type();
    return (t > 0 && t < ACT_N) ? k_act[t].target : 0;
}

const char *settings_activation_sig_name(void)
{
    return settings_activation_sig_name_for(settings_get_activation_type());
}

void settings_set_swr_limit_x10(uint8_t v)
{
    if (!s_ready) return;
    if (v != 0 && v < 15) v = 15;    // below 1.5:1 nothing real would ever pass
    if (v > 99) v = 99;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.swr_limit_x10 == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.swr_limit_x10 = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SWR_LIMIT);
}

uint8_t settings_get_swr_limit_x10(void)
{
    if (!s_ready) return 30;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.swr_limit_x10;
    xSemaphoreGive(s_mutex);
    return v;
}

/* ⛔ CLAMPED HERE, NOT AT THE UI. NVS and an imported config file are both
 * writers this module cannot see, and a stored 3 or 7 is not a submode - it
 * would reach ft8_op_mode_protocol() and select whatever the switch's trailing
 * return happens to be. Unknown falls back to Normal, which is the one every
 * station can hear. */
void settings_set_js8_submode(uint8_t v)
{
    if (!s_ready) return;
    if (v != 0 && v != 1 && v != 2 && v != 4) v = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.js8_submode == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.js8_submode = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_JS8_SUBMODE);
}

/* T132: the ALTERNATE submode to decode as well as the primary, on a duty
 * cycle. Same NSUBMODE numbering as settings_set_js8_submode() above, plus
 * 255 for off, and clamped here for exactly the same reason - NVS and an
 * imported config file are writers this module cannot see.
 *
 * ⛔ AN UNKNOWN VALUE FALLS BACK TO OFF, not to Normal. "Normal" is a legal
 * submode but a useless ALTERNATE (it is what we are already decoding), and
 * silently turning a corrupted byte into extra CPU load on core 1 is worse
 * than silently doing nothing. js8_alt_select() refuses it too; this is the
 * outer of the two. */
void settings_set_js8_alt_submode(uint8_t v)
{
    if (!s_ready) return;
    if (v != 1 && v != 2 && v != 4) v = 255;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.js8_alt_submode == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.js8_alt_submode = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_JS8_ALT_SUB);
}

uint8_t settings_get_js8_alt_submode(void)
{
    if (!s_ready) return 255;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.js8_alt_submode;
    xSemaphoreGive(s_mutex);
    return v;
}

uint8_t settings_get_js8_submode(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.js8_submode;
    xSemaphoreGive(s_mutex);
    if (v != 0 && v != 1 && v != 2 && v != 4) v = 0;
    return v;
}

/* ---- RX audio -------------------------------------------------------------
 *
 * Clamps are the ranges rx_audio.h documents, applied HERE rather than trusting
 * the slider: NVS and an imported config file are both writers this module
 * cannot see, and a stored value outside the range would put the DSP somewhere
 * it does not expect. Storing only - the caller applies the live value, because
 * settings.c must not depend on rx_audio. */
#define RXA_SET_U8(field, dirty_bit, lo, hi)          \
    if (!s_ready) return;                             \
    if (v < (lo)) v = (lo);                           \
    if (v > (hi)) v = (hi);                           \
    xSemaphoreTake(s_mutex, portMAX_DELAY);           \
    if (s_pending.field == v) { xSemaphoreGive(s_mutex); return; } \
    s_pending.field = v;                              \
    xSemaphoreGive(s_mutex);                          \
    mark_dirty(dirty_bit)

#define RXA_GET_U8(field, dflt)                       \
    if (!s_ready) return (dflt);                      \
    xSemaphoreTake(s_mutex, portMAX_DELAY);           \
    uint8_t v = s_pending.field;                      \
    xSemaphoreGive(s_mutex);                          \
    return v

/* Same shape as RXA_SET_U8/RXA_GET_U8 above, widened to uint16_t for the
 * release time (needs up to 500, past uint8_t's 255). */
#define RXA_SET_U16(field, dirty_bit, lo, hi)         \
    if (!s_ready) return;                             \
    if (v < (lo)) v = (lo);                           \
    if (v > (hi)) v = (hi);                           \
    xSemaphoreTake(s_mutex, portMAX_DELAY);           \
    if (s_pending.field == v) { xSemaphoreGive(s_mutex); return; } \
    s_pending.field = v;                              \
    xSemaphoreGive(s_mutex);                          \
    mark_dirty(dirty_bit)

#define RXA_GET_U16(field, dflt)                      \
    if (!s_ready) return (dflt);                      \
    xSemaphoreTake(s_mutex, portMAX_DELAY);           \
    uint16_t v = s_pending.field;                     \
    xSemaphoreGive(s_mutex);                          \
    return v

/* 80 -> 150 (ceiling 800 -> 1500): operator's call 2026-09-23 - "better make
 * gain adjust pretty high than too low", not sure Sam is on headphones and
 * the Tab5's internal speaker needs more headroom than the old ceiling gave. */
void settings_set_rxaud_gain_d10(uint8_t v)      { RXA_SET_U8(rxaud_gain_d10,       DIRTY_RXA_GAIN,   5, 150); }
uint8_t settings_get_rxaud_gain_d10(void)        { RXA_GET_U8(rxaud_gain_d10,       20); }
void settings_set_rxaud_pan_width_x10(uint8_t v) { RXA_SET_U8(rxaud_pan_width_x10,  DIRTY_RXA_PWIDTH, 0, 30); }
uint8_t settings_get_rxaud_pan_width_x10(void)   { RXA_GET_U8(rxaud_pan_width_x10,  18); }
void settings_set_rxaud_pan_blend_x100(uint8_t v){ RXA_SET_U8(rxaud_pan_blend_x100, DIRTY_RXA_PBLEND, 0, 50); }
uint8_t settings_get_rxaud_pan_blend_x100(void)  { RXA_GET_U8(rxaud_pan_blend_x100, 15); }
void settings_set_rxaud_pan_ovlp_x100(uint8_t v) { RXA_SET_U8(rxaud_pan_ovlp_x100,  DIRTY_RXA_POVLP,  0, 100); }
uint8_t settings_get_rxaud_pan_ovlp_x100(void)   { RXA_GET_U8(rxaud_pan_ovlp_x100,  30); }
/* Attack/release exposed in ms (the units an operator can reason about);
 * rx_audio.c converts to its per-sample coefficient - see rx_audio_set_agc_attack_ms(). */
/* Stored as the HALF-bandwidth in hundreds of Hz, so the number an operator
 * sees - the whole signal - is twice this: 10 = a 2.0 kHz signal, 50 = a
 * 10.0 kHz one. That is the span amateur AM actually uses, 2.0 kHz
 * brick-walled for heavy QRM up to the 10.0 kHz legal maximum below 29 MHz.
 *
 * ⚠ IT WAS 20..48 (4.0 to 9.6 kHz) and BOTH ENDS WERE WRONG, for the same
 * reason: they were argued from the broadcast band and from the QMX's own
 * filter rather than from the signals this is pointed at. The old comment
 * read "below 2000 Hz an AM filter is narrower than the radio's own fixed
 * 3.2 kHz and there is no reason to go there" - which also compared a
 * half-bandwidth against an audio width, two different quantities.
 *
 * ⛔ THE CEILING STAYS AT 48 (a 9.6 kHz signal). I raised it to 50 for the
 * 10.0 kHz legal maximum and the AM harness falsified it the same hour: the
 * D=4 decimator is already -1.33 dB at 4800 Hz and -2.40 dB at 5000. Nyquist
 * is not the limit, the filter skirt is. 10.0 kHz needs D=2. */
/* ⛔ 100, NOT 48. This clamp is the THIRD place the AM ceiling is written -
 * rx_audio.h has RX_AUDIO_AM_HALF_BW_MAX_HZ and ui.c has the width list - and
 * it is the one that fails SILENTLY: a 10000 Hz half-bandwidth arrives here
 * as 100, was clamped to 48, and the operator's 20.0 kHz pick would have come
 * back as 4.8 kHz after the next boot with nothing said. Raised with D=2 on
 * 2026-10-15; found by checking every writer of the ceiling, not by hearing
 * it. 100 = 10000 Hz = RX_AUDIO_AM_HALF_BW_MAX_HZ / 100. */
void settings_set_rxaud_am_half_bw_h100(uint8_t v) { RXA_SET_U8(rxaud_am_half_bw_h100, DIRTY_RXA_AMBW, 10, 48); }

/* ⛔ CLAMPED ON READ AS WELL AS ON WRITE, and that is the whole point of
 * this not being a bare RXA_GET_U8.
 *
 * The ceiling came DOWN on 2026-10-17, from 100 (20.0 kHz) to 48 (9.6 kHz),
 * when the two widths that needed D=2 were withdrawn. The setter's clamp only
 * ever sees a NEW value - it cannot touch the 50 or 100 already sitting in an
 * upgrader's NVS from v1.19/v1.20. Without this, that operator comes back on
 * a width no list contains: the picker matches nothing, and the stored value
 * survives every boot because nothing rewrites it.
 *
 * This is the same hazard as the bug recorded above, pointing the other way.
 * That one would have stored 20.0 kHz as 4.8 silently; this one would have
 * kept 20.0 kHz alive silently after it was removed. A ceiling that moves has
 * to be enforced wherever the value is READ, not only where it is written. */
uint8_t settings_get_rxaud_am_half_bw_h100(void)
{
    if (!s_ready) return 30;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.rxaud_am_half_bw_h100;
    xSemaphoreGive(s_mutex);
    if (v > 48) {
        ESP_LOGW(TAG, "stored AM bandwidth %u00 Hz is above the 9.6 kHz ceiling "
                      "(10.0/20.0 kHz were withdrawn) - using 9.6 kHz", v);
        v = 48;
    }
    return v;
}
void settings_set_rxaud_agc_attack_ms(uint8_t v)   { RXA_SET_U8(rxaud_agc_attack_ms,   DIRTY_RXA_ATTACK,  1, 50); }
uint8_t settings_get_rxaud_agc_attack_ms(void)     { RXA_GET_U8(rxaud_agc_attack_ms,   3); }
void settings_set_rxaud_agc_release_ms(uint16_t v) { RXA_SET_U16(rxaud_agc_release_ms, DIRTY_RXA_RELEASE, 10, 500); }
uint16_t settings_get_rxaud_agc_release_ms(void)   { RXA_GET_U16(rxaud_agc_release_ms, 150); }

/* Not via the RXA_* macros: those clamp a numeric range, which a bool has
 * none of. Same mutex + dirty-bit shape as settings_set_psk_rx_en(). */
void settings_set_rxaud_agc_off(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.rxaud_agc_off == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.rxaud_agc_off = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RXA_AGCOFF);
}

bool settings_get_rxaud_agc_off(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.rxaud_agc_off;
    xSemaphoreGive(s_mutex);
    return v;
}
void settings_set_hp_mute_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.hp_mute_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.hp_mute_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_HP_MUTE);
}

bool settings_get_hp_mute_en(void)
{
    if (!s_ready) return true;   /* default ON before settings are up */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.hp_mute_en;
    xSemaphoreGive(s_mutex);
    return v;
}


int16_t settings_get_cw_tx_offset_hz(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int16_t v = s_pending.cw_tx_offset_hz;
    xSemaphoreGive(s_mutex);
    return v;
}

/* ---- WSPR transmit, narrowly ----------------------------------------------
 * Two bytes for the callers that need to re-roll the transmit schedule, so
 * neither of them has to put a whole qmx_settings_t on its stack. Both run on
 * tasks that cannot afford one - taskLVGL and httpd - and this board has
 * boot-looped four times on exactly that mistake. Same reason
 * settings_get_cw_tx_offset_hz() above exists. */
bool settings_get_wspr_tx_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.wspr_tx_en;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow: wspr_rx_start() applies the declared power the moment WSPR takes
// ownership of Max. PA voltage, and runs on taskLVGL via ui_set_base_mode().
/* Narrow, for the same reason every other getter here is: the declared-power
 * apply runs on the LVGL thread and on the WSPR slot loop, and a whole
 * qmx_settings_t on either stack is this project's most-repeated crash. */
uint32_t settings_get_wspr_dial_hz(void)
{
    if (!s_ready) return 14095600u;   /* the field's own default - 20 m */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint32_t v = s_pending.wspr_dial_hz;
    xSemaphoreGive(s_mutex);
    return v;
}

uint16_t settings_get_wspr_tx_tone_hz(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.wspr_tx_tone_hz;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_wspr_tx_tone_hz(uint16_t hz)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.wspr_tx_tone_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_TONE);
}

int8_t settings_get_wspr_tx_dbm(void)
{
    if (!s_ready) return 23;   /* the field's own default - 200 mW */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int8_t v = s_pending.wspr_tx_dbm;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow on purpose (#409, 2026-09-17): ft8_tx_arm() used to declare a whole
// qmx_settings_t on its own stack just to read this one bool, in its Digi
// pre-flight. That function runs on WHATEVER task called ft8_tx_arm() -
// taskLVGL and the CAT poll task normally, but also the httpd worker task
// (10 KB stack) when the web UI's tone-apply POST re-arms a running QSO at
// a new tone. Randy N4OPI: picking a new tone and hitting Apply while a QSO
// was ARMED (not actively transmitting) rebooted the Tab5 every time on two
// benches - exactly this task/stack combination. See CLAUDE.md's "Task
// stacks on this board are TINY" - this is the fourth settings_load_all()
// caught doing it, not the first.
bool settings_get_sim_mode_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.sim_mode_en;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow for the same reason, and the reason is measured: usb_replug.c's
// usb_stale_detect_task has a 4096-byte stack and read BOTH simulation flags
// with one settings_load_all(). qmx_settings_t is 3888 bytes today (nm on
// s_pending), so that local alone overflows the stack - the task took a
// breakpoint at 4.740 s of every boot and the device crash-looped. It fitted
// when it was written and stopped fitting because the STRUCT grew, which is
// what makes this class of bug arrive without anyone touching the caller.
bool settings_get_cw_sim_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.cw_sim_en;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow on purpose: the drawer callback and the feed tasks that read this are
// on stacks that cannot afford a whole qmx_settings_t local - see CLAUDE.md's
// "Task stacks on this board are TINY", where that mistake has landed four
// times, three of them from a settings_load_all() that did not look big.
bool settings_get_spotmap_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.spotmap_en;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow, same reason as settings_get_spotmap_en() just above - these four are
// for spots_any_source_enabled() (net/spots.c), which runs on the render task
// (4096 B stack, render.c). It used to call settings_load_all() for a plain
// four-bool OR, i.e. a multi-kilobyte qmx_settings_t local on that stack -
// a FIFTH instance of the exact bug class this file's other narrow getters
// already exist for, caught on hardware as a "Stack protection fault" in
// render, task uptimes as short as 6.8 s and as long as 1514.9 s (so not a
// boot-time race - see CLAUDE.md; reported by the operator as "crasht beim
// schalten vom QMX", a spots-lane repaint triggered by a QMX state change).
bool settings_get_spots_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.spots_en;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_rbn_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.rbn_en;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_cluster_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.cluster_en;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_sota_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.sota_en;
    xSemaphoreGive(s_mutex);
    return v;
}

uint8_t settings_get_wspr_tx_cycles(void)
{
    if (!s_ready) return 1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.wspr_tx_cycles;
    xSemaphoreGive(s_mutex);
    return (v <= 4) ? v : 1;   /* 0 is legitimate here: receive only */
}

uint8_t settings_get_wspr_rx_cycles(void)
{
    if (!s_ready) return 4;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.wspr_rx_cycles;
    xSemaphoreGive(s_mutex);
    /* Never 0. A group with no receive cycles keys the radio continuously and
     * the page never receives - measured on the bench, see settings.h. */
    return (v >= 1 && v <= 20) ? v : 4;
}

uint16_t settings_get_wspr_pa_saved_x10(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.wspr_pa_saved_x10;
    xSemaphoreGive(s_mutex);
    return v;
}

/* ⛔ THIS EXISTS BECAUSE ITS CALLERS RUN ON `sys_evt`, WHOSE STACK IS 2808 B.
 *
 * The static-IP code is driven from the WiFi and IP event handlers, and the
 * first version called settings_load_all() there - a whole qmx_settings_t on a
 * 2808-byte stack. It crashed the device with a Stack protection fault at 8.3 s
 * of every boot, i.e. a boot loop, the moment WiFi came up (2026-08-31).
 *
 * That is the third time this exact bug has been written in wifi.c: CLAUDE.md
 * records a wifi_known_t[6] doing it TWICE on `sys_evt` on 2026-08-05, which is
 * why settings_wifi_known_count() exists. Four 16-byte strings is 64 bytes.
 *
 * Any future event-handler code wanting a setting gets an accessor like this
 * one - never the whole struct. */
void settings_get_wifi_static(char ip[16], char mask[16], char gw[16], char dns[16])
{
    if (ip)   ip[0]   = '\0';
    if (mask) mask[0] = '\0';
    if (gw)   gw[0]   = '\0';
    if (dns)  dns[0]  = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (ip)   memcpy(ip,   s_pending.wifi_ip,   sizeof(s_pending.wifi_ip));
    if (mask) memcpy(mask, s_pending.wifi_mask, sizeof(s_pending.wifi_mask));
    if (gw)   memcpy(gw,   s_pending.wifi_gw,   sizeof(s_pending.wifi_gw));
    if (dns)  memcpy(dns,  s_pending.wifi_dns,  sizeof(s_pending.wifi_dns));
    xSemaphoreGive(s_mutex);
}

/* Two fields, for the same reason as the accessor above - see settings.h. */
/* Narrow, for callers on a feed task - see settings_get_cw_sim_en()'s
   comment. A qmx_settings_t is 3888 bytes and these tasks nest two frames
   that each wanted one. */
void settings_get_my_grid(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(out, out_sz, "%s", s_pending.my_grid);
    xSemaphoreGive(s_mutex);
}

bool settings_get_psk_rx_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.psk_rx_en;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_get_bandplan(uint8_t *region_out, char grid_out[8])
{
    if (region_out) *region_out = 0;
    if (grid_out)   grid_out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (region_out) *region_out = s_pending.bandplan_region;
    if (grid_out)   memcpy(grid_out, s_pending.my_grid, sizeof(s_pending.my_grid));
    xSemaphoreGive(s_mutex);
}

static void set_str_field(char *dst, size_t sz, const char *v, int bit)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(dst, sz, "%s", v ? v : "");
    xSemaphoreGive(s_mutex);
    mark_dirty(bit);
}

void settings_set_hamqth_user(const char *user)
{
    set_str_field(s_pending.hamqth_user, sizeof s_pending.hamqth_user, user, DIRTY_HQ_USER);
}

void settings_set_hamqth_pass(const char *pass)
{
    set_str_field(s_pending.hamqth_pass, sizeof s_pending.hamqth_pass, pass, DIRTY_HQ_PASS);
}

void settings_get_hamqth_creds(char user[40], char pass[40])
{
    if (user) user[0] = '\0';
    if (pass) pass[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (user) memcpy(user, s_pending.hamqth_user, sizeof(s_pending.hamqth_user));
    if (pass) memcpy(pass, s_pending.hamqth_pass, sizeof(s_pending.hamqth_pass));
    xSemaphoreGive(s_mutex);
}

uint8_t settings_get_roster_sub_groups(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.ft8_filters.roster_sub_groups;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_get_qrz_lookup_creds(char user[40], char pass[40])
{
    if (user) user[0] = '\0';
    if (pass) pass[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (user) memcpy(user, s_pending.qrz_lookup_user, sizeof(s_pending.qrz_lookup_user));
    if (pass) memcpy(pass, s_pending.qrz_lookup_pass, sizeof(s_pending.qrz_lookup_pass));
    xSemaphoreGive(s_mutex);
}

/* See the header: small-stack code takes the field, not the struct. */
uint32_t settings_get_last_unix_time(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint32_t v = s_pending.last_unix_time;
    xSemaphoreGive(s_mutex);
    return v;
}

uint8_t settings_get_date_src(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.date_src;
    xSemaphoreGive(s_mutex);
    return v;
}

bool settings_get_gnss_mbus_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = (s_pending.gnss_mbus_en != 0);
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_gnss_mbus_en(bool en)
{
    if (!s_ready) return;
    uint8_t v = en ? 1 : 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.gnss_mbus_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.gnss_mbus_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_GNSS_MBUS);
}

void settings_get_wifi_creds(char ssid[33], char pass[65], bool *enabled_out)
{
    if (ssid) ssid[0] = 0;
    if (pass) pass[0] = 0;
    if (enabled_out) *enabled_out = false;
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (ssid) { strncpy(ssid, s_pending.wifi_ssid, 32); ssid[32] = 0; }
    if (pass) { strncpy(pass, s_pending.wifi_pass, 64); pass[64] = 0; }
    if (enabled_out) *enabled_out = s_pending.wifi_enabled;
    xSemaphoreGive(s_mutex);
}

// Default ON: the RIT pill is a v1.8.0 feature and hiding it by default would make
// it invisible to everyone who never opens the drawer. This is opt-OUT, for
// operators who do not use RIT and do not want the top-right corner spent on it
// (Samuel W7STF).
void settings_set_rit_pill_show(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.rit_pill_show == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.rit_pill_show = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RIT_PILL_SHOW);
}

void settings_set_still_view(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.still_view == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.still_view = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_STILL_VIEW);
}

// Opt-IN. See spur_map.h: enabling it lets the firmware nudge the dial 25 Hz
// when it meets a frequency it has not learned yet, which is a real (if brief)
// side effect on the operator's radio - not something to switch on for people
// without asking.
void settings_set_spur_mode(uint8_t v)
{
    if (!s_ready) return;
    if (v > 2) v = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.spur_mode == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.spur_mode = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SPUR_SUP);
}

bool settings_get_cw_decode_en(void)
{
    if (!s_ready || !s_mutex) return true;   // default until settings are up
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.cw_decode_en;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_cw_decode_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.cw_decode_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.cw_decode_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_DECODE);
}

bool settings_get_log_view_all(void)
{
    if (!s_ready || !s_mutex) return false;   // Today, until settings are up
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.log_view_all;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_log_view_all(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.log_view_all == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.log_view_all = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_LOG_VIEW_ALL);
}

uint8_t settings_get_cw_decode_rows(void)
{
    if (!s_ready || !s_mutex) return DEF_CW_ROWS;   // default until settings are up
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t v = s_pending.cw_decode_rows;
    xSemaphoreGive(s_mutex);
    return (v == 2 || v == 4) ? v : DEF_CW_ROWS;
}

/* ⛔ APPLIES IT TO cw_decode.c TOO, and that is not a convenience. The row
 * count is the WRAP MODULUS, so a stored value that never reached the decoder
 * would leave the two disagreeing: the text would keep wrapping over four rows
 * while two were drawn, and half of every pass would land where nobody can see
 * it. One place sets both, so they cannot drift. The call wipes the line. */
void settings_set_cw_decode_rows(uint8_t rows)
{
    if (rows != 2 && rows != 4) return;
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool same = (s_pending.cw_decode_rows == rows);
    if (!same) s_pending.cw_decode_rows = rows;
    xSemaphoreGive(s_mutex);
    cw_decode_set_rows(rows);        // idempotent; returns at once if unchanged
    if (!same) mark_dirty(DIRTY_CW_ROWS);
}

void settings_set_freq_sep_style(uint8_t v)
{
    if (!s_ready) return;
    if (v > 1) v = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.freq_sep_style == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.freq_sep_style = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FREQ_SEP);
    /* Applied immediately: every caller reads g_freq_style at format time, so
       the next repaint is already in the new style - no reboot, and nothing
       to keep in step. */
    g_freq_style = (v == 1) ? FREQ_STYLE_COMMA : FREQ_STYLE_DOTS;
}

void settings_set_distance_in_miles(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.distance_in_miles == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.distance_in_miles = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DISTANCE_MILES);
}

void settings_set_ft8_early_decode(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_early_decode == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.ft8_early_decode = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_EARLY_DEC);
}

void settings_set_greylist_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.greylist_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.greylist_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_GREYLIST_EN);
}

void settings_set_tx_band_guard_off(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.tx_band_guard_off == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.tx_band_guard_off = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_TXBAND_OFF);
}

void settings_set_tx_subnet_interlock(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.tx_subnet_interlock == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.tx_subnet_interlock = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_TXSUBNET);
    /* Logged because a user who ticks this box and still transmits has to be
     * answerable from the diag alone - see tx_subnet.c. The guard logs its
     * decisions; this logs the moment the switch moved, which is the other
     * half of the same question. */
    ESP_LOGW(TAG, "TX interlock setting -> %s", v ? "ON" : "OFF");
}

// Narrow accessor: row_activate_ex() (ft8_screen_view.c) reads this on the
// CQ-row touch callback, on taskLVGL's small stack. qmx_settings_t is 3888
// bytes (see the note above settings_load_all()) - a local that size there
// is what crashed N4OPI and W5NR tapping a CQ caller, 2026-11-03.
bool settings_get_greylist_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.greylist_en;
    xSemaphoreGive(s_mutex);
    return v;
}

/* ⚠ Deliberately FAILS SAFE: with settings not ready the guard is ON, because
 * the alternative is transmitting unchecked during the one window where
 * nothing is known. Same reasoning as the 167 setters that return early on
 * !s_ready, read from the other direction. */
bool settings_get_tx_band_guard_off(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.tx_band_guard_off;
    xSemaphoreGive(s_mutex);
    return v;
}

/* The band guard above fails SAFE on !s_ready (returning false = guard ON).
 * This one returns false too, which here means the interlock is OFF - and
 * that is deliberate, not the same reasoning copied across. The interlock's
 * safe direction is NOT "refuse": refusing while settings are loading would
 * block transmission for the operator standing in front of the Tab5 on every
 * boot, to stop a remote request that cannot have arrived yet - the web
 * server is not up before settings are. Default off is also what the setting
 * itself means when unset. See tx_subnet.h. */
bool settings_get_tx_subnet_interlock(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.tx_subnet_interlock;
    xSemaphoreGive(s_mutex);
    return v;
}

/* The three fields status_task reads, under one mutex take, with NO
 * qmx_settings_t copy.
 *
 * ⛔ WHY THIS EXISTS: status_task held TWO of those structs at once - its
 * own loop local and status_battery_display_level()'s, which the loop calls -
 * on a 13312-byte stack. MEASURED from the ELF with gdb, 2026-11-22:
 * sizeof(qmx_settings_t) is 4268 B, so the two were 8536 B, 64 % of the
 * stack, leaving ~4.8 KB for LVGL label/layout calls and logging underneath.
 * Mark N8MH hit it twice on 2026-11-17 on his port of this code: "Stack
 * protection fault, task status", both panics decoding to the same function.
 * Our own stack comment in status.c records the same pressure from the other
 * end - 8192 -> 11264 was raised BECAUSE of a qmx_settings_t local.
 *
 * Same remedy as 5d0b76da (tx_band_guard), which copied the whole struct onto
 * a stack for two fields and crashed every CW send. Reading a 4 KB settings
 * snapshot to look at three booleans is the bug; a bigger stack only moves
 * the edge. */
void settings_get_status_fields(bool *charge_limit_en,
                                uint8_t *charge_limit_pct,
                                bool *resmon_en)
{
    if (!s_ready) {
        if (charge_limit_en)  *charge_limit_en  = false;
        if (charge_limit_pct) *charge_limit_pct = 0;
        if (resmon_en)        *resmon_en        = false;
        return;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (charge_limit_en)  *charge_limit_en  = s_pending.charge_limit_en;
    if (charge_limit_pct) *charge_limit_pct = s_pending.charge_limit_pct;
    if (resmon_en)        *resmon_en        = s_pending.resmon_en;
    xSemaphoreGive(s_mutex);
}

void settings_set_pskreporter_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.pskreporter_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.pskreporter_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_PSKREP_EN);
}

void settings_set_spots_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.spots_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.spots_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SPOTS_EN);
}

void settings_set_rbn_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.rbn_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.rbn_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RBN_EN);
}

/* ⛔ RAM-ONLY, NEVER WRITTEN TO NVS ANY MORE. Operator, 2026-09-13: "The Spot
 * Map checkbox in all other Drawers should be deleted and instead implement
 * the following: Whenever the user is not on the SelfSpotter it will free up
 * ram usage as if the former Spot map was UNCHECKED. Then when entering
 * SelfSpotter it of course act like it WAS checked."
 *
 * ⛔ SUPERSEDED THE SAME DAY: spot_map_view_init() now sets it true at boot and
 * nothing turns it off, so the list is already full when the map is opened -
 * see the comment there. It stays RAM-only so that decision lives in code, not
 * in a stored value. Persisting it
 * would let a stale "true" survive a reboot with the overlay never opened,
 * starting three feeds (an MQTT session, an RBN telnet client, a wsprnet
 * poller) for a screen nobody is looking at - the opposite of the point.
 * mark_dirty(DIRTY_SPOTMAP_EN) is deliberately gone; DIRTY_SPOTMAP_EN itself
 * is left defined (settings.c's dirty-bit indices are never reused) but is
 * now permanently untested. */
void settings_set_spotmap_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.spotmap_en = v;
    xSemaphoreGive(s_mutex);
}

void settings_set_sota_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.sota_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.sota_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SOTA_EN);
}

void settings_set_ota_autodl(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ota_autodl == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.ota_autodl = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_OTA_AUTODL);
}

void settings_set_drawer_expert(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.drawer_expert == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.drawer_expert = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DRAWER_EXPERT);
}

// ---- Known WiFi networks ---------------------------------------------------
//
// Kept in its own small array rather than in qmx_settings_t, so the hot
// settings_load_all() copies do not have to carry it (see settings.h). Loaded
// once in settings_init(), persisted through the normal dirty/flush path.

int settings_wifi_known_count(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int n = s_known_n;
    xSemaphoreGive(s_mutex);
    return n;
}

int settings_wifi_known_get(wifi_known_t *out, int max)
{
    if (!out || max <= 0 || !s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int n = s_known_n < max ? s_known_n : max;
    memcpy(out, s_known, (size_t)n * sizeof(wifi_known_t));
    xSemaphoreGive(s_mutex);
    return n;
}

void settings_wifi_known_remember(const char *ssid, const char *pass)
{
    if (!s_ready || !ssid || !ssid[0]) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);

    // Already known? Move it to the front, refreshing the password in case it
    // changed. Otherwise insert at the front and push the rest down, dropping
    // the least-recently-used entry when the list is full.
    int at = -1;
    for (int i = 0; i < s_known_n; i++)
        if (strcmp(s_known[i].ssid, ssid) == 0) { at = i; break; }

    bool changed = false;
    if (at == 0) {
        // Front already: only a password change is worth a write.
        if (strcmp(s_known[0].pass, pass ? pass : "") != 0) {
            snprintf(s_known[0].pass, sizeof(s_known[0].pass), "%s", pass ? pass : "");
            changed = true;
        }
    } else {
        int from = (at > 0) ? at : (s_known_n < WIFI_KNOWN_MAX ? s_known_n : WIFI_KNOWN_MAX - 1);
        for (int i = from; i > 0; i--) s_known[i] = s_known[i - 1];
        snprintf(s_known[0].ssid, sizeof(s_known[0].ssid), "%s", ssid);
        snprintf(s_known[0].pass, sizeof(s_known[0].pass), "%s", pass ? pass : "");
        if (at < 0 && s_known_n < WIFI_KNOWN_MAX) s_known_n++;
        changed = true;
    }
    xSemaphoreGive(s_mutex);
    if (changed) mark_dirty(DIRTY_WIFI_KNOWN);
}

// Designated-preferred WiFi network (Randy N4OPI, 2026-09-23). Empty clears
// it, which restores today's exact strongest-remembered-network behaviour in
// roam_to_known_if_present() - this feature is opt-in and cannot regress
// anyone who never sets it.
void settings_get_wifi_preferred_ssid(char out[33])
{
    if (!out) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(out, 33, "%s", s_wifi_pref_ssid);
    xSemaphoreGive(s_mutex);
}

void settings_set_wifi_preferred_ssid(const char *ssid)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool changed = strcmp(s_wifi_pref_ssid, ssid ? ssid : "") != 0;
    if (changed) snprintf(s_wifi_pref_ssid, sizeof(s_wifi_pref_ssid), "%s", ssid ? ssid : "");
    xSemaphoreGive(s_mutex);
    if (changed) mark_dirty(DIRTY_WIFI_PREF);
}

void settings_get_wifi_static_ssid(char out[33])
{
    if (!out) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(out, 33, "%s", s_wifi_static_ssid);
    xSemaphoreGive(s_mutex);
}

void settings_set_wifi_static_ssid(const char *ssid)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool changed = strcmp(s_wifi_static_ssid, ssid ? ssid : "") != 0;
    if (changed) snprintf(s_wifi_static_ssid, sizeof(s_wifi_static_ssid), "%s", ssid ? ssid : "");
    xSemaphoreGive(s_mutex);
    if (changed) mark_dirty(DIRTY_WIFI_STATIC_SSID);
}

void settings_wifi_known_set_all(const wifi_known_t *list, int n)
{
    if (!s_ready) return;
    if (n < 0) n = 0;
    if (n > WIFI_KNOWN_MAX) n = WIFI_KNOWN_MAX;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memset(s_known, 0, sizeof(s_known));
    s_known_n = 0;
    for (int i = 0; i < n && list; i++) {
        if (!list[i].ssid[0]) continue;      // skip blanks from a hand-edited file
        s_known[s_known_n++] = list[i];
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WIFI_KNOWN);
}

void settings_wifi_known_forget(const char *ssid)
{
    if (!s_ready || !ssid || !ssid[0]) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool changed = false;
    for (int i = 0; i < s_known_n; i++) {
        if (strcmp(s_known[i].ssid, ssid) != 0) continue;
        for (int j = i; j < s_known_n - 1; j++) s_known[j] = s_known[j + 1];
        memset(&s_known[--s_known_n], 0, sizeof(s_known[0]));
        changed = true;
        break;
    }
    xSemaphoreGive(s_mutex);
    if (changed) mark_dirty(DIRTY_WIFI_KNOWN);
}

void settings_wifi_known_clear(void)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    memset(s_known, 0, sizeof(s_known));
    s_known_n = 0;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WIFI_KNOWN);
}

void settings_set_tx_tone_hz(uint16_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.tx_tone_hz == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.tx_tone_hz = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_TX_TONE_HZ);
}

void settings_set_tx_tone_hold(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.tx_tone_hold == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.tx_tone_hold = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_TX_TONE_HOLD);
}

void settings_set_bandplan_region(uint8_t v)
{
    if (!s_ready) return;
    if (v > 3) v = 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.bandplan_region == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.bandplan_region = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_BP_REGION);
}

void settings_set_field_day_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.field_day_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.field_day_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FIELD_DAY_EN);
}

bool settings_get_field_day_en(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.field_day_en;
    xSemaphoreGive(s_mutex);
    return v;
}

// Narrow accessor for the `field_day_en && fd_class[0] && fd_section[0]`
// check that five call sites repeated, each behind its own full
// settings_load_all() (3888 B). Two of them - ft8_qso_build_manual_reply()
// and ft8_pileup_modal.c's row_work_cb() - run on taskLVGL from a touch
// callback; row_work_cb() is the crash Randy N4OPI hit on v1.24.1
// clicking a pileup entry to work them (2026-11-03), the same class as the
// CQ-row fix already shipped in this release, just a second instance of it.
bool settings_get_fd_mode_active(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.field_day_en && s_pending.fd_class[0] && s_pending.fd_section[0];
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_fd_class(const char *cls)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (cls) {
        strncpy(s_pending.fd_class, cls, sizeof(s_pending.fd_class) - 1);
        s_pending.fd_class[sizeof(s_pending.fd_class) - 1] = '\0';
    } else {
        s_pending.fd_class[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FD_CLASS);
}

void settings_set_fd_section(const char *section)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (section) {
        strncpy(s_pending.fd_section, section, sizeof(s_pending.fd_section) - 1);
        s_pending.fd_section[sizeof(s_pending.fd_section) - 1] = '\0';
    } else {
        s_pending.fd_section[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FD_SECTION);
}

static void (*s_sim_off_cb)(void);

void settings_on_sim_off(void (*cb)(void)) { s_sim_off_cb = cb; }

void settings_set_sim_mode_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.sim_mode_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.sim_mode_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_SIM_MODE);
    /* AFTER the write: anything that re-arms from here on reads sim OFF and
     * finds nothing phantom left to answer. */
    if (!v && s_sim_off_cb) s_sim_off_cb();
}

void settings_set_wspr_dial_hz(uint32_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_dial_hz == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_dial_hz = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_DIAL);
}

void settings_set_wspr_tx_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_tx_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_tx_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_TX_EN);
}

void settings_set_wspr_rx_cycles(uint8_t v)
{
    if (!s_ready) return;
    if (v < 1)  v = 1;    /* 0 would be continuous transmit - see settings.h */
    if (v > 20) v = 20;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_rx_cycles == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_rx_cycles = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_DUTY);
}

void settings_set_wspr_tx_cycles(uint8_t v)
{
    if (!s_ready) return;
    if (v > 4) v = 4;   /* four consecutive cycles is ~8 minutes of key-down */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_tx_cycles == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_tx_cycles = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_BURST);
}

void settings_set_wspr_dump_cycles(uint8_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_dump_cycles == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_dump_cycles = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_DUMP);
}

void settings_set_wspr_hop_mask(uint16_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_hop_mask == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_hop_mask = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_HOPM);
}

void settings_set_ft8_hop_mask(uint16_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_hop_mask == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.ft8_hop_mask = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_HOPM);
}

void settings_set_ft8_hop_dwell_min(uint8_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_hop_dwell_min == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.ft8_hop_dwell_min = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_HOPDW);
}

void settings_set_ft8_hop_cq_split(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_hop_cq_split == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.ft8_hop_cq_split = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_HOPSPL);
}

void settings_set_wspr_hop_stay_cycles(uint8_t v)
{
    if (!s_ready) return;
    if (v < 1) v = 1;
    if (v > 30) v = 30;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_hop_stay_cycles == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_hop_stay_cycles = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_HOPST);
}

void settings_set_ft8_cq_parity(int v)
{
    if (!s_ready) return;
    int8_t p = (v == 0 || v == 1) ? (int8_t)v : -1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_cq_parity == p) { xSemaphoreGive(s_mutex); return; }
    s_pending.ft8_cq_parity = p;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_CQPAR);
}

void settings_set_wspr_hop_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_hop_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_hop_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_HOPE);
}

void settings_set_wspr_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_EN);
}

void settings_set_wspr_net_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_net_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_net_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_NET);
}

void settings_set_pa_ceiling_x10(uint16_t v_x10)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.pa_ceiling_x10 == v_x10) { xSemaphoreGive(s_mutex); return; }
    s_pending.pa_ceiling_x10 = v_x10;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_PA_CEILING);
}

uint16_t settings_get_pa_ceiling_x10(void)
{
    if (!s_ready) return 0;   /* no ceiling - the documented default */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.pa_ceiling_x10;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_wspr_tx_dbm(int8_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_tx_dbm == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_tx_dbm = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_DBM);
}

/* Narrow getter, because the callers that need it run on small stacks.
 * wspr_rx_tx_schedule_reset() is one of them - httpd and taskLVGL - and
 * settings_load_all() there is the multi-kilobyte-local bug class this board
 * has hit four times. Same reasoning as settings_get_wspr_pa_saved_x10(). */
bool settings_get_wspr_pa_reduce(void)
{
    if (!s_ready) return true;          /* the default: guard the finals */
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.wspr_pa_reduce;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_wspr_pa_reduce(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_pa_reduce == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_pa_reduce = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_PA);
}

void settings_set_wspr_pa_saved_x10(uint16_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.wspr_pa_saved_x10 == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.wspr_pa_saved_x10 = v;
    urgent_kick_locked(URG_WSPR_PASAVE);
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_WSPR_PA);
    if (s_flush_task) xTaskNotifyGive(s_flush_task);

    /* ⛔ WRITTEN AT ONCE, not after the debounce: a reset inside the 500 ms
     * DEBOUNCE_MS window strands the radio at the reduced PA voltage with
     * nothing left to remember what to restore it to. Hardware-confirmed
     * 2026-09-14: a 12.0 -> 6.0 V reduction was captured here, a firmware
     * flash (a warm reset) landed inside the window, and NVS still held 0 on
     * the next boot - the radio stayed at 6.0 V with no record.
     *
     * The write itself is flush_task's, woken above (see the "Urgent writes"
     * block at the top of this file for why it is no longer done here: two
     * callers run on the 4 KB cat_poll stack). A NON-zero value is the
     * "remember before writing the radio" case, so wait for its commit: the
     * window that 2026-09-14 hit goes from 500 ms to zero, not to "small".
     * Zero (a clear) does not wait - a lost clear is re-done on the next link
     * by wspr_pa_guard_reclaim_on_link(), which reads the radio first.
     *
     * Left marked dirty too: DIRTY_WSPR_PA is shared with wspr_pa_reduce, and
     * a redundant identical write from the debounced flush costs nothing. */
    if (v && !settings_urgent_sync(500)) {
        ESP_LOGW(TAG, "wspr_pa_saved_x10=%u not yet committed after 500 ms", v);
    }
}

/* T219: the Max. PA voltage the radio had before WSPR's declared-power write
 * (before_x10), and the value WSPR itself wrote last (ours_x10). Packed into
 * one u32 so the pair commits atomically. 0/0 = nothing owed.
 *
 * Kept OUT of qmx_settings_t on purpose: it is radio state, not a preference,
 * so it must not travel in a config export, an import or the debounced
 * snapshot flush. Read once in settings_init(); written as an urgent write by
 * flush_task (see "Urgent writes" at the top of this file) - its callers run
 * on cat_poll, so neither the getter nor the setter may touch NVS itself.
 * The caller that must not race the radio write (cat.c, before WSPR's first
 * declared-power MM) calls settings_urgent_sync(). */
bool settings_get_wspr_decl_restore(uint16_t *before_x10, uint16_t *ours_x10)
{
    if (!s_ready) { if (before_x10) *before_x10 = 0; if (ours_x10) *ours_x10 = 0; return false; }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint32_t v = s_wspr_dclrst;
    xSemaphoreGive(s_mutex);
    uint16_t b = (uint16_t)(v >> 16), o = (uint16_t)(v & 0xFFFFu);
    if (before_x10) *before_x10 = b;
    if (ours_x10)   *ours_x10   = o;
    return b != 0;
}

void settings_set_wspr_decl_restore(uint16_t before_x10, uint16_t ours_x10)
{
    if (!s_ready) return;
    uint32_t v = before_x10 ? (((uint32_t)before_x10 << 16) | ours_x10) : 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_wspr_dclrst == v) { xSemaphoreGive(s_mutex); return; }
    s_wspr_dclrst = v;
    urgent_kick_locked(URG_WSPR_DCLRST);
    xSemaphoreGive(s_mutex);
    if (s_flush_task) xTaskNotifyGive(s_flush_task);
}

void settings_set_ft8_op_mode(uint8_t v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.ft8_op_mode == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.ft8_op_mode = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_FT8_OP_MODE);
}

void settings_set_charge_limit_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.charge_limit_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.charge_limit_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CHARGE_LIM_EN);
}

void settings_set_charge_limit_pct(uint8_t pct)
{
    if (!s_ready) return;
    if (pct < 50) pct = 50;
    if (pct > 100) pct = 100;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.charge_limit_pct == pct) { xSemaphoreGive(s_mutex); return; }
    s_pending.charge_limit_pct = pct;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CHARGE_LIM_PCT);
}

void settings_get_upload_cursors(uint32_t *qrz, uint32_t *eqsl, uint32_t *lotw,
                                 uint32_t *cloudlog)
{
    if (qrz)      *qrz      = 0;
    if (eqsl)     *eqsl     = 0;
    if (lotw)     *lotw     = 0;
    if (cloudlog) *cloudlog = 0;
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (qrz)      *qrz      = s_pending.qrz_uploaded_n;
    if (eqsl)     *eqsl     = s_pending.eqsl_uploaded_n;
    if (lotw)     *lotw     = s_pending.lotw_uploaded_n;
    if (cloudlog) *cloudlog = s_pending.cloudlog_uploaded_n;
    xSemaphoreGive(s_mutex);
}

/* QSO log rotation (docs/qso-log-rotation-design.md). The upload cursors are
 * indices into the DEVICE log; moving N records to the card shifts every
 * record down N. The device log's header carries how many have moved
 * (APP_QMXPAN_ARCHIVED); KEY_ROT_BASE is the value the cursors were last
 * shifted to. adif_log reconciles the two, so the shift follows the log's own
 * commit point and survives a reset at any moment.
 *
 * ⛔ Written synchronously, cursors FIRST, base LAST. A reset between the two
 * leaves the cursors shifted and the base old, so the next boot shifts again:
 * QSOs are uploaded twice (every service dedupes), never skipped. The other
 * order would skip them. The cursors stay marked dirty too, so a flush_task
 * pass holding an older snapshot is overwritten by the next one. */
#define KEY_ROT_BASE  "qso_rot_base"
#define KEY_LOG_SEEN  "qso_log_seen"

uint32_t settings_get_rot_base(void)
{
    uint32_t v = 0;
    if (s_ready) nvs_get_u32(s_nvs, KEY_ROT_BASE, &v);
    return v;
}

void settings_shift_upload_cursors(uint32_t to_base)
{
    if (!s_ready) return;
    uint32_t base = settings_get_rot_base();
    if (to_base == base) return;
    if (to_base > base) {
        uint32_t d = to_base - base;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        uint32_t *c[4] = { &s_pending.qrz_uploaded_n, &s_pending.eqsl_uploaded_n,
                           &s_pending.lotw_uploaded_n, &s_pending.cloudlog_uploaded_n };
        for (int i = 0; i < 4; i++) *c[i] = (*c[i] > d) ? *c[i] - d : 0;
        uint32_t q = s_pending.qrz_uploaded_n, e = s_pending.eqsl_uploaded_n,
                 l = s_pending.lotw_uploaded_n, cl = s_pending.cloudlog_uploaded_n;
        xSemaphoreGive(s_mutex);
        nvs_set_u32(s_nvs, KEY_QRZ_UPLOADED, q);
        nvs_set_u32(s_nvs, KEY_EQSL_UPLOADED, e);
        nvs_set_u32(s_nvs, KEY_LOTW_UPLOADED, l);
        nvs_set_u32(s_nvs, KEY_CL_UPLOADED, cl);
        esp_err_t err = nvs_commit(s_nvs);
        if (err != ESP_OK) { ESP_LOGW(TAG, "nvs_commit (upload cursors) failed: 0x%x - base left at %lu", err, (unsigned long)base); return; }
        mark_dirty(DIRTY_QRZ_UPLOADED);
        mark_dirty(DIRTY_EQSL_UPLOADED);
        mark_dirty(DIRTY_LOTW_UPLOADED);
        mark_dirty(DIRTY_CL_UPLOADED);
        ESP_LOGI(TAG, "upload cursors shifted down %lu (log base %lu -> %lu): qrz %lu eqsl %lu lotw %lu cloudlog %lu",
                 (unsigned long)d, (unsigned long)base, (unsigned long)to_base,
                 (unsigned long)q, (unsigned long)e, (unsigned long)l, (unsigned long)cl);
    }
    /* to_base < base: the log was replaced (cleared by older firmware, a
     * reinstall). Its cursors were reset with it; only the base follows. */
    nvs_set_u32(s_nvs, KEY_ROT_BASE, to_base);
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGW(TAG, "nvs_commit (qso_rot_base) failed: 0x%x", err);
}

void settings_set_rot_base(uint32_t base)
{
    if (!s_ready) return;
    nvs_set_u32(s_nvs, KEY_ROT_BASE, base);
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGW(TAG, "nvs_commit (qso_rot_base) failed: 0x%x", err);
}

#define KEY_ARC_DECL  "qso_arc_decl"

/* ⛔ A DECLINE MUST STICK, or the question is worse than no question.
 *
 * The "use the card's archive?" offer is raised at every card mount, so an
 * operator who says "Leave it" would be asked again on the next boot, and the
 * one after. Keyed on the archive's SIZE: the same file declined stays
 * declined, while a file the operator then CHANGES on the PC is a new offer,
 * which is the behaviour they would expect. 0 = nothing declined. */
uint32_t settings_get_archive_declined(void)
{
    uint32_t v = 0;
    if (s_ready) nvs_get_u32(s_nvs, KEY_ARC_DECL, &v);
    return v;
}

void settings_set_archive_declined(uint32_t bytes)
{
    if (!s_ready) return;
    nvs_set_u32(s_nvs, KEY_ARC_DECL, bytes);
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGW(TAG, "nvs_commit (qso_arc_decl) failed: 0x%x", err);
}

bool settings_qso_log_seen(void)
{
    uint8_t v = 0;
    if (s_ready) nvs_get_u8(s_nvs, KEY_LOG_SEEN, &v);
    return v != 0;
}

void settings_mark_qso_log_seen(void)
{
    if (!s_ready || settings_qso_log_seen()) return;
    nvs_set_u8(s_nvs, KEY_LOG_SEEN, 1);
    nvs_commit(s_nvs);
}

void settings_get_spots_lane(uint8_t *region, bool *mode_filter,
                             char *grid_out, size_t grid_sz)
{
    if (region)      *region      = 0;
    if (mode_filter) *mode_filter = false;
    if (grid_out && grid_sz)      grid_out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (region)      *region      = s_pending.bandplan_region;
    if (mode_filter) *mode_filter = s_pending.spots_mode_filter;
    if (grid_out && grid_sz)
        snprintf(grid_out, grid_sz, "%s", s_pending.my_grid);
    xSemaphoreGive(s_mutex);
}

bool settings_get_distance_in_miles(void)
{
    if (!s_ready) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.distance_in_miles;
    xSemaphoreGive(s_mutex);
    return v;
}

uint16_t settings_get_tune_snap_hz(void)
{
    if (!s_ready) return 500;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t v = s_pending.tune_snap_hz;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_set_tune_snap_hz(uint16_t hz)
{
    if (!s_ready) return;
    /* Only the offered values, so a bad import cannot leave a grid nothing in
       the UI can express or undo. 0 is legal and means off. */
    if (hz != 0 && hz != 250 && hz != 500 && hz != 1000) hz = 500;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.tune_snap_hz = hz;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_TUNE_SNAP);
}

/* ---- T188: per-band frequency and mode memory - see settings.h ---------- */
#define KEY_BAND_MEM  "bandmem"
#define BAND_MEM_N    16
typedef struct { uint32_t center_hz; uint32_t freq_hz; char mode[8]; } band_mem_t;
static band_mem_t s_band_mem[BAND_MEM_N];
static bool       s_band_mem_loaded = false;

/* Caller holds s_mutex. A blob of another size is another layout: start empty. */
static void band_mem_load_locked(void)
{
    if (s_band_mem_loaded) return;
    size_t sz = sizeof(s_band_mem);
    if (nvs_get_blob(s_nvs, KEY_BAND_MEM, s_band_mem, &sz) != ESP_OK || sz != sizeof(s_band_mem))
        memset(s_band_mem, 0, sizeof(s_band_mem));
    for (int i = 0; i < BAND_MEM_N; i++) s_band_mem[i].mode[sizeof(s_band_mem[i].mode) - 1] = '\0';
    s_band_mem_loaded = true;
}

bool settings_band_mem_get(uint32_t center_hz, uint32_t *freq_hz, char *mode, size_t mode_sz)
{
    if (mode && mode_sz) mode[0] = '\0';
    if (freq_hz) *freq_hz = 0;
    if (!s_ready || !center_hz) return false;
    bool found = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    band_mem_load_locked();
    for (int i = 0; i < BAND_MEM_N; i++) {
        if (s_band_mem[i].center_hz != center_hz) continue;
        if (freq_hz) *freq_hz = s_band_mem[i].freq_hz;
        if (mode && mode_sz) snprintf(mode, mode_sz, "%s", s_band_mem[i].mode);
        found = true;
        break;
    }
    xSemaphoreGive(s_mutex);
    return found;
}

void settings_band_mem_set(uint32_t center_hz, uint32_t freq_hz, const char *mode)
{
    if (!s_ready || !center_hz) return;
    band_mem_t copy[BAND_MEM_N];
    bool write = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    band_mem_load_locked();
    int slot = -1;
    for (int i = 0; i < BAND_MEM_N; i++) if (s_band_mem[i].center_hz == center_hz) { slot = i; break; }
    if (slot < 0) for (int i = 0; i < BAND_MEM_N; i++) if (s_band_mem[i].center_hz == 0) { slot = i; break; }
    if (slot >= 0) {
        band_mem_t *b = &s_band_mem[slot];
        if (b->center_hz != center_hz) { memset(b, 0, sizeof(*b)); b->center_hz = center_hz; write = true; }
        if (freq_hz && b->freq_hz != freq_hz) { b->freq_hz = freq_hz; write = true; }
        if (mode && mode[0] && strncmp(b->mode, mode, sizeof(b->mode) - 1) != 0) {
            snprintf(b->mode, sizeof(b->mode), "%s", mode); write = true;
        }
        if (write) memcpy(copy, s_band_mem, sizeof(copy));
    }
    xSemaphoreGive(s_mutex);
    if (!write) return;                       /* unchanged, or all 16 slots taken */
    nvs_set_blob(s_nvs, KEY_BAND_MEM, copy, sizeof(copy));
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGW(TAG, "nvs_commit (band memory) failed: 0x%x", err);
    else ESP_LOGI(TAG, "band memory: %lu Hz band -> %lu Hz %s", (unsigned long)center_hz,
                  (unsigned long)copy[slot].freq_hz, copy[slot].mode[0] ? copy[slot].mode : "(mode not set)");
}

/* ---- T195: per-band spectrum dB range - see settings.h --------------------
 * Its own blob, not three more fields in band_mem_t: a blob of another size is
 * read as empty (band_mem_load_locked), so growing that struct would have
 * erased every operator's band memory on the first boot of this firmware. */
#define KEY_BAND_DB   "banddb"
typedef struct { uint32_t center_hz; int16_t db_min, db_max; } band_db_t;
static band_db_t s_band_db[BAND_MEM_N];
static bool      s_band_db_loaded = false;

static void band_db_load_locked(void)
{
    if (s_band_db_loaded) return;
    size_t sz = sizeof(s_band_db);
    if (nvs_get_blob(s_nvs, KEY_BAND_DB, s_band_db, &sz) != ESP_OK || sz != sizeof(s_band_db))
        memset(s_band_db, 0, sizeof(s_band_db));
    s_band_db_loaded = true;
}

bool settings_band_db_get(uint32_t center_hz, int *db_min, int *db_max)
{
    if (!s_ready || !center_hz) return false;
    bool found = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    band_db_load_locked();
    for (int i = 0; i < BAND_MEM_N; i++) {
        if (s_band_db[i].center_hz != center_hz) continue;
        if (db_min) *db_min = s_band_db[i].db_min;
        if (db_max) *db_max = s_band_db[i].db_max;
        found = true;
        break;
    }
    xSemaphoreGive(s_mutex);
    return found;
}

void settings_band_db_set(uint32_t center_hz, int db_min, int db_max)
{
    if (!s_ready || !center_hz || db_max - db_min < 10) return;
    band_db_t copy[BAND_MEM_N];
    bool write = false;
    int slot = -1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    band_db_load_locked();
    for (int i = 0; i < BAND_MEM_N; i++) if (s_band_db[i].center_hz == center_hz) { slot = i; break; }
    if (slot < 0) for (int i = 0; i < BAND_MEM_N; i++) if (s_band_db[i].center_hz == 0) { slot = i; break; }
    if (slot >= 0) {
        band_db_t *b = &s_band_db[slot];
        if (b->center_hz != center_hz || b->db_min != db_min || b->db_max != db_max) {
            b->center_hz = center_hz; b->db_min = (int16_t)db_min; b->db_max = (int16_t)db_max;
            memcpy(copy, s_band_db, sizeof(copy));
            write = true;
        }
    }
    xSemaphoreGive(s_mutex);
    if (!write) return;                       /* unchanged, or all 16 slots taken */
    nvs_set_blob(s_nvs, KEY_BAND_DB, copy, sizeof(copy));
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGW(TAG, "nvs_commit (band dB range) failed: 0x%x", err);
    else ESP_LOGI(TAG, "band dB range: %lu Hz band -> %d..%d dBm",
                  (unsigned long)center_hz, db_min, db_max);
}

/* ---- RTTY page dial per band - see settings.h --------------------------- */
#define KEY_BAND_RTTY "bandrtty"
typedef struct { uint32_t center_hz, freq_hz; } band_rtty_t;
static band_rtty_t s_band_rtty[BAND_MEM_N];
static bool        s_band_rtty_loaded = false;

static void band_rtty_load_locked(void)
{
    if (s_band_rtty_loaded) return;
    size_t sz = sizeof(s_band_rtty);
    if (nvs_get_blob(s_nvs, KEY_BAND_RTTY, s_band_rtty, &sz) != ESP_OK || sz != sizeof(s_band_rtty))
        memset(s_band_rtty, 0, sizeof(s_band_rtty));
    s_band_rtty_loaded = true;
}

bool settings_band_rtty_get(uint32_t center_hz, uint32_t *freq_hz)
{
    if (freq_hz) *freq_hz = 0;
    if (!s_ready || !center_hz) return false;
    bool found = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    band_rtty_load_locked();
    for (int i = 0; i < BAND_MEM_N; i++) {
        if (s_band_rtty[i].center_hz != center_hz || !s_band_rtty[i].freq_hz) continue;
        if (freq_hz) *freq_hz = s_band_rtty[i].freq_hz;
        found = true;
        break;
    }
    xSemaphoreGive(s_mutex);
    return found;
}

void settings_band_rtty_set(uint32_t center_hz, uint32_t freq_hz)
{
    if (!s_ready || !center_hz || !freq_hz) return;
    band_rtty_t copy[BAND_MEM_N];
    bool write = false;
    int slot = -1;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    band_rtty_load_locked();
    for (int i = 0; i < BAND_MEM_N; i++) if (s_band_rtty[i].center_hz == center_hz) { slot = i; break; }
    if (slot < 0) for (int i = 0; i < BAND_MEM_N; i++) if (s_band_rtty[i].center_hz == 0) { slot = i; break; }
    if (slot >= 0 && (s_band_rtty[slot].center_hz != center_hz || s_band_rtty[slot].freq_hz != freq_hz)) {
        s_band_rtty[slot].center_hz = center_hz;
        s_band_rtty[slot].freq_hz   = freq_hz;
        memcpy(copy, s_band_rtty, sizeof(copy));
        write = true;
    }
    xSemaphoreGive(s_mutex);
    if (!write) return;                       /* unchanged, or all 16 slots taken */
    nvs_set_blob(s_nvs, KEY_BAND_RTTY, copy, sizeof(copy));
    esp_err_t err = nvs_commit(s_nvs);
    if (err != ESP_OK) ESP_LOGW(TAG, "nvs_commit (RTTY band dial) failed: 0x%x", err);
    else ESP_LOGI(TAG, "RTTY band dial: %lu Hz band -> %lu Hz",
                  (unsigned long)center_hz, (unsigned long)freq_hz);
}

bool settings_get_cw_profile(int idx, char *name, size_t name_sz,
                             uint16_t *centre_hz, uint8_t *mask)
{
    if (!s_ready || idx < 0 || idx >= CW_PROFILE_COUNT) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint16_t c = s_pending.cw_profile[idx].centre_hz;
    if (c) {
        if (name && name_sz) snprintf(name, name_sz, "%s", s_pending.cw_profile[idx].name);
        if (centre_hz) *centre_hz = c;
        if (mask)      *mask      = s_pending.cw_profile[idx].mask;
    }
    xSemaphoreGive(s_mutex);
    return c != 0;
}

void settings_set_cw_profile(int idx, const char *name,
                             uint16_t centre_hz, uint8_t mask)
{
    if (!s_ready || idx < 0 || idx >= CW_PROFILE_COUNT) return;
    /* centre_hz 0 clears the slot. Anything else is clamped to the CW centre
     * grid the radio actually accepts - see ui.h; a profile that cannot be
     * applied is worse than no profile. */
    if (centre_hz) {
        if (centre_hz < CW_CENTER_MIN_HZ) centre_hz = CW_CENTER_MIN_HZ;
        if (centre_hz > CW_CENTER_MAX_HZ) centre_hz = CW_CENTER_MAX_HZ;
        centre_hz = (uint16_t)(((centre_hz + CW_CENTER_STEP_HZ / 2) / CW_CENTER_STEP_HZ)
                               * CW_CENTER_STEP_HZ);
    }
    /* Truncated HERE, not in the form: the length that matters is what the Tab5
     * button can show, and a config import must obey it as well. */
    char nm[CW_PROFILE_NAME_MAX + 1];
    snprintf(nm, sizeof(nm), "%s", name ? name : "");

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(s_pending.cw_profile[idx].name, sizeof(s_pending.cw_profile[idx].name),
             "%s", nm);
    s_pending.cw_profile[idx].centre_hz = centre_hz;
    s_pending.cw_profile[idx].mask      = mask;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_CW_PROFILES);
}

void settings_set_gpio_relay(uint8_t pin, bool level, uint16_t ms)
{
    if (!s_ready) return;
    if (pin != 53 && pin != 54) pin = DEF_RELAY_PIN;
    if (ms < 50)   ms = 50;
    if (ms > 5000) ms = 5000;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.gpio_relay_pin == pin && s_pending.gpio_relay_level == level &&
        s_pending.gpio_relay_ms == ms) { xSemaphoreGive(s_mutex); return; }
    s_pending.gpio_relay_pin   = pin;
    s_pending.gpio_relay_level = level;
    s_pending.gpio_relay_ms    = ms;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_GPIO_RELAY);

    /* ⭐ APPLIED HERE, NOT AT THE CALL SITES. Storing the polarity without
     * re-resting the pins leaves them on the wrong side until the next reboot -
     * exactly the bug Randy N4OPI reported, just deferred instead of fixed. Two
     * callers exist today (the web form and the config import) and putting it
     * in either one leaves the other wrong, so it goes in the single place
     * every caller must pass through. Same reasoning as g_freq_style above. */
    gpio_relay_set_polarity(level);
}

/* Drive only the selected relay pin - see gpio_relay_solo's comment in
 * settings.h for why this is an option and not simply the behaviour.
 *
 * ⭐ RE-CONFIGURES THE PADS HERE, for the same reason the polarity does and
 * in the same place: turning this on has to RELEASE the other pin, and
 * turning it off has to start driving it again. Storing it and waiting for a
 * reboot would be a switch that reads as applied and changes nothing - the
 * exact failure the settings sweep for T28 went looking for. */
/* ⛔ CAN THIS DEVICE KEEP ANYTHING AT ALL?
 *
 * settings_init() returns early when the `user_nvs` partition is missing or
 * cannot be opened, leaving s_ready false - and 167 setters begin
 * `if (!s_ready) return;`. Every one then silently does nothing and every
 * getter hands back a default. The device receives perfectly and forgets
 * everything, which is indistinguishable from the operator clicking wrong.
 *
 * Sergei AA1SL, issue #21, 2026-10-20: installed with the M5Launcher, whose
 * partition layout has no user_nvs, and reported "it will not save my
 * settings, call sign, location... I can't transmit - it shows bunch of error
 * messages". The transmit errors are the SAME fault: with no callsign stored
 * every TX path refuses with "Set your callsign first".
 *
 * The firmware knew, every time, and said so only on the serial console -
 * the same shape as the brownout Samuel W7STF lost days to. */
bool settings_persist_ok(void)
{
    return s_ready;
}

void settings_set_gpio_relay_solo(bool solo)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.gpio_relay_solo == solo) { xSemaphoreGive(s_mutex); return; }
    s_pending.gpio_relay_solo = solo;
    bool level = s_pending.gpio_relay_level;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_GPIO_RELAY);
    gpio_relay_set_polarity(level);
}

bool settings_get_gpio_relay_solo(void)
{
    if (!s_ready) return DEF_RELAY_SOLO;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool v = s_pending.gpio_relay_solo;
    xSemaphoreGive(s_mutex);
    return v;
}

void settings_get_gpio_relay(uint8_t *pin, bool *level, uint16_t *ms)
{
    // Defaults first, so a caller running before settings_init() still gets a
    // usable answer rather than uninitialised stack.
    if (pin)   *pin   = DEF_RELAY_PIN;
    if (level) *level = DEF_RELAY_LEVEL;
    if (ms)    *ms    = DEF_RELAY_MS;
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (pin)   *pin   = s_pending.gpio_relay_pin;
    if (level) *level = s_pending.gpio_relay_level;
    if (ms)    *ms    = s_pending.gpio_relay_ms;
    xSemaphoreGive(s_mutex);
}

/* ---- RX input source ---------------------------------------------------
 *
 * ⛔ NEITHER SETTER TOUCHES HARDWARE FOR THE SOURCE ITSELF. app_main() reads
 * it once, before USB host start, and the choice is latched for the session.
 * settings_set_rx_source() returns true when a restart is needed to make the
 * stored choice real, and every caller must say so on the surface it owns -
 * see the comment on rx_source_t.
 *
 * The GAIN is different: it is one I2C register write on a running codec, so
 * line_in.c applies it live and there is nothing to restart. */
uint8_t settings_get_rx_source(void)
{
    /* The QMX before settings_init(), for the same reason port_a_mode answers
     * relay: the boot branch reads this, and the radio is the only source
     * that matches a board nobody has configured. */
    if (!s_ready) return RX_SOURCE_QMX_USB;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t src = s_pending.rx_source;
    xSemaphoreGive(s_mutex);
    return rx_source_normalize(src);
}

bool settings_set_rx_source(uint8_t src)
{
    if (!s_ready) return false;
    uint8_t want = rx_source_normalize(src);
    if (want != src) {
        /* Asked for a source this build does not implement. Say which, rather
         * than silently storing the radio and leaving the operator to wonder
         * why the selector sprang back. */
        ESP_LOGW(TAG, "rx_source %s is declared but not implemented - staying on %s",
                 rx_source_str(src), rx_source_str(want));
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    bool changed = (s_pending.rx_source != want);
    s_pending.rx_source = want;
    xSemaphoreGive(s_mutex);
    if (!changed) return false;        // already there: no restart needed
    mark_dirty(DIRTY_RX_SOURCE);
    ESP_LOGW(TAG, "rx_source -> %s (stored; RESTART REQUIRED to apply)",
             rx_source_str(want));
    return true;
}

uint8_t settings_get_line_in_gain_db(void)
{
    if (!s_ready) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t db = s_pending.line_in_gain_db;
    xSemaphoreGive(s_mutex);
    return line_in_gain_db_normalize(db);
}

void settings_set_line_in_gain_db(uint8_t db)
{
    if (!s_ready) return;
    db = line_in_gain_db_normalize(db);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.line_in_gain_db == db) { xSemaphoreGive(s_mutex); return; }
    s_pending.line_in_gain_db = db;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_LINEIN_GAIN);
}

uint8_t settings_get_port_a_mode(void)
{
    // RELAY is the answer before settings_init(): the boot branch and the
    // gpio_relay refusals both read this, and "relay" is the only mode that
    // matches hardware nobody has configured yet.
    if (!s_ready) return PORT_A_MODE_RELAY;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t mode = s_pending.port_a_mode;
    xSemaphoreGive(s_mutex);
    return port_a_mode_normalize(mode);
}

/* Move the RAM copy of the mode on its own, so the sequencer can order that
 * step precisely against the backend switch while NVS stays last. */
static void set_mode_ram(uint8_t mode)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_pending.port_a_mode = mode;
    xSemaphoreGive(s_mutex);
}

bool settings_set_port_a_mode(uint8_t mode)
{
    if (!s_ready) return false;
    mode = port_a_mode_normalize(mode);

    uint8_t cur = settings_get_port_a_mode();
    if (mode == cur) return true;   // already there - nothing to hand over

    /* 3.1: refuse rather than hand the port over mid-pulse. The pulse's
     * release callback would fire after the switch and drive a pin the other
     * backend now owns, and a power cycle is a multi-second sequence that
     * cannot be interrupted safely. The refusal is logged because the operator
     * sees only "it did not change". */
    if (gpio_relay_busy() || gpio_relay_power_cycle_status() == GPIO_PC_RUNNING) {
        ESP_LOGW(TAG, "port mode refused: a relay pulse or power cycle is running "
                      "(stays %s)", port_a_mode_str(cur));
        return false;
    }

    if (mode == PORT_A_MODE_UNIT_GPS) {
        /* 3.2: release FIRST, then bring the UART up. Configuring UART1 onto
         * pins an output driver is still holding would put the GPS's TX into a
         * driven pad for the duration. */
        if (!gpio_relay_release()) {
            ESP_LOGE(TAG, "port mode: could not release GPIO53/54 - staying %s",
                     port_a_mode_str(cur));
            return false;
        }
        if (!unit_gps_start()) {
            /* Roll back: no UART means no mode change at all, and the pins go
             * back to exactly what they were - the relay's stored polarity.
             * RAM still says relay here, so gpio_relay_init() is allowed to
             * drive. */
            gpio_relay_init();
            ESP_LOGE(TAG, "port mode: Unit GPS UART failed to start - rolled back to %s",
                     port_a_mode_str(cur));
            return false;
        }
        set_mode_ram(mode);
        ESP_LOGI(TAG, "port mode: relay -> unit_gps (pins released, UART1 up)");
    } else {
        /* 3.3: stop the UART, then re-drive. gpio_relay_init() refuses while
         * the RAM mode says unit_gps - which is the guard that stops an
         * accidental call driving pins the UART owns - so the mode is moved
         * first and only then the pins. The init's own READ BACK log is the
         * evidence that both pads are driven again. */
        unit_gps_stop();
        set_mode_ram(PORT_A_MODE_RELAY);
        gpio_relay_init();
        ESP_LOGI(TAG, "port mode: unit_gps -> relay (UART stopped, pins driven)");
    }

    /* NVS LAST, after the metal already matches: a reset in between leaves a
     * board that boots into the mode the pins are actually in, which is the
     * only consistent answer. */
    mark_dirty(DIRTY_PORT_A_MODE);
    settings_flush();
    return true;
}

void settings_set_resmon_en(bool v)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.resmon_en == v) { xSemaphoreGive(s_mutex); return; }
    s_pending.resmon_en = v;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RESMON_EN);
}

void settings_set_resmon_pos(int16_t dx, int16_t dy)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.resmon_dx == dx && s_pending.resmon_dy == dy) { xSemaphoreGive(s_mutex); return; }
    s_pending.resmon_dx = dx;
    s_pending.resmon_dy = dy;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_RESMON_POS);
}

void settings_set_display_sleep_min(uint8_t minutes)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.display_sleep_min == minutes) { xSemaphoreGive(s_mutex); return; }
    s_pending.display_sleep_min = minutes;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_DISP_SLEEP);
}

static void set_lotw_str(char *dst, size_t dst_sz, const char *v, uint64_t bit)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (v) {
        strncpy(dst, v, dst_sz - 1);
        dst[dst_sz - 1] = '\0';
    } else {
        dst[0] = '\0';
    }
    xSemaphoreGive(s_mutex);
    mark_dirty(bit);
}

void settings_set_lotw_dxcc(const char *dxcc)
{
    set_lotw_str(s_pending.lotw_dxcc, sizeof(s_pending.lotw_dxcc), dxcc, DIRTY_LOTW_DXCC);
}

void settings_set_lotw_cqz(const char *cqz)
{
    set_lotw_str(s_pending.lotw_cqz, sizeof(s_pending.lotw_cqz), cqz, DIRTY_LOTW_CQZ);
}

void settings_set_lotw_ituz(const char *ituz)
{
    set_lotw_str(s_pending.lotw_ituz, sizeof(s_pending.lotw_ituz), ituz, DIRTY_LOTW_ITUZ);
}

// Both share DIRTY_LOTW_DXCC - see the flush block and settings.h.
void settings_set_lotw_state(const char *state)
{
    set_lotw_str(s_pending.lotw_state, sizeof(s_pending.lotw_state), state, DIRTY_LOTW_DXCC);
}

void settings_set_lotw_county(const char *county)
{
    set_lotw_str(s_pending.lotw_county, sizeof(s_pending.lotw_county), county, DIRTY_LOTW_DXCC);
}

void settings_set_wifi_static(const char *ip, const char *mask,
                              const char *gw, const char *dns)
{
    set_lotw_str(s_pending.wifi_ip,   sizeof(s_pending.wifi_ip),   ip,   DIRTY_WIFI_STATIC);
    set_lotw_str(s_pending.wifi_mask, sizeof(s_pending.wifi_mask), mask, DIRTY_WIFI_STATIC);
    set_lotw_str(s_pending.wifi_gw,   sizeof(s_pending.wifi_gw),   gw,   DIRTY_WIFI_STATIC);
    set_lotw_str(s_pending.wifi_dns,  sizeof(s_pending.wifi_dns),  dns,  DIRTY_WIFI_STATIC);
}

void settings_set_lotw_uploaded_n(uint32_t n)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_pending.lotw_uploaded_n == n) { xSemaphoreGive(s_mutex); return; }
    s_pending.lotw_uploaded_n = n;
    xSemaphoreGive(s_mutex);
    mark_dirty(DIRTY_LOTW_UPLOADED);
}

/* ── The grid the GPS last wrote (provenance for gps_autogrid.c) ────────────
 * Written straight through rather than staged: it changes at most once per
 * Maidenhead square the station moves into, so the debounce machinery and a
 * dirty bit would buy nothing. It is also not part of qmx_settings_t on
 * purpose - no caller but status.c has any business reading it. */
void settings_get_gps_grid_auto(char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    size_t sz = cap;
    if (nvs_get_str(s_nvs, KEY_GPS_GRID_A, out, &sz) != ESP_OK) out[0] = '\0';
    xSemaphoreGive(s_mutex);
}

void settings_set_gps_grid_auto(const char *grid)
{
    if (!s_ready) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (grid && grid[0]) nvs_set_str(s_nvs, KEY_GPS_GRID_A, grid);
    else                 nvs_erase_key(s_nvs, KEY_GPS_GRID_A);
    nvs_commit(s_nvs);
    xSemaphoreGive(s_mutex);
}
