#pragma once
/* F43: tell Cloudlog / Wavelog which frequency and mode the radio is on, so its
 * "radio" box and QSO entry form follow the dial. One way only: nothing is
 * tuned from Wavelog. Uses the same address and API key as the log upload
 * (cloudlog_url / cloudlog_key) and the same address rule (cloudlog_address_ok).
 * Off until switched on:  {"action":"wavelog_live","on":true}
 *
 * API: POST <base>/index.php/api/radio  {"key","radio","frequency","mode","timestamp"}
 * A change of frequency or mode goes out at once (at most one request every 2 s);
 * otherwise a keep-alive every 30 s. */
#include <stdbool.h>
#include <stddef.h>

void wavelog_radio_init(void);                 /* from app init, after NVS */
bool wavelog_radio_enabled(void);
void wavelog_radio_set_enabled(bool on);       /* NVS write: web / LVGL task only */

typedef struct {
    int  sent;          /* requests answered 2xx since boot */
    int  last_status;   /* last HTTP status, 0 = none yet or no answer */
    char error[80];     /* empty when the last request worked */
    unsigned hz;        /* what the last accepted request carried */
    char mode[8];
} wavelog_radio_status_t;
void wavelog_radio_status(wavelog_radio_status_t *s);

/* Pure, host-tested: the mode word Wavelog expects for a Kenwood-style name
 * from the QMX ("DiGi" -> "PKTUSB", "CW-R" -> "CWR"). Never NULL. */
const char *wavelog_radio_mode(const char *qmx_mode);
/* Pure: the JSON body. Returns its length, or -1 if it did not fit. */
int wavelog_radio_body(char *out, size_t cap, const char *key, const char *radio,
                       unsigned hz, const char *mode, long utc_secs);
