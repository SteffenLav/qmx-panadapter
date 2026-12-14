// F11: SSTV receiver (Martin M1/M2, Scottie S1/S2, Robot 36). Pure C, no
// ESP-IDF. Host test: test/sstv_harness.c.
//
// Input is complex baseband at fs_hz; audio 1900 Hz sits at centre_hz. Sync is
// 1200 Hz, black 1500, white 2300.
//
// Chain: mix to DC -> low-pass -> FM discriminator -> ring of audio frequency.
// The VIS header starts a picture and gives the mode and the tuning error.
// Each line is then found from its sync pulse; a small loop follows the line
// period, so a clock error needs no slant control.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SSTV_W      320
#define SSTV_H      256       // tallest mode
#define SSTV_TAPS   31
#define SSTV_RING   8192      // samples; over 1 s at 6000 Hz

typedef enum { SSTV_M1, SSTV_M2, SSTV_S1, SSTV_S2, SSTV_R36, SSTV_NMODES } sstv_mode_id_t;

typedef struct {
    const char *name;
    uint8_t  vis;
    int      lines;           // picture lines
    float    scan_ms;         // one colour scan (Robot: Y)
    float    line_ms;
    float    sync_ms;
    float    sync_at_ms;      // sync position from the line start
} sstv_modedef_t;

extern const sstv_modedef_t sstv_modes[SSTV_NMODES];

// y is the picture line, rgb holds SSTV_W pixels of 3 bytes.
typedef void (*sstv_line_cb_t)(int y, const uint8_t *rgb, void *user);
// mode >= 0: a picture starts. mode < 0: it is complete.
typedef void (*sstv_event_cb_t)(int mode, void *user);

typedef struct {
    float    fs;
    float    osc_re, osc_im, step_re, step_im;
    int      renorm;
    float    taps[SSTV_TAPS];
    float    hist_re[2 * SSTV_TAPS], hist_im[2 * SSTV_TAPS];
    int      hist_pos;
    float    prev_re, prev_im;
    float    ring[SSTV_RING];     // audio frequency, Hz
    uint32_t n;                   // samples so far
    int      mode;                // -1: waiting for a VIS header
    int      line;                // next line of the transmission
    double   start, period;       // next line start, in samples
    float    off_hz;              // tuning error measured from the header
    int      hunt;                // mode asked for by hand, -1: none
    uint32_t hunt_at;             // next search for its sync pulses
    bool     manual;              // this picture started without a header
    int      missed;              // score of lines without a sync pulse
    int      keep;                // lines up to where the pulses / signal held
    int      off_run;             // lines in a row with no pulse where expected
    int      cand;                // last far pulse found, samples off
    bool     synced;              // this line had its pulse where expected
    float    pw_sum, ref_pw;      // filtered power: this line, and good lines
    int      pw_n;
    int      lost;                // lines in a row far below ref_pw, no pulse
    bool     cut;                 // this picture ended because the signal went
    // a header matches over some milliseconds: the best fit of them counts
    int      vis_mode;            // -1: none pending
    float    vis_err, vis_off;
    uint32_t vis_at, vis_until;
    uint8_t  y_even[SSTV_W];      // Robot 36: a pair of lines shares the colour
    uint8_t  ry[SSTV_W];
    uint8_t  rgb[SSTV_W * 3];
    uint8_t  y_now[SSTV_W], c_now[SSTV_W];    // not on the audio task's stack
} sstv_t;

bool sstv_init(sstv_t *s, int fs_hz, float centre_hz);
void sstv_feed(sstv_t *s, const float *re, const float *im, int n,
               sstv_line_cb_t line_cb, sstv_event_cb_t ev_cb, void *user);
/* Start a picture without its header: find the sync pulses of this mode and
 * draw from there. The top of the picture is then wherever we joined it. It
 * ends after the mode's line count, or when the sync pulses stop. */
void sstv_manual(sstv_t *s, int mode);
// Drop the picture in progress and wait for the next header.
void sstv_abort(sstv_t *s);
