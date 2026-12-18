# JS8

**JS8 Normal runs on the Tab5 itself** — the decoder, the error correction and the transmitter, with no PC in the loop. JS8 is a keyboard mode built on FT8's modulation: it carries free text rather than the fixed exchange FT8 uses, so stations hold short conversations with each other.

JS8 arrived in v1.17.0. What is proven and what is not is spelled out in [section 7](#7-what-is-proven-and-what-is-not). Read that before relying on it.

### 1. Selecting JS8

Swipe → from the left edge to open the **page picker** and tap the **JS8** tile. The page opens in JS8. You can also change between FT8, FT4 and JS8 with the **Preset** dropdown in the left pane.

**All four JS8 speeds are selectable from v1.19.0** — Slow, Normal, Fast and Turbo — from the **JS8 speed** row in the settings drawer, and from the JS8 tab in the browser. Normal is the default and the one to use: 15-second slots, the same slot length as FT8.

On the Tab5 you can also **tap the big MODE label** in the left pane while JS8 is selected, and pick the speed there. That is where to look if JS8 suddenly decodes nothing.

⚠ **The speed is not a quality setting.** Each one is a different physical layer — slot length, symbol rate and tone spacing all change — so a station on Turbo cannot hear a station on Normal at all, and almost everybody runs Normal. The setting is remembered across a reboot and a power cycle, so if you leave it on Fast, Turbo or Slow, JS8 will stay silent until you put it back. The MODE label always names the speed in force — **JS8 NORM**, **JS8 FAST**, **JS8 TURBO** or **JS8 SLOW** — so you can confirm it is right, not only notice when it is wrong. Tap that label to change it. FT8 and FT4 are unaffected either way.

⚠ **Only Normal is proven on air.** The other three are built and they transmit, but no contact has been made on any of them, and the Tab5 has not decoded another station using one. Treat them as untested. Turbo was long thought to be out of reach over the control link; a measurement in v1.19.0 showed the tone command takes about 250 microseconds, so the Tab5's own side of it is comfortably fast enough. **What has not been measured is the radio's side** — whether the QMX can retune that quickly in practice. Until somebody completes a contact, that is an open question and not a promise.

⚠ **JS8 and FT4 share two of their calling frequencies.** If you were expecting FT4 activity on a frequency and see JS8 instead, that is why — the modes overlap on the band plan, not a fault.

### 2. The three-pane JS8 panel

**From v1.23.0 you no longer switch between views.** With JS8 selected the
right pane shows all three at once, top to bottom *(Ryan KK6DZB)*:

- **Stations** — who is on the band. Each station that has identified itself,
  with its grid and how long ago it was heard. Five rows.
- **Conversation** — what has been said, newest first, with four columns:
  **AGE**, **Hz**, **CALL** and **MESSAGE**. Ten rows.
- **The type box** — write your message here and send it. This replaces the
  free-text modal as the place you compose; the modal is still there as the
  fallback when you have no physical keyboard.

Rows are tappable in both lists. The browser shows the same three panes, so you
can watch a conversation from a laptop while the Tab5 sits with the radio.

**The FT8 roster does not filter the Stations list (v2.3.0).** In JS8 the
Stations list, on the Tab5 and in the browser, ignores *Show only CQ callers*,
*RR73 counts as CQ*, *Only wanted entities*, *Also new calls*, *LoTW users only*
and the *Chase States/provinces* buttons. JS8 stations seldom send `CQ`, and
those filters were made for FT8 hunting, so with them on the list was nearly
empty. The COUNTRY colours and *Hide worked-before* still apply. See
[Roster](ft8-rx.md#roster-v230).

The **Stations** and **Conversation** tabs are gone — there is nothing left to
switch between. **Flush** stays, because it is an action rather than a view: it
empties the conversation list and does not touch your log.

!!! note "The layout does not move"
    With a physical keyboard — the snap-on or a BLE one — you type into the box
    in place. Without one, tapping it opens the modal composer, which brings up
    the on-screen keyboard and clears it again when you are done. The three
    panes are sized for the keyboard being **down** and never resize, because a
    panel that reflows under you is worse than one that does not.

### 3. What the decoder reads

Three kinds of JS8 traffic arrive:

- **Directed messages** — a message aimed at a particular station, shown with the sender's callsign.
- **Heartbeats** — the periodic `HB <call> <grid>` that JS8 stations send to say they are listening.
- **Free text** — a plain message, which JS8 splits across as many 15-second slots as it needs. The Tab5 joins the pieces back together and shows the message once it is whole, with a partial line while the rest is still arriving.

A free-text frame carries **no callsign of its own** — that is how JS8 works, not a limitation here. The Tab5 names a free-text message after a station that identified itself on the same audio frequency, and if two stations are close enough together to be equally plausible it shows the **frequency instead of a name**. A wrong callsign on somebody's message is worse than no callsign, so it declines to guess.

### 4. Before you transmit: the TX tone

Rick W5NR, 2026-10-29: *"I'm receiving just fine but I have not figured out the
transmit side ... how should I setup the TX tone before I go into transmit?"*

**You do not have to set it.** The tone is chosen for you — the nearest clear
slot, scanned against the stations currently decoded — and when you answer a
station by tapping its row, the reply goes out on a tone picked the same way.
The usual answer to "what should I set it to" is: nothing, start transmitting.

To see it or move it, the **TX tone button** is in the left pane and always
shows a number (1500 Hz until you change it). Tap it for the picker, which
shows which slots are busy, and **Apply** commits. **TX Hold** pins the tone so
every transmission uses it instead of taking the nearest clear slot. Both
survive a power cycle.

The control is shared with FT8 and behaves identically there, so the full
description lives in one place: see **Frequency & Tone Control** in
[FT8 transmit](ft8-tx.md).

⚠ **Check the speed first.** A station on a different JS8 speed cannot hear you
at all, and almost everybody runs Normal — see section 1.

### 5. Sending free text

**On the Tab5:** type into the **type box** at the bottom of the right pane and
tap **Send**. From v1.23.0 that box replaces the old **Free text** button under
Call CQ, which is gone. With no physical keyboard, tapping the box opens the
modal composer instead, so the on-screen keyboard does not cover the field you
are typing into.

Either way, you are told how many frames the message takes and how many seconds
it holds the frequency *before* anything is keyed, along with the text exactly
as it will go out. **Stop TX** aborts a run that is already going out, and
stays reachable while transmitting.

**In the browser:** the same composer sits under the conversation pane on the FT8/JS8 page, with the same plan line and the same Send and Stop.

The text is upper-cased, runs of spaces are collapsed and anything JS8 cannot carry is dropped. That is the encoder's own rule, and what the plan line shows you is the encoder's answer rather than a second copy of the rule — so what you read is what goes on the air.

⚠ **A long message is a long transmission.** One frame goes out per 15-second slot, so a twelve-frame message holds the frequency for three minutes. Read the plan line before you send.

The same three actions are scriptable, which is how the feature worked before the composer existed:

```
POST /api/cmd   {"action": "js8_text", "text": "HELLO FROM THE PANADAPTER"}
```

- `{"action": "js8_text_plan", "text": "..."}` reports the frame count and the seconds **without transmitting**.
- `{"action": "js8_text_cancel"}` stops a run that is already going out.

Progress is in `/api/status` under `ft8.ftx_sent` and `ft8.ftx_total`.

### 6. Calling CQ

The **Call CQ** control works in JS8 as it does in FT8, and sends `CQ <your call> <your grid>`.

Your grid goes on the air as **four characters**, always. If you have entered a six-character grid it is truncated for transmission — a six-character grid in a JS8 CQ is read by other stations as a callsign, which makes the call unintelligible.

### 7. What is proven, and what is not

Stated plainly:

**Proven on air:**

- Receiving. Real stations decoded off air, including other people's free text arriving intact.
- Sending free text. A real JS8Call at the other end reassembled a three-frame message and displayed it complete, with the end-of-message marker it draws for a finished transmission.
- Calling CQ. A CQ from the Tab5 was decoded by a second station.
- **Compound callsigns.** `G0ABC/P`, `W1ABC/4` and special-event calls used to be discarded without trace — the frame that carries them needs a different codec, and before v1.18.0 the Tab5 refused that frame rather than risk putting somebody else's callsign on your screen. `SV2BBO/A` was decoded twice on 20 m and appeared in the station list under its full callsign, slash and all.

**Not proven:**

- **A full automatic two-way JS8 QSO has not been completed** — meaning no complete exchange has been watched from both ends. ⚠ Do not read that as "the automatic exchange is not implemented". **It is, and it has been since v1.17.0**: with automatic replies switched on your Tab5 answers JS8 callers with a signal report by itself. Gyula HA3HZ found four stations answered unattended in his own log after I had told him it was not possible. The automatic-reply setting is where you turn it off.
- **The Slow, Fast and Turbo speeds** (section 1). Built, selectable and they transmit; no contact made on any of them, and nothing decoded from another station using one.
- The fix that stops a message being shown under the wrong callsign (section 3) was built from a real on-air case but has **not** itself been re-tested on air — reproducing it needs a third station on a nearby frequency, which is not something that can be arranged to order.

### 8. Signal reports

JS8 signal reports come from the same measurement as FT8's and are calibrated against **`jt9`**, the reference decoder from the WSJT-X family, using 154 paired decodes of the same recordings. A report here should be within a decibel or two of what WSJT-X or JS8Call would say about the same signal.

**If somebody asks you for one** — from v1.20.2. JS8 has an explicit command
for it, `SNR?`, and a station sending it to you by name used to get silence
back. The selection chip now reads **? THEIRCALL** on the Tab5, and the
browser says *"THEIRCALL asks for a report"*, for ten minutes after the
request. Pressing **SNR** with nothing else selected answers whoever asked.

⛔ **It does not answer by itself**, and that is deliberate: an automatic
reply is the radio transmitting with nobody deciding to. If you have already
tapped a station, that selection wins - a request from somebody else cannot
redirect your report as the button goes down. A request addressed to
`@ALLCALL` or another group is ignored, because it is not a question to
you.
