// Roster confirmations pulled from the operator's Wavelog (issue 25, Dan AD8LV).
//
// The same server, key and station id as the QSO upload (Cloudlog settings).
// POST <base>/index.php/api/get_contacts_adif asks for the whole log reduced
// to DXCC, BAND, LOTW_QSL_RCVD and QSL_RCVD; Wavelog drops the duplicate rows,
// so a log of thousands of QSOs comes back as a few hundred rows. An older
// Wavelog that ignores that request sends its full ADIF instead; both are read
// (wavelog_parse.c). The result REPLACES the uploaded reference (award.c):
// the logbook already holds the LoTW confirmations it synced.
//
// While roster_wavelog is on: once at start, then every 6 h. A failed pull
// leaves the previous reference in place and retries in 15 min.
#pragma once

#include <stdbool.h>
#include <stdint.h>

void wavelog_pull_init(void);

// Pull now, on or off (the operator asked: Save with the box ticked, or the
// web button). Returns at once; the task does the work.
void wavelog_pull_request(void);

typedef struct {
    bool    busy;
    bool    ok;            // the last attempt succeeded
    int64_t when;          // unix time of the last attempt, 0 = never
    int     rows;          // rows (or QSOs, ADIF reply) read
    int     worked;        // entities in the new reference, Mixed
    int     confirmed;
    char    msg[96];       // what to show: result or failure, operator words
} wavelog_pull_status_t;
void wavelog_pull_status(wavelog_pull_status_t *out);
