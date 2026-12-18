# FT8/FT4 Receive & Decode List

The panadapter includes **on-device FT8 and FT4 decoders** and a live list of heard stations.


### 1. FT8 & FT4 View

Swipe → from the left edge to open the **page picker**, then tap **MODE: FT8** or **MODE: FT4**. The picker lists all seven pages - Panadapter, CW, RTTY, FT8, FT4, JS8 and WSPR - so each one is a single tap rather than a sequence of swipes. The same decode list and waterfall serve all three modes — FT8, FT4 and **JS8** — switched with the **Preset** dropdown in the left pane (top). JS8 adds a Conversation tab and free-text sending; see [JS8](js8.md).

**FT4 notes:**
- Decodes refresh roughly twice as fast as FT8 because slots are 7.5 seconds
- Slot countdown shows 7.5 s instead of 15 s
- All filtering, priority, and auto-reply features work identically in FT4
- Time-sync from decoded signal timing works in both FT4 and FT8 (the bottom-bar clock shows `UTC(FT4)` when synced from an FT4 decode)
- **v0.19.4 made FT4 reliable**: a memory-placement fault previously killed decoding on every other slot (FT8's longer slots mostly hid it), the EVEN/ODD slot markers were on the wrong 15-second grid, and the slot clock could visibly jump between slots — all fixed; if FT4 seemed deaf or erratic on an earlier version, update the firmware

You'll see:

- **Decode list** (right pane) — every station heard, ordered so the ones that matter to you are at the top (see [Decode List](#2-decode-list) below)
- **Waterfall, TX status line and counts** (left pane) — the waterfall shows the last two cycles (see [Waterfall](#5-waterfall-on-the-ft8-page)). Under it, `Last cycle: n   In list: n` gives the number of messages decoded in the last cycle and the number of stations in the decode list. The browser shows the same.
- **Call CQ button** — start a CQ (requires QMX on the air)
- **Options button** — include/exclude stations, prioritise by SNR/distance, show only CQ callers, and the **Roster** (DXCC, States, LoTW)

### 2. Decode List

The list shows every decoded FT8 message:

```qmxdiagram
type: timeline
title: One FT8 slot - 15 s, and what DT and DTR measure
span: 15
seg: 0-12.64 steel a transmission - 12.64 s, 79 symbols
seg: 12.64-15 dim dead air - 2.36 s
mark: 0-0.014 red our TX starts at +14 ms
tick: 0, 5, 10, 15
note: steel | DTR is the RAW offset of a received signal from the slot boundary. It carries about 0.5 s of receive latency - the QMX SDR plus USB buffering - so it is not comparable with WSJT-X
note: trace | DT is that same offset corrected against the band consensus, so the shared latency cancels and an on-time station reads about 0.0. This is the WSJT-X-style number
note: dim | the decode runs after the capture, in the dead air and into the next slot. That is why a reply must be decided before the next boundary, not after it. FT4 is the same shape at 7.5 s - a 5.04 s burst and 2.46 s of dead air
```

**DT and DTR are two different quantities**, which the table below spells out and the
picture above shows: DTR is the raw offset from the slot boundary and carries about
half a second of receive latency, while DT is that offset corrected against the band
consensus, so the shared latency cancels and an on-time station reads about zero.

| Column | Meaning |
|---|---|
| **SL** | Slot parity: **E** (blue) or **O** (amber) |
| **CALL** | Their callsign |
| **MESSAGE** | The full decoded message text |
| **COUNTRY** | Country, spelled out where it fits and shortened where it does not - never a 3-letter code (v1.15.0). For a call with a slash, the half that names a place counts: `VP2V/WE9G` is Br. Virgin Is., `G0XYZ/W3` is USA, `AD8LV/P` is USA (v2.2.1). From v2.3.0 the cell's colour shows whether the entity is new, worked or confirmed, see [Roster](#roster-v230) |
| **SNR** | Signal-to-noise estimate, colour-banded by strength |
| **TONE** | The station's audio tone within the FT8 passband (v1.3.1). Called **HZ** in the browser |
| **DT** | Slot-timing offset in seconds, corrected against the band consensus — an on-time station reads ~0.0. This is the WSJT-X-style number. It reads `--` until at least **two separate stations** have been heard, because with one station the correction is that station's own offset minus itself, which is zero by construction and not a measurement (v1.3.1, corrected in v1.17.0) |
| **DTR** | *Browser only.* The **raw** slot-boundary-relative offset, uncorrected. It includes about 0.5 s of one-way receive audio latency (the QMX SDR plus USB buffering), so it is **not** comparable with WSJT-X's DT — but it is the number that moves when a transmitter's timing moves, which is what you want when you are checking your own TX. Both columns sort on the raw value (v1.17.0) |
| **KM / MI** | Great-circle distance from your grid. A `~` means the station never sent a grid, so the distance is worked out from its country and is approximate (v1.14.4) |
| **BRG** | *Browser only.* Bearing from your grid. Removed from the Tab5 list in v1.14.4 to make room for spelled-out country names |
| **AGE** | Seconds since the station was last decoded |

The Tab5 shows `SL CALL MESSAGE COUNTRY SNR TONE DT KM AGE`. The browser shows
`SL CALL MESSAGE COUNTRY SNR DT DTR HZ KM BRG AGE`.

All three lists — this one, the SelfSpotter LIST tab and WSPR — use the same
column order and capitalised headings since v1.15.1, so the same kind of
information sits in the same place whichever screen you are on.

**Own call highlight** — your callsign is shown in **inverted colours** (red fill, white text) so you spot replies to you instantly.

**How the list is ordered.** Top to bottom:

1. **The station you are working** (asked for by Don WB0LQW) — during an exchange there are several transmissions each way, and the partner's messages used to sort down-screen where you had to hunt for them. Now *everything* from them stays at the top: their reply to you, their CQ while you are mid-exchange, and a message they send to a third station — which is exactly when you most want to see it. It covers a hand-typed reply as well as an automatic exchange, and matches on their **callsign**, so a third station merely mentioning them is not promoted. It releases the moment the QSO completes (their closing `73` contains your callsign, so rule 2 keeps it up there anyway).
2. **Messages addressed to you** — anything containing your callsign.
3. **CQ calls.**
4. **Everything else, strongest signal first.**

**Stale entries** — the list is a live picture of who's on frequency now; stations not heard again within **2 minutes** drop off automatically.

**After a band hop** *(v2.2.0)* — the stations heard on the previous band stay in the list, in darker grey under a line such as `20m - before the hop - 14:32 UTC`. They cannot be answered from the new band. See [Band hopping](ft8-tx.md#band-hopping-ft8-and-ft4-v220).

**During your own CQ run** — stations transmitting on *your* transmit slot (which you can't hear while transmitting) are hidden from the list and return when the run ends; other stations' CQ rows are hidden during a run as before.

**Nonstandard callsigns** — special-event and compound calls now resolve to the full callsign instead of showing `<...>`, once the station has been heard in full.

### 3. FT8 Options

Tap the **Options** button to open the Options window. From v2.3.0 it fills the
whole screen and has three parts:

- **Top left: four text filters.** Two *Include* rows and two *Exclude* rows,
  each with a checkbox to turn it on and a text field.
- **Top right: four buttons in a 2 x 2 block.** **Save** and **Cancel** beside
  the Include rows, **Sync Time** and **Roster** beside the Exclude rows.
- **Below: the options in three columns of five rows.**

| Row | Column 1 | Column 2 | Column 3 |
|---|---|---|---|
| 1 | Never auto-call worked-before | Hide worked-before | Auto-work pileup |
| 2 | Show only CQ callers, Max age | Exclude plain CQ callers | Pick callers myself |
| 3 | Skip TX1 (send report first, no grid) | Show CQs in my run | Allow grey-listing |
| 4 | Auto-answer CQ: (priority) | Skip CQs not for me | Tap to Auto-work |
| 5 | Field Day: (class, section) | Fox/Hound: | Keep calling if busy |

When **Auto-answer CQ** or **Auto-work pileup** is ticked, a warning line under
the rows says that the Tab5 transmits unattended.

**Roster** opens a second window over this one, for the DXCC, State, LoTW and
new-call filters. See [Roster](#roster-v230) below. Each window saves only its
own settings, so a Save in one does not undo a change in the other.

**Text filters.** The Include rows show only decodes that match *any* word in
them; the Exclude rows hide decodes that match any word. The match is on the
whole message text, so `POTA` finds `CQ POTA ...` and `/P` finds a portable call.
Separate the words with spaces or commas. A row works only while its checkbox
is ticked, so you can turn a row off without erasing the text.

The options, one by one:

- **Never auto-call worked-before** — the one entry in this list that does *not*
  change the list. Every other filter here hides rows; this one only stops the
  **machine** calling a station already in your log on this band — CQ answers,
  the pile-up, Auto-work and the robot all pass over them. Worked stations stay
  in the decode list either way, greyed, and you can still tap one to work it.
  Per band: the same call on another band counts as new. (It was called
  "Exclude stations worked before", which read as a promise about the list.)
- **Hide worked-before** — the companion to the entry
  above rather than part of it. This one *does* change the list: tick it and a
  station already in your log on this band disappears from the decode list
  altogether, on the Tab5 and in the browser. Off by default, so the grey
  behaviour above is what you keep unless you ask for this. The two are
  separate on purpose - working duplicates by hand while the machine leaves
  them alone is a perfectly normal way to operate. The station you are
  mid-exchange with is never hidden.
- **Show only CQ callers** — hide replies, show only CQ messages. With
  **RR73 counts as CQ** ticked in the Roster window, a station's sign-off
  (`RR73`, `RRR` or `73` as the last of three words) also counts, because a
  station that has just finished a QSO usually calls CQ next. A message to
  you, and the station you are working, always show
- **Max age** — how long a station stays in the list after its last decode:
  30, 45, 60, 75 or 90 seconds. It does not change the pile-up list
- **Exclude plain CQ callers** — hide a plain `CQ` call. A directed CQ, such
  as `CQ POTA` or `CQ DX`, still shows
- **Show CQs in my run** — off by default. While you are running your own CQ, other
  stations' plain CQ calls are hidden so that replies addressed to you are not buried
  under unrelated traffic. Turn this on to keep seeing them, so you can spot a station
  worth breaking off for during your listening slot. It changes the list only; it does
  not change who the robot or Auto-work-pileup will answer
- **Skip TX1** — when you pounce a station, open with your signal report straight away instead of the grid exchange, for a quicker QSO (falls back to the normal grid exchange if the station has dropped out of the decode list)
- **Allow grey-listing** — off by default. A station that times out two of your pounces in a row is set aside: the robot and Auto-work-pileup skip it, its decode row turns **violet**, and tapping it offers to clear it from the grey-list instead of opening the TX dialog. Handy on a busy band where one station simply never comes back. The list is held in memory only and forgotten at power-off
- **Auto-answer CQ** — the robot: it answers CQ calls on its own. The dropdown
  beside it picks whom: **Strongest**, **Weakest** or **Most distant**. Off by
  default; see [Auto-Reply](#7-auto-reply-robot-mode) and [FT8 Transmit](ft8-tx.md)
- **Auto-work pileup**, **Pick callers myself**, **Tap to Auto-work**,
  **Skip CQs not for me**, **Keep calling if busy**, **Field Day** and
  **Fox/Hound** change how the Tab5 transmits. They are described in
  [FT8 Transmit](ft8-tx.md)

All filters persist across sessions. Toggle any filter on/off to enable or disable it without erasing the criteria.

In the browser, the same settings are behind the **Settings** button in the
bottom bar, in the group *FT8 filters*. The Roster settings are in that group
too; there is no separate Roster window in the browser.

#### Roster (v2.3.0)

The roster tells you which stations are worth working for an award, and can hide
the rest. It answers *"is this a new country, a new State, or a station that will
confirm?"* for every row. It was asked for by Dan AD8LV, after the roster in
GridTracker.

It has two parts:

- **The COUNTRY cell shows the DXCC state of each station.** This is always on.
  It changes nothing in the list, only the colour of that one cell.
- **The Roster window hides stations you do not need.** All of it is off by
  default.

**COUNTRY cell colours.** The same colours are used on the Tab5 and in the
browser.

| Cell | Meaning |
|---|---|
| **Magenta fill, white text** | A new DXCC entity: not in your log on any band |
| **Orange text** | New on this band. Shown only when **Count** is set to **This band** |
| **White text** | Worked, not confirmed |
| **Grey text** | Confirmed |
| **Teal fill** | A new State or province in an entity you have worked. Shown only while that country is chased, see [States and provinces](#states-and-provinces) |
| Plain colour | Not known: the call has no DXCC entity, the Tab5 is still reading your log, or the row is from the band before a hop |

"Worked" comes from the Tab5's own QSO log. "Confirmed" comes from a list of
confirmations that you load, see [Where confirmations come from](#where-confirmations-come-from).
Without that list every worked entity reads as worked, never as confirmed.

While a State group is chased, the cell also carries the State code, for example
`USA TX`.

**The Roster window.** Open it with **Options → Roster**. Left column, top to
bottom:

- **Only wanted entities** — hide every station whose entity you do not need.
  What counts as *needed* is set by the next two rows. A station whose entity
  is not known is never hidden.
- **Wanted:** — **New entity** (not worked) or **Not confirmed** (not worked,
  or worked and not confirmed).
- **Count:** — **Mixed bands**: an entity counts once, on any band. **This
  band**: each band counts on its own, so an entity worked only on 40 m is new
  on 20 m.
- **Also new calls** — with Only wanted entities: also show a station you have
  never worked on any band, even in an entity you do not need.
- **LoTW users only** — hide a station that has not uploaded to ARRL's Logbook
  of The World in the last 6 months (183 days). A new entity, or a new band
  with Count set to This band, is always let through: a DXpedition on a local
  call often never uploads to LoTW, and a first QSO with a new entity is worth
  having anyway. The list of LoTW users comes from ARRL
  (`lotw-user-activity.csv`, about 6.4 MB). The Tab5 downloads it when you
  save with this box ticked, at start, and then every 24 hours. It is not
  downloaded while the box is off. No station is hidden by this box until the
  list has loaded.
- **RR73 counts as CQ** — changes **Show only CQ callers** in the Options
  window, see above. It has no effect on its own.
- **Confirmations from Wavelog** — read your confirmations from your own
  Wavelog server, see below.

Under them, **Chase States/provinces in:** has eight buttons: **US, CA, AU, JA,
RU, CN, MX, DE**. See [States and provinces](#states-and-provinces).

The right column is a summary, updated every 2 seconds while the window is
open:

- the scope (**All bands** or **This band**), and how many entities you have
  worked and confirmed in it,
- the confirmation source and its date, for example `LoTW report 05 Dec`, or
  `No LoTW report`,
- **LoTW users**: the number of LoTW users loaded, or `off`, `save`,
  `loading` or `failed`,
- **Wavelog**: the number of rows read, or `off`, `save`, `waiting`,
  `pulling`, or `failed:` with the reason,
- **States wkd/cfm**: worked and confirmed States for each chased country.

`save` means the box is ticked but not saved yet: the download starts when you
tap **Save**.

**Who is never hidden.** The station you are working, and any station whose
message contains your callsign, always show, whatever the roster settings are.

**Where confirmations come from.** You load them in one of two ways. Each one
replaces the list loaded before it.

1. **A file.** In the browser, open **QSO Logs → DXCC confirmations ↑** and
   pick an ADIF file: your LoTW QSL report (*Your QSOs → Download Report* on
   the LoTW site, with QSL details), or an export from your logger. A QSO
   counts as confirmed when it has `LOTW_QSL_RCVD:Y` or `QSL_RCVD:Y` (paper).
   The browser then asks whether eQSL confirmations (`EQSL_QSL_RCVD:Y`)
   should count too; most award programmes do not accept them. The file is
   read once; only a table of entities and States is kept on the Tab5, not
   the file. The table survives a restart.
2. **Wavelog.** Tick **Confirmations from Wavelog**. The Tab5 reads worked and
   confirmed QSOs from the Wavelog server set under **QSO Logs → Cloudlog
   upload ↑** (server address, API key and station profile), at start and
   then every 6 hours. If a pull fails, the last good list stays and the
   summary shows why.

**States and provinces.** With **Only wanted entities** on, a button under
*Chase States/provinces in:* also shows a station from a State or province you
need, in that country, even when you no longer need the country itself.

The Tab5 finds the State of a station from, in this order:

- the call itself (Canada, Australia and China use the call area),
- the station's grid,
- your own log and your loaded confirmations (the ADIF `STATE` field),
- a callbook: **callook.info** for US calls, and **HamQTH** for US and Russian
  stations. HamQTH needs a free account: set it in the browser under
  **QSO Logs → Set HamQTH login**. The link then shows the login state. The
  callbooks are asked only while a State group is chased. Data provided by
  HamQTH.com.

Japan, Mexico and Germany have no callbook source. A station there gets a State
only when your log or confirmations name it.

A State whose source is unknown does not show a row: the entity alone decides.

!!! note "Load the confirmations again after you turn on a State group"
    A confirmations file loaded before v2.3.0, or before you chased any
    State, holds entities only. The summary then says
    `States: load report again`. Load the same file again.

**JS8.** The JS8 page uses the same decode list, but the roster filters do not
apply there: in JS8 the Stations list ignores Show only CQ callers, RR73 counts
as CQ, Only wanted entities, Also new calls, LoTW users only and the State
buttons. JS8 stations seldom send `CQ`, so those filters emptied the list. The
COUNTRY colours and Hide worked-before still apply.

**In the browser.** The decode list carries the same colours. The settings are
in **Settings → FT8 filters**. Each one has a help text when you hover over it.

**In the config file.** The keys are `roster_only_wanted`, `roster_wanted`
(`new` or `not_confirmed`), `roster_count` (`mixed` or `band`),
`roster_new_calls`, `roster_lotw_only`, `roster_rr73_cq`, `roster_wavelog` and
`roster_states` (for example `US,CA`, or `none`).

#### Stations you skipped (v1.20.5)

The **Skip** button ends the exchange in progress and leaves the robot running;
the station is not called again this session. From v1.20.5 the web FT8 page
lists those stations under the grey-list line, and each one can be cleared on
its own or all at once *(Randy N4OPI)*.

It is a **separate list** from the grey-list above: that one is the software
setting aside a station that never answers, this one is your own decision, and
one button should not quietly undo both.

#### Your state (v1.20.5)

**Settings → Station → Your state**, beside Your grid. Two letters. With it set,
the robot passes over a CQ aimed at a different US state. Leave it empty — as
everyone outside the USA should — and every state call is answered as before,
because the radio knows which country you are in but not which state.

!!! warning "`CQ DE` is never read as Delaware"
    On the air `DE` almost always means *from*, not the state. In one operator's
    log there were fifty-one `CQ DE` decodes, from Florida, New York and
    California, and none from Delaware — so treating it as a state call would
    have cost every one of those contacts.

### 4. Decoding Performance

On a reasonably busy band, expect roughly **15–20 distinct messages per slot** in
either mode. That is messages, not contacts — one QSO produces several.

**A second decode pass (v2.1.0).** When the first pass has finished, a second one
works through the strongest signals it could not resolve, within a six-second
budget. Measured on the air over 1213 cycles on 20 m, it adds **about 20%** more
messages per cycle — 11.3 a cycle before, 13.6 after.

Two things to expect from it:

- Its decodes **appear a few seconds later** than the rest, so the list grows
  again after it first settles, and the **RX:** count steps up a second time.
- They are **shown and spotted, but never acted on**. A message that arrives
  this way does not answer a call, does not advance a QSO and never keys the
  radio — by then the reply window for that cycle has passed.

Nothing to switch on. On a quiet band it finds little and costs nothing you can
see.

Decoding uses **both processor cores**: the decode task works one half of the
candidate list on core 1 while a helper takes the other half on core 0, and both
run against a waterfall that was built during the capture rather than after it.
That is what makes the results appear a second or two into the following slot
instead of most of the way through it.

**What limits it:**

- **LDPC error correction is heavy**, and most candidates the search finds are
  false alarms that use the full iteration budget before being discarded
- **The spectrum and waterfall** are being drawn from the same audio at the same time
- **USB audio must be serviced continuously** — a gap there costs decodes far more
  than a slow decoder does

**FT4 advantage:** because FT4 slots are half as long (7.5 s vs 15 s), you get refresh feedback roughly twice as fast, which feels snappier on a crowded band even though the per-slot decode count is the same.

The panadapter prioritises **receive latency** (decode every 15 s, not accumulate) over volume.

### 5. Waterfall on the FT8 Page

The left pane has a waterfall of the audio between 200 and 2800 Hz, the range of the transmit tone. It shows **two cycles**: 30 seconds on FT8, 15 seconds on FT4. The newest row is at the top. A tab at the right edge has the colour of the slot (even or odd). Rows taken while the Tab5 transmits are drawn in one fixed bright level.

- **Resolution:** the waterfall has its own FFT of the 12 kHz decoder audio, with about 6 Hz per bin. A 50 Hz FT8 signal draws about 50 Hz wide. It is not the panadapter spectrum.
- **Markers:** a deep pink band marks your transmit tone, and a light pink band marks your QSO partner. Both are as wide as one signal.
- **Browser:** the page fetches the rows from the Tab5 (`GET /api/wf`), because the spectrum stream stays paused on the FT8 page. The pause protects the slot timing.
- **Transmit tone window:** the same waterfall shows under the strip in the tone picker, on the same Hz axis.
- **Other traffic** (CW, SSB, interference outside 200-2800 Hz) shows on the Panadapter page.

### Counts: Last cycle and In list

The pane shows two numbers, always, in FT8 and FT4:

- **Last cycle** is the number of messages decoded in the last cycle. It is one final number, set after the last decode pass. It shows `--` until the first cycle has ended. It stays during a transmission.
- **In list** is the number of stations in the decode list. A station leaves the list when it is older than the age limit. The web page also shows that age.

JS8 shows its own count.

### 6. Tap to Reply

Tap any FT8 row in the decode list to **prepare a reply**:

1. A confirmation modal pops up showing your message
2. You can review the target callsign, grid, and SNR
3. Tap **Send once** to send this one message, **Work station** to run the whole QSO, or **Cancel** to abort

The reply always follows FT8 protocol (correct parity, proper message sequence) — you can't accidentally send a garbled or out-of-order message.

**Pile-up list.** If a station answers you while you're busy with another contact, they used to disappear from the list once they stopped transmitting. They're now remembered in a **Pileup** list — the **ADIF-log** button on the FT8 screen turns into a **Pileup** button (a different colour) whenever callers are waiting. Tap it to see who's called you, tap a station to work them, or tap the ✕ to dismiss one. See [FT8 Transmit](ft8-tx.md) for the full workflow.

### 7. Auto-Reply (Robot Mode)

⚠️ **Experimental** — enabled via a checkbox in the Options modal.

When robot mode is on, the Tab5 **automatically replies to CQ** without waiting for you to tap. It scans each FT8 slot for CQ callers matching your filters, picks the highest-priority station, and sends a full QSO exchange (TX1 -> wait for report -> TX2 -> wait for RR73 -> TX3). Everything is logged to ADIF.

**Important:** Robot mode **keys the QMX for real** — your signal goes on the air. Never leave it unattended unless you're confident in your filters and your station is in a safe state.

### 8. Search & Window

The decoder uses an **FFT-based search window** to find candidate tone blocks, at whichever tone spacing the active mode uses — **6.25 Hz** for FT8's 8 tones, **20.83 Hz** for FT4's 4.

**Frequency stability:** The QMX's USB audio clock isn't bit-exact 48 kHz, so decodes slide slowly over time. The panadapter **re-locks to UTC boundaries every 15 seconds** (the slot boundary), preventing long-term drift.

### 9. Time Sync for FT8

FT8 requires **UTC time accurate to ±1 second** for slot synchronisation. The panadapter gets time from:

1. **WiFi + SNTP** (if available) — most accurate, syncs every ~hour
2. **Tab5 RTC** (if set) — accurate to ±1 min, no internet needed (POTA)
3. **QMX GPS** (if QMX has GPS) — re-syncs the RTC every 5 minutes
4. **Manual** — you can set time via the settings drawer

See [Time Sync](time-sync.md) for details.

---

**Next:** Learn about [FT8 Transmit](ft8-tx.md) or go back to [Panadapter](panadapter.md).
