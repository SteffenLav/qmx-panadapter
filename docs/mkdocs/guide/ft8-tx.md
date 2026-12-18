# FT8 and FT4 Transmit

The panadapter **keys the QMX and transmits full FT8/FT4 QSOs** — reply to CQ, run your own CQ, auto-answer (robot mode), or conduct a full exchange.


### 1. FT8 vs FT4 — Which to Use?

Both modes transmit via the same CAT interface; the difference is **slot length and symbol rate**:

| Feature | FT8 | FT4 |
|---------|-----|-----|
| **Slot length** | 15 seconds | 7.5 seconds |
| **Symbols transmitted** | 79 | 105 |
| **Symbol duration** | 160 ms | 48 ms |
| **QSO time** (full exchange) | ~90 sec (6 slots) | ~45 sec (6 slots) |
| **Use case** | Weak signal, SOTA/POTA | Busy bands, contests |
| **Preset picker** | Panadapter mode -> Freq dropdown | FT8 mode -> Preset picker |

**Choose FT4 when:**
- The band is crowded (faster exchanges, less QRM)
- You're in a contest (time is critical)
- You want quicker pileup resolution

**Choose FT8 when:**
- Signal is marginal (longer decode window tolerates more QRN)
- You're portable/POTA (less pressure to transmit fast)
- You prefer the relaxed pace

FT4 has full feature parity with FT8, including time-sync from decoded signals (fixed in v0.19.3 — the time-sync modal shows "FT4" when appropriate and the bottom-bar clock correctly reads `UTC(FT4)` while in FT4 mode).

### 2. Switching Between FT8 and FT4

**In FT8 screen (left pane):**
- Tap the **Preset** dropdown (shows current frequency/mode)
- Select an FT4 frequency to switch to FT4
- Select an FT8 frequency to switch back

**In Panadapter screen:**
- Tap the **Band preset dropdown** (top left)
- Some bands have both FT8 and FT4 frequencies listed
- Tap the FT4 variant to switch

Your **settings are sticky** — when you switch back to FT8 or FT4, the panadapter remembers your last frequency, bandwidth, and filter settings for each mode.

**Each sub-mode keeps its own frequency.** FT8, FT4 and JS8 have different
calling frequencies on every band, so they are remembered separately: leave JS8
on 14.078, come back to FT8, and you land on 14.074 rather than on where JS8
was. Earlier versions shared one memory between the three, so a visit to one
moved the other two.

The **decode list and pileup are cleared** on the switch (v1.3.3). The two modes use different slot lengths, so stations decoded under the old timing describe a band the new mode cannot hear — and leaving them on screen meant you could tap one and try to work a station that was no longer there.

### 3. Modes of Transmission

#### 1. Reply to a CQ

In FT8 view, tap a CQ row in the decode list. A confirmation modal appears:

```qmxdiagram
type: panel
title: Confirm FT8 Transmission
row: K9ZZ EN52   -07   2138 Hz
row: W1AW FN31   -12   1406 Hz   <- the row you picked
row: SV1ENG JN37 -09   1869 Hz
row: TX1: W1AW OZ1LAV JO45
buttons: Cancel!, Work station, Send once+
note: dim | drag up or down the list to move the highlight before you lift your finger
note: amber | Send once sends this message once; Work station runs the whole exchange for you
```

- **Send once** (green) — send this one message on the next correct slot
- **Work station** (blue) — handle the entire exchange automatically (TX1 -> wait for report -> TX2 -> wait for RR73 -> TX3 73)

Up to v2.2.0 the buttons were called **Transmit** and **Auto Pounce** *(renamed for Dan AD8LV)*. The line under the message says which audio tone and which time window the message goes out in. **Next slot in ~N s** is the time until that window, if you press now.
- **▲ / ▼ Nudge** — move the target to the row above or below, without closing the modal and redoing the selection gesture
- **Cancel** — abort

**Send once is intelligent (v1.3.0)** — it builds the correct *next* message from what that station last sent, exactly like a WSJT-X double-click: their CQ -> your grid (or your report, with Skip TX1 on), their grid -> your report, their report -> `R`+your report, their `R`-report -> `RR73`, their `RR73`/`73` -> `73`. You can run a whole QSO one Send once tap at a time — and sending the closing `RR73`/`73` **logs the QSO to ADIF** just like an automatic contact. Work station is offered on every message except the closing `RR73`/`73` — so you can take over a half-finished exchange and hand the rest to the sequencer, not only start one from scratch. On a closing row there is nothing left to sequence, so it offers Send once only (and sending it still logs the QSO).

**A quick tap is enough** — you do not need to hold a row before releasing. Hold-and-drag still works for selecting across rows in a busy list.

**Tap to Auto-work (skip the confirm window).** With **Tap to Auto-work** ticked in the Options modal, a tap on a decode starts Work station at once — no Confirm FT8 Transmission window. Use it when you want to answer a station in the very next slot. A closing `RR73`/`73` row still opens the window. Off by default.

The reply follows **correct FT8/FT4 parity** — if you're replying to an even slot, you transmit on the odd slot, and vice versa. For FT4 the countdown timer correctly counts down in 7.5-second slot increments, not 15-second FT8 ones.

**Skip TX1 (faster pounce).** With **Skip TX1** enabled in the Options modal, pouncing a station opens with your signal report straight away instead of the grid exchange — saving one round trip. If the station has already dropped out of the decode list, it falls back to the normal grid exchange automatically.

**If your target is working someone else**, the Tab5 stops calling and goes idle. The status line shows `<call> busy with <other> - moving on`, and the next decode count replaces it. The station is remembered for 5 minutes: if it answers you, signs off with the other station, or calls CQ, the Tab5 calls it again by itself. See [Waiting for a busy station](#waiting-for-a-busy-station).

#### Working a pile-up

When you call CQ (or work a busy run), more than one station may answer at once — and a caller who replies while you're mid-QSO with someone else used to vanish from the live decode list as soon as they stopped transmitting. They are now kept in a **Pileup** list so you don't lose them:

- Whenever one or more stations are waiting, the **ADIF-log** button on the FT8 screen becomes a **Pileup** button in a distinct colour, and reverts once the list empties.
- Tap **Pileup** to see everyone who has called you and isn't worked yet.
- **Hold the button to open the ADIF log** — the log stays reachable even while the button reads "Pileup" (a one-time hint appears the first time it flips).
- Tap a station in the list to work them (the same confirmation modal as a decode-list tap), or tap the small **✕** to dismiss them without working them. The reply is the correct **next** message for that station, built from whatever they actually last transmitted — usually a signal report for someone who has just called you, but an `R`+report if they came back later with a report of their own (v1.3.2; the same laddering as tapping a decode-list row).
- A station is removed from the list automatically once you start a QSO with them, and a just-completed contact's trailing 73 can't put them back.
- Stations you've worked before still appear in the pileup unless **Never auto-call worked-before** is checked — the pileup follows the same rule as the auto-answer.

The pile-up tracker never transmits on its own — it only remembers callers; you choose who to work. If you'd rather it *did*, check **Auto-work pileup** in the Options modal: the strongest waiting caller is pounced automatically when your current QSO completes — or immediately, if you enable it with callers already waiting and nothing else in progress. It carries the same unattended-TX warning as the robot. *(v2.1.1)* A caller not heard in their last two slots (about 75 s) is skipped, so a report is not sent to a station that has left.

#### Pick callers myself

Normally, while you are calling CQ, the first station to answer starts the exchange straight away. Check **Pick callers myself** in the Options modal and that no longer happens: an answering station waits in the pile-up until *you* tap them, and from that point the exchange runs automatically as usual.

Only the *choice* becomes manual. You are not signing up to type anything, or to send each message by hand.

Two things it deliberately does:

- **It keeps calling CQ while you decide.** The pile-up carries on building, which is usually what you want when activating — and a radio that fell silent while you thought about it would look like it had stopped working.
- **It overrides Auto-work pileup.** Both settings decide who to work next, so if you have asked to choose, nothing else picks for you a moment later.

Off unless you turn it on, so nothing changes for anyone who does not want it.

### 2. Call CQ

Tap the **Call CQ** button. A modal opens:

```qmxdiagram
type: panel
title: CQ Messages (check the active)
row: [x] CQ OZ1LAV JO65
row: [ ] CQ DX OZ1LAV JO65
row: [ ] CQ POTA OZ1LAV JO65
buttons: Cancel!, + call grid, Save+
note: dim | CQ stop and Listen sit top-right and apply on the tap - no Save needed
```

Choose a preset (or edit/save a new one), then tap **Transmit**. The QMX starts calling CQ and listening for replies.

**CQ tone selection** — the panadapter automatically picks a quiet frequency (6.25 Hz tone spacing, 200–2800 Hz audio range, no other stations nearby). If your chosen tone gets busy during a QSO, the panadapter **auto-relocates to the nearest clear frequency** to avoid stepping on other stations.

## Where your transmission sits in the slot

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

Your burst starts **14 ms after the slot boundary** and runs 12.64 s, so the last
2.36 s of every slot is dead air. That gap is the whole reason a reply has to be
decided before the next boundary rather than after it — the decode of the slot you
just heard is still running in it.

## What the TX status line is telling you

The left pane carries a persistent status line under the slot countdown. The
colour is the quickest read; the text says which station and which tone.

| Colour | Line | Meaning |
|--------|------|---------|
| **Red** | `TRANSMITTING: <message>` | A burst is going out, with your audio tone on its own line. Tap to abort. |
| **Amber** | `TX armed: <message>` then `nnnn Hz -> EVEN/ODD, ~Ns` | Waiting for the slot. Tap to cancel. |
| **Red-orange** | `FREQ BUSY` | Your tone is occupied (+/-50 Hz guard), and the warning names the frequency. During a CQ run this self-heals - the next cycle hops to the nearest clear tone. Mid-exchange, move it yourself with the TX tone control. |
| — | `<call> busy with <other> - moving on` | The station you called is working somebody else. The pounce is dropped and nothing is armed, but the station is remembered for 5 minutes and can be called again automatically (see [Waiting for a busy station](#waiting-for-a-busy-station)). |
| **Green** | QSO complete | |
| **Orange** | QSO timed out | Tap to clear. |
| **Dim white** | capturing / decoding / symbol count | The engine's own status, passed through. Nothing is armed. |

!!! note "Amber means armed, not transmitting"
    An armed burst has not keyed the radio yet. Cancelling an amber line costs
    nothing; cancelling a red one aborts a transmission in progress.

**CQ auto-stop** — by default the panadapter keeps calling until someone answers. If you'd rather call a few times and then pause (a common courtesy on a quiet band), long-press **Call CQ** and tap the **CQ stop** button at the top-right of the preset editor: it cycles through never / 1 / 2 / 3 / 4 / 5 / 10 calls and applies immediately, no Save needed. While calling, the TX status shows the progress ("call 2 of 4"); after the last unanswered call the panadapter listens through one more receive slot (an answer to your final call still starts the QSO normally), then stops and goes idle. Applies to every CQ run, including the automatic resume after a completed or timed-out QSO — each fresh CQ sequence starts the count over.

**Listening slot** - while you are transmitting you are deaf to your own time window, so
the occupancy picture for the window you transmit in is the one that goes stale. The
**Listen** button in the preset editor (under **CQ stop**) can spend one slot receiving
after every 3, 5 or 10 calls. Off by default, because it changes your on-air cadence, and
like CQ stop it applies on the tap with no Save needed.

### 3. Auto-Reply (Robot Mode)

⚠️ **Requires explicit checkbox in the Options modal** to enable.

When robot mode is on and you're idle, the panadapter scans every FT8 decode for CQ callers matching your filters, picks the highest-priority match (Strongest SNR, Weakest SNR, or Most distant grid — your choice), and starts a full QSO:

1. **TX1** — send your call, grid
2. **RX** — wait for their report
3. **TX2** — send their report + your call back
4. **RX** — wait for RR73 or 73
5. **TX3** — send 73 or RR73 (exchange complete)
6. **Log** — ADIF entry created, move to next CQ

## Pause — skip one transmission

Sometimes you want to *listen* on your own slot: to check the frequency is still
clear, or to hear whether the station you are working is actually answering you
rather than someone else.

**Pause** sits with Re-send, RR73 and 73 in the mid-QSO row, and it is on the
browser page as well as the Tab5 (v1.16.2). It skips exactly one transmission
and leaves the exchange intact — unlike **Cancel**, which ends it.

**The row now stays up until your final is acknowledged (v1.20.2).** Until this
release it vanished the instant the closing RR73 or 73 was sent - so the one
window in which a missed final could still be put right was the one window with
no buttons in it. The machine has always kept watching for five minutes and
re-sending on its own; now you can see that it is doing so, and act inside it:

- Only **Re-send** and **Cancel** are offered, because RR73 and 73 are built
  from an exchange that has already closed.
- **Re-send** puts that same final back on the air - the RR73 if that is what
  you sent, not a bare 73.
- **Cancel**, or a tap on the Tab5's TX indicator, says the contact is over and
  stops the machine re-sending too.
- Pressing Re-send does not use up the machine's own six tries.

The QSO is logged when the final leaves the air, as it has been since v1.20.0 -
none of this delays the log entry.

- It shows a **pause** symbol normally and a **play** symbol on yellow while a
  transmission is being skipped, so you can see the state at a glance.
- Press it again and the pause is taken straight back, re-arming the
  transmission if the slot still has room.
- It works while **calling CQ** as well as mid-exchange.
- A slot you skip on purpose **does not count** against the six cycles before
  the Tab5 gives up on a contact. Pausing can never cost you the QSO.

*Asked for by Randy N4OPI, who works his station from another room; the
countdown behaviour was caught by Gyula HA3HZ.*

**An experienced caller who skips a step is followed** (v1.8.5): if someone answers
your CQ with a **report** instead of a grid — common from operators who already know
they have you — the reply acknowledges it with `R` plus your report and waits for
`RR73`, rather than sending another bare report and losing a cycle. Reported by
Gyula HA3HZ, who saw it twice. Tapping **Send once** by hand always did the right
thing here; it was only the automatic run that was a rung behind.

**A busy pick is abandoned, not waited for** (Roy KI0ER, Gyula HA3HZ): when the station the robot picked engages a third station, the robot **moves on to a different CQ caller** instead of idling through someone else's QSO. A pounce of your own is treated the same way. No grey-list strike: busy is not unresponsive.

**A station dropped as busy is not forgotten** *(v2.1.1)*. If it answers you within 5 minutes, the QSO resumes where it stopped. If it signs off with the other station (73, RR73 or RRR) or calls CQ inside those 5 minutes, while you are idle or calling CQ, the Tab5 sends your last message to it again - once per drop. Up to four dropped stations are remembered at a time. A station dropped because it did not answer at all is not called again.

Each QSO takes **~90 seconds** (6 FT8 slots × 15 s/slot). If a station doesn't respond in 4 slots, the panadapter times out and resumes scanning CQ.

**Important:** Robot mode **transmits on the air unattended**. Never enable it unless:

- Your station is physically attended
- Your filters are tested and correct
- Your antenna/SWR is known good
- Your QMX power is set appropriately

A permanent on-screen warning appears whenever robot mode is available.

**Four things now switch it off for you**, all of them because the alternative is
transmitting when you did not expect it (Roy KI0ER):

- **It waits before its first call.** Straight after a band change or a restart
  nothing has been heard yet, so both transmit windows are unmapped and a tone
  would be chosen from no information at all. It holds, showing *"Auto-answer:
  listening before first call"*, until it has heard both windows.
- **Cancelling a transmission switches it off.** Tapping the TX indicator to stop a
  transmission disarms it, abandons the QSO **and** turns auto-answer off — so
  halting a transmission to go and check your antenna does what you expect, rather
  than the radio starting again a cycle later.
- **A band change switches it off**, whichever way you changed band — the band
  buttons, the web page, a spot, a memory recall, or the radio's own knob. Few
  stations have an automatic ATU, so the antenna is usually not tuned for the new
  band yet.
- **It is off at every startup**, however the last session ended. Unattended
  transmission is never the state the panadapter powers up in; switching it on is
  a deliberate act, once per session.

Each of these says on screen why it stood down.

### 4. FT8 Simulation Mode (Practice QSOs)

!!! info "Also labelled **Test station**"
    This is **one setting with two checkboxes**. The FT8 settings drawer calls it
    **Simulation Mode**; the WSPR settings drawer calls it **Test station
    (simulation)**, because on that page it is the WSPR transmitter it holds down.
    The web UI calls it **Simulation mode (practice)**. Tick any one of them and
    all of them move together — there is no separate WSPR simulator.

⚠️ **For practice only** — no real stations involved, radio never keys up. Since v1.3.0 the simulator needs **no QMX connected at all** — no radio, no antenna, zero RF.

Enable **FT8 Simulation Mode** in the settings drawer to practice everything: manual step-by-step Send once, Work station, CQ-runs, pileups, and Field Day exchanges. Useful for:

- Learning the full FT8 exchange sequence
- Testing your setup without risking interference
- Verifying ADIF logging works correctly
- Practicing the pileup tools on a genuine pileup

**How it works:**
- **Six phantom stations** (three US, three DX) call CQ on their own tones — every message is real FT8, synthesized to actual GFSK audio and decoded through the same receive pipeline real RF uses
- Tap a CQ to pounce (auto or fully manual — they answer either), or **Call CQ** yourself and **four phantoms answer at once**, building a real pileup
- Phantoms are **patient like real operators**: each repeats its message every cycle, up to four times, before giving up and going back to CQing; one you're working stops CQing; one you've worked stops answering your CQs (toggle sim off/on to reset)
- Their replies match **what you actually transmitted** — grid gets a report, a report gets a roger, `RR73` gets a courtesy `73`
- The **Fast pounce** toggle is honoured, so you can watch what it changes: decodes surface just before the slot boundary with it on, just after with it off
- Swiping to the Panadapter and back clears the phantom rows and pileup for a fresh session, and **turning simulation mode off also clears them** (v1.3.3) — phantom stations no longer linger in a list that is supposed to be real, where they were still tappable

!!! note "Fixed in v1.3.3"
    With **Fast pounce** turned *off* — which is the default — the phantoms never answered at all, so every practice pounce simply timed out. If you tried the simulator before v1.3.3 and concluded the phantom stations were ignoring you, that was this, not you.

**Visual indicator:** When simulation mode is active, a **10 px red border pulses around the entire screen** (breathing red frame). This is your visual reminder that you're in practice mode — if the red frame is gone, simulation is off and real stations are in play.

**The interlock is in the firmware, not just the UI.** While simulation is on, every CAT command that would key the radio is skipped and logged instead — so a QMX that happens to be connected is never keyed, regardless of what the screen is showing.

**Important:**
- The QMX is **never keyed** in simulation mode, no matter what
- QSOs are logged as real ADIF entries — deliberately, so the logging/upload paths get exercised too. When you're done, the ADIF viewer shows a **"Del N test"** button (only while practice contacts exist — they're recognized by their missing frequency): two taps deletes them all
- All other features (panadapter, web UI, settings) work normally

### 5. ARRL Field Day Mode

During [ARRL Field Day](https://www.arrl.org/field-day), tick **Field Day mode** in the Options modal and fill in the two fields beside it:

- **Class** — your number of transmitters plus the category letter, written together: `16A`, `5B`, `1D`. It is not a power rating.
- **Section** — your ARRL/RAC section, e.g. `EMA`, `WCF`, `NNJ`.

This switches the FT8 exchange from grid-and-signal-report to Field Day's class+section format, using the standard FT8 message type WSJT-X uses for FD (`WA9XYZ KA1ABC R 16A EMA`). Both pounce and CQ-run follow the convention automatically: the opening message is unchanged — FT8's CQ format has no room for class and section — and the *report-equivalent* step carries them instead, with the receiving side echoing back `R`-prefixed.

While the mode is on, **Call CQ** tags your CQ as `CQ FD <call> <grid>`, using the same modifier mechanism as `CQ POTA` or `CQ DX`, so other Field Day stations know to expect this exchange. It **replaces** any other modifier for as long as the mode is enabled — FT8 allows exactly one. The CQ preset editor reflects that: the three presets are dimmed and locked while FD mode is on, since their own modifier cannot apply, and a live preview line shows exactly what will go out.

Completed Field Day contacts log the standard ADIF contest fields — `CONTEST_ID=ARRL-FD`, your section and theirs — alongside the usual call, frequency and time, so they import cleanly into contest-logging software.

### 6. Fox/Hound (DXpedition) Mode

Big DXpeditions run FT8 in **Fox/Hound** mode, where one station (the *Fox*) works
five callers at a time from below 1000 Hz while everybody chasing it (the *Hounds*)
calls from above 1000 Hz. It is not the ordinary FT8 exchange: a hound that answers
the Fox has to **move onto the Fox's frequency** to do it, because the Fox listens
only to its own narrow slice.

Set **Fox/Hound (DXpedition)** in the Options window to one of three positions:

- **Off** — normal FT8. Nothing changes.
- **Guided** — the Tab5 tells you when it can see a Fox, and you tap it to call.
  Every transmission stays your decision. A Fox's row in the decode list is
  **cyan** and its country reads **FOX** (for example `FOX USA`), so it stays
  marked while the status line shows other things *(Dan AD8LV)*.
- **Automatic** — the Tab5 calls a Fox it recognises and runs the whole exchange.

Whichever you choose, the awkward part is handled for you: your first call goes out
**above 1000 Hz** on a clear slot, and the moment the Fox answers you with a report,
your reply is **moved down onto the Fox's own frequency** — which is the step that
makes the contact possible at all. The Fox's `RR73` ends it, and the Tab5 then
returns to its calling tone ready for the next one.

**The Tab5 does not send `73` to a Fox.** The Fox's frequency is the scarcest thing
on the band during a DXpedition and a courtesy `73` there is just clutter. The
contact is complete, and logged, on the Fox's `RR73`.

**How a Fox is recognised — and where it trusts you instead.** For anything it does
*by itself* (the Guided hint, Automatic mode, and the robot's choice of whom not
to answer), the Tab5 is strict. A station counts as a Fox only when it is below
1000 Hz, is working a **queue** of different callsigns, **and** has sent the Fox's
own two-in-one message, `K1AA RR73; K2BB <FOX> -12`, in the last 10 minutes. Only
a WSJT-X Fox sends that message, and it sends it whenever two or more hounds wait.
A busy ordinary station low in the passband no longer counts *(Dan AD8LV: on
7.074 MHz the queue test alone flagged two ordinary stations)*.

When a Fox answers you inside that two-in-one message, the Tab5 reads the part
addressed to you. Before, the message was shown as coming from a station called
`RR73;`, and the report to you was not recognised *(Dan AD8LV)*.

**A tap from you needs no such evidence.** While Fox/Hound is enabled, tapping any
station in the Fox region runs the Fox/Hound exchange, because enabling the mode is
your declaration that you are chasing a DXpedition — the same way WSJT-X's Hound
tick works. The machine is deliberately more cautious than you are.

The catch is leaving the mode on after the DXpedition has finished: a tap at an
ordinary station low in the passband would then QSY onto their frequency and skip
your `73`. So the transmit-confirmation window **tells you before you commit** —
it adds a line reading *"Fox/Hound: your R-report moves to 500 Hz, no 73 sent"* whenever
Fox/Hound rules are about to apply. If you see that on a station you did not think
was a DXpedition, set Fox/Hound back to **Off**.

Three of the Tab5's usual courtesies stand down while a Fox contact runs, and all
three would otherwise work against you:

- it **keeps calling** while the Fox is busy with other stations — a Fox is always
  busy, and waiting for a free frequency means never calling at all;
- it **does not re-send** a closing message, because the Fox never asks for one;
- it **does not grey-list** the Fox for ignoring you, which in a pileup of hundreds
  is entirely normal.

Automatic mode will not call a Fox already in your log on that band, so it works one
contact and then leaves the DXpedition alone.

!!! note "Hound only — the Tab5 cannot be a Fox"
    A Fox transmits up to five signals simultaneously. The Tab5 keys the QMX one
    tone at a time over CAT, so a multi-signal transmission is not something this
    radio can be asked for. This is a hardware limit, not a missing feature.

### 7. Message Status

The FT8 left pane shows a **status label** indicating what's happening:

| Status | Meaning |
|---|---|
| **ACTIVE** (red) | Transmitting right now |
| **ARMED** (amber) | Ready to transmit next slot |
| **QSO Complete** (green) | Exchange finished, logged to ADIF |
| **QSO Timeout** (orange) | No response after 4 slots, exchange aborted |
| *(dim white)* | Idle, no active QSO |

Tap the status label to **abort** the current QSO (only works if ARMED or ACTIVE; once COMPLETE, it's logged).

**Resume after timeout** — if a QSO times out because the partner faded, and they come back within ~5 minutes calling you, the exchange **resumes where it left off** automatically (or tap their row to resume manually) instead of restarting from scratch.

**If they never heard your final** (v1.3.4, extended in v1.16.8) — a partner who does not decode your closing `73`/`RR73` keeps sending you their report, waiting for it. The Tab5 notices: if a station just worked comes back with a report rather than `RR73`/`73`/`RRR`, the final is sent again, up to six times within five minutes, *before* anything else can start a new contact. This now tracks **up to four partners at once** rather than only the most recent one — finishing a QSO and immediately working the next caller in a pileup no longer drops the first station's re-sends. The QSO is not logged a second time. Taking over by hand no longer produces a duplicate entry either — the same callsign on the same band inside ten minutes is recognised as the same contact.

### 8. Power & SWR Readout

After each transmit burst, the status bar briefly shows:

```
Last TX: 5.2W SWRx1.25 [N=79]
```

- **5.2W** — average output power measured via QMX `PC;` CAT command
- **SWRx1.25** — SWR measured via QMX `SW;` CAT command (only valid during TX)
- **[N=79]** — number of symbols transmitted
  - FT8: always 79 symbols (~12.7 s at 160 ms/symbol)
  - FT4: always 105 symbols (~5.0 s at 48 ms/symbol)

These readings are **informational only** — the panadapter does not enforce limits. Monitor your antenna system independently.

### 9. CQ Presets

You can save up to 3 custom CQ messages:

1. Tap **Call CQ**
2. Tap **Edit Presets** (or long-press the active preset)
3. Type your message: callsign, modifier (optional), grid
4. Tap **Save**

Presets persist across power cycles.

**When you change your callsign or grid, the presets follow** *(v2.2.0)*. The old
callsign and the old 4-character grid are replaced in all three presets, also
when the grid comes from the GPS. The **Call CQ** button shows the new text at
once, also after a change made in the browser or by a config import.

Common modifiers:

- **DX** — calling DX only
- **POTA** — Parks on the Air activation
- **SOTA** — Summits on the Air activation
- *(blank)* — standard CQ

!!! tip "From v1.20.5 you do not have to set the modifier by hand"
    While an **activation is running**, your CQ carries that programme's own
    token — `CQ POTA`, `CQ SOTA`, `CQ WWFF`, `CQ IOTA`, `CQ GMA`, `CQ WCA` —
    whatever the preset says, and goes back to normal when you stop the
    session. Before this, starting an activation left the CQ unchanged, so
    nobody hunting parks knew you were in one *(Bruce N9JCV)*. Field Day mode
    has always worked this way and still outranks it: FT8 has room for exactly
    one modifier.

    ⚠ **WWBOTA goes out as a plain `CQ`.** FT8's modifier is at most four
    characters and WWBOTA is six, so it cannot be encoded. A plain CQ tells
    hunters nothing; `CQ POTA` during a bunker activation would tell them
    something untrue, so it does not do that. Fixed in **v1.23.0** — before it,
    every programme past SOTA called `CQ POTA`.

The preset editor's top-right **CQ stop** button sets the CQ auto-stop limit (see [Call CQ](#2-call-cq) above) — it cycles never / 1–5 / 10 and applies on tap, independent of Save/Cancel.

### 10. Frequency & Tone Control

Your transmit tone is chosen for you by default — the nearest clear 50 Hz slot, scanned against the stations currently decoded. You can see it, move it, and from v1.3.4 pin it.

**The TX tone button** is in the FT8 left pane, to the right of the `TXCQ` parity button, and always shows a number (1500 Hz until you change it). Tap it to open the picker.

**The waterfall** in the same pane shows where the band is busy and where your tone is. Your deep pink marker sits on your transmit tone, and your partner's light pink marker sits on theirs. See [Waterfall on the FT8 page](ft8-rx.md#5-waterfall-on-the-ft8-page).

**Both time windows, always** (asked for by Roy KI0ER). The picker's strip has **two rows, EVEN above and ODD below**, marked `E` and `O` in the same blue and orange as the slot tab. Two stations only collide if they transmit in the *same* window, and only you know which window you are about to use. So both pictures are on screen **before** you choose. Your white marker sits on your own window's row once one is locked (both rows until then), and your partner's pink sits in *their* window.

The picker **repaints every second while it is open**, so the occupancy you are choosing
against is the live picture rather than a snapshot taken when you tapped the button.
If it has just told you something in words, that message stays on screen for a few
seconds rather than being overwritten by the next repaint.

In the picker:

| Control | What it does |
|---------|--------------|
| **Occupancy strip** | The whole 200-2800 Hz window as 52 slots. **Green** free, **red** occupied, **white** you, **pink** your QSO partner |
| **Touch and drag** | Drag along the strip to pick a slot. The bar turns grey and follows your finger, the readout tracks it live, and it commits when you lift off |
| **-50 / +50** | Nudge one slot at a time |
| **Find clear slot** | Jumps to the nearest free slot, scanning outward from where you are |
| **TX Hold** | Pins the tone: every CQ and every reply goes out on it. See below |
| **Apply nnnn Hz** | Commits the tone and the hold setting |

The readout states in words whether your chosen slot is clear or occupied, and lists the nearest free slots as numbers.

**Apply whenever you like, including in the middle of a transmission.** If a burst is on the air the change is accepted and applied the moment that burst ends — the transmission in progress finishes on the old tone, because stopping it half way would send a corrupted frame, and the very next message carries your new one.

That used to be a refusal, and it mattered more than it sounds (Roy KI0ER). A burst covers about 12.6 s of a 15 s slot and you transmit every other slot, so roughly four attempts in ten landed mid-burst and were rejected — leaving the QSO running on the offset it started with. Your choice depended on your timing, which is not a choice.

Slot parity is untouched, so moving your tone mid-QSO does not disturb the exchange — your partner tracks the slot, not the frequency. Nothing in FT8 requires either station to stay on the offset it began on, only to stay in its time window. This is the same freedom WSJT-X gives you, and it is the way out from under a station that has landed on top of you.

**TX Hold** is WSJT-X's "Hold Tx Freq". With it **off** — the default — each transmission takes the nearest clear slot, and a CQ that gets clashed relocates itself on the next cycle. With it **on**, the tone you picked is the tone used for everything, a clash is reported but never acted on, and nothing moves you off the slot you chose. The line under the checkbox says which of the two you are getting. Both the tone and the hold setting survive a power cycle.

!!! note "The strip shows decoded stations, not raw spectrum"
    A station too weak to decode will not appear as occupied, and an all-grey strip means nothing has been heard yet rather than "the band is clear".

!!! note "Occupancy is per time window"
    Two stations only collide if they transmit in the *same* slot, so a tone busy in the odd window may be completely free for you in the even one. The strip accounts for this whenever your own transmit window is known — that is, once a reply or a CQ is armed, since a reply inherits the opposite of your partner's slot and a CQ carries your `TXCQ EVEN`/`ODD` choice. With `TXCQ ANY` and nothing armed there is nothing to work from, so both windows are shown combined. When the window *is* known, the free-slot line names it.

### Waiting for a busy station

On a crowded band several stations answer the same CQ and the caller works one of them. If that is not you, the Tab5 does not keep calling over their exchange. When the last decoded message from your target is addressed to somebody else, the Tab5 drops the pounce at once, disarms, and goes idle. The status line shows `<call> busy with <other> - moving on`. Earlier versions held and waited instead; that was changed because a hold could take minutes *(Gyula HA3HZ)*.

**The station is remembered for 5 minutes.** Up to four dropped stations are kept at a time; the oldest is given up first. While the Tab5 is idle or calling CQ:

- if the station answers **you**, the QSO continues where it stopped;
- if the station sends `73`, `RR73` or `RRR` to the other station, calls CQ, or starts working a **different** station, the Tab5 **transmits** your last message to it again, once per drop. The last one matters because a sign-off is often not decoded: the DX sends `RR73` once *(Dan AD8LV)*.

!!! warning "The Tab5 can transmit up to 5 minutes after your last tap"
    A remembered station is called again without a new tap from you. In the
    browser, the FT8 page lists remembered stations under the override row as
    `Will call again if free: TO9W 4:10 ✕`; click a station to cancel its
    re-call. On the Tab5, the left pane shows **Re-call if free - tap to
    cancel** with each station and its time left, in the place of the
    Again / RR73 / 73 / Pause row. A tap cancels all of them. **Cancel** also
    clears every pending re-call (v2.2.1).

**Keep calling while the station is busy** (Options, off by default). With it on,
your own pounce does not stop when the station works somebody else: it keeps
calling every cycle, as WSJT-X does while Enable TX is on, until the normal
timeout. In a pile-up that is how a weak station gets through, because the DX
picks from whoever is calling when the last QSO ends. Auto-answer and Auto-work
pileup always move on, because they chose the station from a list *(Dan AD8LV)*.

If you tap the same station again inside the 5 minutes, the exchange continues from where it stopped instead of starting from your grid. With Fox/Hound enabled, if the station's Fox/Hound status has changed since the drop, the exchange starts afresh.

This also protects the grey-list. Being busy is not counted as a failed attempt, so a popular station is not skipped by the robot and Auto-work-pileup only because it was busy.

To tune to a different frequency while CQ is running:

1. Tap the **Freq** label on the top bar
2. Enter a new frequency
3. The CQ continues on the new frequency next slot

### Band hopping (FT8 and FT4) *(v2.2.0)*

The Tab5 can move between bands by itself: it listens, or calls CQ, on one band
for a set time and then moves to the next band you ticked. It is the same idea as
WSPR band hopping, and it uses the same band picker.

**Switch it on:**

1. Open the FT8 or FT4 page. The control is not shown on the JS8 page, because
   JS8 does not hop.
2. Open the settings drawer and find **Band hopping (FT8/FT4)** in the FT8 group.
3. Tap **Choose bands...** and tick **two or more** bands. Ticking a second band
   turns hopping on; leaving one band ticked switches it off. Only the bands your
   radio has are offered.
4. On the right side of the picker, set **Stay on each band** (1, 2, 4, 6, 10, 15
   or 30 minutes; default 2). The hop is on a UTC multiple of this time, so two
   Tab5s with the same setting change band together.
5. Set the **CQ period** for a CQ run while hopping:
    - **ANY** — the TXCQ button on the FT8 page decides, for the whole stay.
    - **EVEN, then ODD** — the first half of each stay calls in the even slots,
      the second half in the odd slots.

The same three settings are in the web page under **Settings → FT8 filters**:
**FT8/FT4 band hopping** (a list such as `20,40,15`), **Hop: stay on each band**
and **Hop: CQ EVEN in the 1st half of each stay, ODD in the 2nd**.

**Hold band and Next band.** While hopping is on, two buttons appear on the FT8 page and on the web page. **Hold band** keeps the current band: no hop happens and transmission carries on there. While held the button reads **Resume**. **Next band** hops at the next slot, and it waits for a running QSO like any hop. The web API is `{"action":"hop","page":"ft8","op":"hold"}` with `op` set to `hold`, `resume` or `next`. The buttons key nothing by themselves. Asked for by Mark N8MH. They are not shown when hopping is off.

**What you see.** The Preset button shows the band and frequency, and the line
under it counts down to the next hop: `Hop: next 40m in 1:23`, or during a CQ run
`Next 40m in 1:23, CQ EVEN`. When a hop has to wait, the line turns amber and says
why, for example `Hop paused: QSO in progress`.

**What it does:**

- The hop happens in the short gap just before a slot starts, so no slot is lost.
- **CQ, auto-answer and auto-work go with it.** The Tab5 therefore **transmits on
  every ticked band**. The band guard checks every band before each transmission,
  the same as without hopping.
- **A QSO finishes before a hop.** A hop also waits while a reply is armed, while
  the Tab5 waits for a 73, while Hound mode is on, and while the radio is busy.
- Before it transmits on the new band, the Tab5 waits for the radio to confirm
  the new frequency. If the radio has not confirmed it within 1 second, that one
  transmission is skipped.
- The decode list keeps the stations heard on the previous band, under a line
  such as `20m - before the hop - 14:32 UTC`, in darker grey. Tapping one of them
  does not start a QSO; it shows `Heard on 20m - not on this band`.
- Spots sent to PSK Reporter carry the band each station was actually heard on.
- Hopping does not change your saved FT8 frequency. When you switch hopping off,
  the radio stays where the last hop put it.
- FT4 has no 160 m or 60 m frequency, so FT4 skips those two bands.

!!! warning "You need an antenna for every ticked band"
    With CQ or auto-answer running, the Tab5 keys the radio on each band in the
    list. Tick only bands your antenna takes.

    Tested so far: hops and transmissions on two bands into a dummy load. A
    complete QSO on the air while hopping has not been seen yet.

### 11. ADIF Logging

Every completed QSO is **automatically logged to ADIF** on the Tab5's internal storage:

- **Callsign**, grid, report (SNR), time (UTC)
- **Frequency**, mode (`FT8`)
- **Duration** (QSO start to finish)
- **Operator** (your callsign)

Download the log via the web UI (**QSO Logs** menu -> **ADIF download ↓**) or Settings -> ADIF Log.

### 12. Upload to QRZ, eQSL, LoTW & Cloudlog

Via the web UI:

1. Open the **QSO Logs** menu in the bottom bar and click **QRZ upload ↑**, **eQSL upload ↑**, **LoTW setup** (reads **LoTW ↑** once configured), or **Cloudlog upload ↑**
2. Enter your API key (QRZ), username/password (eQSL), the guided certificate setup (LoTW), or your server address and API key (Cloudlog) when first prompted — credentials are saved for future sessions
3. Click again to upload

See [Web UI -> LoTW Upload](web-ui.md#lotw-upload) for the LoTW certificate setup details.

#### Cloudlog and Wavelog

Cloudlog and Wavelog are the only logbooks here that you host yourself, so you supply
the address as well as the API key. Both use the same interface, so either works.

You are asked for three things: the server address, your API key, and the station
profile ID (the number in the Cloudlog URL — leave it as `1` if you only have one).

**Plain `http://` is allowed, but only to a server on the same network as the Tab5**,
and only to a numeric address such as `http://192.168.1.20`. That covers the usual
case of a Cloudlog running on a machine at home with no certificate. Anything else
needs `https://`.

Two things follow from that, both deliberate:

- The check is made **every time you upload**, not once when you save the address. So
  if you set it up at home and then operate from a park, the upload refuses rather
  than sending your API key across a network you do not control. Upload when you get
  home and it goes through.
- For plain `http://` the address must be numeric, not a name. A name has to be looked
  up, and what answers the lookup away from home need not be your server. Use `https://`
  if you want to use a hostname.

If your server is on your own network this is the only upload that needs no internet
connection at all, which suits POTA and SOTA better than the other three. Contacts are
sent in batches, and Cloudlog does its own duplicate checking, so uploading again after
a failure is harmless.

Logs are batched — each upload session records which QSOs have been sent, so re-running skips already-submitted entries.

Uploads work **while FT8 or FT4 is actively running** — the panadapter briefly steps the FFT and SD-archive activity aside for the duration of the HTTPS transfer, then resumes automatically. You typically miss one FT8 slot and won't notice. A progress result is shown once the upload completes.

### 13. Troubleshooting

**"QMX not responding to TX command"**

- Check USB cable (must be data cable, not charge-only)
- Verify QMX is in the correct mode (USB/LSB/CW/DiGi, not AM)
- Try a manual `TX;` command via the web UI's CAT tab

**"⚠ FREQ BUSY warning, but no other station is there"**

- The clash detector reserves a ±50 Hz guard band around each decoded station, so it flags a neighbour that is close rather than exactly on you
- It counts only stations **in your own transmit window** (it used to count both windows, so it could warn about a station that could never collide with you; Roy KI0ER caught it)
- The warning names the frequency. Tap **TX nnnn Hz** and either **Find clear slot** or drag to a green slot on the occupancy strip
- Remember the strip only knows about stations it has *decoded* — a very weak one will not show

**"QSO timeout — no response"**

- The called station didn't hear you (too weak, bad timing, etc.)
- Try a different station, or switch to manual mode and check levels first
- See [Troubleshooting](../reference/troubleshooting.md) for more

---

**Next:** Set up [Time Sync](time-sync.md) for accurate FT8 timing, or explore the [Web UI](web-ui.md).
