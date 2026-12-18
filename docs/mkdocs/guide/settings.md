# Settings & Configuration

Swipe in from the right edge to open the settings drawer. All settings are saved automatically.

The top two buttons are not settings but the two ways into help: **User Manual**, which
opens this guide at the chapter for the screen you came from, and **Need guidance?**,
which lists symptoms and questions in plain words. See [Getting Help](../getting-help.md).

## Basic and Advanced

The drawer is grouped under headings — **Station**, **Device**, **Radio**, **Network**,
**Display**, **FT8**, **WSPR** and **Spectrum** — and the button beside the **Settings**
title chooses how much of it you see. It reads **BASIC** or **ADVANCED**; tapping it
swaps between them. (It said EXPERT until v1.10.0, which described the reader rather
than the contents.)

Advanced holds everything. Basic holds the sections an operating session actually
reaches — Activation, QMX volume, RF gain, SWR protection, Antenna Tune, WiFi setup,
Display brightness, and the FT8 group's distance and reporting options, plus the four
WSPR sections when you are on the WSPR page. That is what Basic is *for*: it is the
operating set, not a beginner mode. Nothing is lost in Basic; it is only hidden.

**Which sections appear in which view is yours to set** (v1.10.0). In the web UI, open
**Settings** and click **Tab5 config** next to Save: every section in the Tab5's drawer
is listed in drawer order with a **Basic** and an **Advanced** tick. A section can be in
both, in one, or in neither — neither being a legitimate answer meaning you never want
to see it. It is deliberately edited from the browser rather than from the Tab5, so it
stays out of the way of anyone who just wants to operate.

A firmware update that adds a new setting **shows** it rather than hiding it behind a
layout you saved before it existed — the device records which sections were known when
you saved, so anything newer than that takes the shipped default instead of reading as
"unticked".

This layout is stored on the device and is deliberately **not** part of a config backup:
it is a preference about the menu, not a station or radio setting.

## Radio

These reach the QMX itself over the CAT link.

**QMX volume** — the radio's own AF gain, in decibels, the same number the QMX shows on
its LCD when you click its volume knob. Read back from the radio when you open the
drawer, so it agrees with the rig even if you last changed it there.

**CW monitor level** — the radio's CW sidetone volume, and whether it is held
independently of the volume above. Shown in Panadapter and CW modes only.

The QMX leaves the factory with its sidetone set **Relative**, which means the main
volume control moves the received audio *and* your keying monitor together. If you
want the receive audio down and your own monitor up — for headphones on the radio and
earbuds on the Tab5, say — tick **Independent of QMX volume** and then set the level.

Both values live in the radio's own configuration memory, not on the Tab5, and the row
reads them back from the radio. The level is sent once when you let go of the slider,
not while you drag it: applying it makes the radio reload its configuration, which
blanks the spectrum for about half a second. If your firmware does not report the
setting over CAT the row says so and points you at the radio's **CW > Sidetone volume**
menu instead of offering a slider with an invented scale.

**Semi QSK** *(v1.24.2)* — the radio's CW break-in behaviour: how long the
receiver stays muted after you stop keying, before it switches back to
listening. Shown in Panadapter and CW modes only, directly under CW monitor
level.

The dropdown offers six modes, read from and written straight to the radio's
own configuration memory (nothing is stored on the Tab5):

| Mode | What it does |
|---|---|
| **OFF** | Full QSK: receive comes back as soon as each element's RF envelope has shaped down. You hear the band between every dit and dah — your own sidetone mixed in with whatever else is on frequency. |
| **Auto** | The radio picks a sensible delay on its own. |
| **Contest** | A longer, fixed delay, matched to the inter-word spacing contest logging software expects. |
| **Custom dits** | You set the delay as a number of whole dit lengths (below). |
| **Custom decidits** | You set the delay in tenths of a dit length — a value of 75 means 7.5 dit lengths. Finer resolution than whole dits. |
| **Custom ms** | You set the delay directly in milliseconds, independent of keying speed. |

Picking **Semi QSK** (any mode other than OFF) keeps the receiver muted for
the whole transmission rather than chattering open and shut between
elements — the point of the feature: a relay or amplifier behind the radio
switches once per transmission instead of once per dit, and you are not
distracted by band noise between your own dits and dahs.

**Delay**, the slider underneath, sets the **Custom Semi QSK** value used by
the three Custom modes — 0 to 999, in whatever unit the mode above says
(dits, tenths of a dit, or milliseconds). It is stored and shown regardless
of which mode is selected, but only read by the radio for a Custom one; the
note under the slider says so.

Because dits and decidits scale with your keyer speed, the actual mute time
they produce changes if you change WPM. **Custom ms** is the only one of the
three that stays fixed across a speed change.

⚠ **There is no front-panel number for this in the QMX's own Semi QSK menu
display** — the radio just shows the mode name. If you want to know the
delay a Custom mode is actually using in milliseconds, read it from this row
rather than the radio's own screen.

**QMX RF gain** — the per-band RF gain from the radio's Band Configuration, 0–99 dB
(the QMX default is 54). ⚠ **Measured 2026-10-27: changing it does not move the
spectrum or the audio** — 54 dB out shifted the noise floor 0.06 dB. The radio
accepts the value and reads it back, but it does not reach the I/Q stream the Tab5
receives, and everything the Tab5 shows or plays comes from that stream. Stan KC7XE
(QRP Labs) confirmed the mechanism on 2026-10-28: I/Q mode carries the raw 48 kHz
PCM1804 samples, taken before the radio's own DSP. **The control still works on the
QMX's own headphones and speaker**, which is why it is kept and labelled that way
rather than removed. See
[Audio Features](audio.md#4-know-which-volume-control-does-what). Because it is **per band**, the Tab5 reads it from the radio
rather than remembering a number that would belong to whichever band you were on last;
it shows "reading…" until the radio answers, and **"radio not connected"** if the radio
is not there at all. Until v1.8.3 it could stick on "reading…" for a whole session:
the value was only ever repainted when you *next* opened the drawer, so a single
unanswered query left it stuck (reported by Samuel W7STF). It now fills itself in as
soon as the radio replies. It writes when you let go of the slider, not
while you drag, because this is stored configuration rather than a session setting.
Changing it moves the noise floor, so the flat-spectrum reference is re-learned.

**Show decoded CW** — the line along the bottom of the panadapter carrying the Morse the radio is decoding, in CW/CW-R. On by default. The QMX does the decoding itself, so switching this off frees no processing — only the screen space; see the Decoded CW section of the [Panadapter](panadapter.md) guide for what the line shows and how the noise is filtered. The same setting is in the browser under **Radio & display**.

**CW profiles** — a CW centre frequency together with the filter widths to offer
with it, so a setup you use often is one tap rather than two menus on the radio
(suggested by Uwe DL8UG: *"setting this on the QMX is always a bit of a chore,
and half the time you do not have the right values in your head anyway"*).

There are four slots. Edit them in the **browser's Settings window**, under
**CW profiles**: a name, a centre frequency, and a tick for each width you want
the bandwidth list to offer. Apply one from the button beside it, or from
**CW profiles** in the Tab5's settings drawer, where the four slots appear as
four buttons.

- The centre must be **500–950 Hz in steps of 25**, which is what the radio
  accepts. Anything else is corrected as you leave the box, so what you see is
  what will be stored.
- Names are cut to nine characters — that is what fits on the Tab5's buttons.
- Leave the centre empty to clear a slot.

!!! warning "Applying a profile changes your radio's stored configuration"

    It writes the CW centre and all eight filter rows, then asks the radio to
    reload — which takes about a second, and briefly interrupts reception. It is
    a deliberate, once-a-session action rather than something to tap while
    operating. Every write is read back and retried, and the bandwidth list is
    re-read from the radio afterwards, so what the Tab5 offers is what the radio
    really has.

    Note that setting the CW centre also moves the radio's CW offset and
    sidetone with it, which is the QMX's own behaviour and not something the
    panadapter chooses.

**CW transmit offset** — transmit a little away from the station you are listening to,
so a QRP call is not buried in the pile of everyone zero-beating the DX (suggested by
Roy KI0ER). The centre of the slider is off, and the sign chooses whether you transmit
above or below.

**Keep it small: around 100 Hz or less is typical, and the slider stops at ±300.** The
point is to land inside the other station's filter, not outside it — most CW operators
run a 500 Hz filter or narrower, 200 Hz is not unusual, and the passband is not equally
usable right to its edge: the tone gets muddy and a QRP signal has least energy exactly
where the filter is already attenuating (Michael KZ4LY). Roy KI0ER uses +60 Hz on his own
rig. Earlier versions of this page suggested 400–600 Hz, which is outside many operators'
filters altogether.

!!! note "Your QMX may keep showing two frequencies afterwards"

    The offset works by putting the radio in split — receive on VFO A, transmit on
    VFO B. When you switch the offset off, the panadapter returns VFO B to VFO A and
    drops split, and it confirms both by reading the radio back.

    The QMX's own LCD may nevertheless keep showing a second frequency until you
    change band or power-cycle it. That is a display artifact: nothing repaints the
    second row of the LCD when the VFO mode returns to A over CAT (confirmed by
    Stan KC7XE, and known on the QRP Labs list). **You are not transmitting off
    frequency** — VFO B equals VFO A and split is off.

    Do not use the `MU;` command to tidy it up. It does clear the display, but it
    also silently drops the radio's I/Q mode, and the panadapter's spectrum goes
    flat while the radio keeps streaming audio as though nothing had happened.

The QMX has no XIT, so this is done with **split**: you receive on VFO A and transmit on
VFO B, which the Tab5 holds at your receive frequency plus the offset. Set it once and it
follows you — a tap on the panadapter, a spot, a memory recall, a band change, the web
page, and the radio's own tuning knob. It applies in **CW and CW-R only**, and leaving CW
clears it. If you are running your own split, the Tab5 leaves it alone.

**Let me use the QMX menus** — hands the radio back. The QMX's own menu, and its Band
Configuration terminal application, talk over the same USB serial port the Tab5 polls
several times a second, so the two fight over it. Tap this before using the radio's own
menus: the Tab5 stops sending anything, the spectrum freezes, and a blue bar across the
top says so and gives the radio back when you tap it. Resuming re-checks IQ mode, which a
trip through the radio's menu can switch off.

While the radio is released the Tab5 will not transmit — an armed FT8 burst and Antenna
Tune are both refused rather than keying a radio you are holding.

**Radio menus** — the QMX's own menu system on the Tab5's screen, so you do not have to
reach the radio at all. Unlike the button above it, this does **not** stop the panadapter:
it uses the radio's *second* USB serial port, so CAT keeps running while you are in the
menus. You have to switch that port on once, on the radio — System config -> GPS & Ser.
ports -> USB serial ports -> 2. For a QMX+ with no control panel this is the only way into
its menus. See [Radio Menus](radio-menus.md).

## Operator Info

**Callsign** — Your amateur radio callsign (required for FT8/FT4 logging).

**Grid Square** — Your Maidenhead grid square (e.g., JO45; required for FT8/FT4 exchanges).

## WiFi

Tap **WiFi setup** in the settings drawer to open the WiFi window.

**WiFi On/Off** — the WiFi icon button in the WiFi window (shown with a diagonal red slash when off). Toggling it takes effect immediately — off disconnects and stays off; on reconnects right away. Turning WiFi off is useful for field operation (no WiFi overhead, extended battery life).

**SSID** — Your WiFi network name. Tap **Scan** to list nearby networks and pick one (as of v1.3.6 this also works when your stored network is out of range — hotels, POTA sites — where it previously always reported "No networks found").

**Password** — Your WiFi password (pre-filled with your saved password; tap the eye icon to show/hide it). Tap **Save** to store it and connect.

Once connected, the settings show your **IP address** — use this to access the web UI from a browser.

**Static IP address / Subnet mask / Gateway / DNS server** — set in the web UI's Settings
window under **WiFi** (there is no Tab5 equivalent for typing them — four addresses on
glass is no kindness). **Leave the address empty for DHCP**, which is what every unit does
by default, so nothing changes unless you fill it in. It takes effect the next time the
Tab5 connects.

**Leave the mask, gateway and DNS blank unless you have a reason not to.** They are filled
in from the address the Tab5 currently holds, so on an ordinary network you only have to
type the address itself — and on anything that is not a plain 255.255.255.0 network, that
is also the part most easily got wrong by hand.

**An address on the wrong network is refused.** The Tab5 compares what you type against the
network it is on and will not accept an address that would put it somewhere else, telling
you both. If you are deliberately setting a unit up for a different network, confirm when
it asks and it will be stored as typed.

**Use DHCP** — a button in the Tab5's settings drawer, under **WiFi setup**. It appears
only when a static address is configured. One tap arms it, a second clears the address and
restarts on DHCP. This is the way back if a static address ever leaves the web page
unreachable, and it needs nothing but the Tab5 itself. The bottom bar always shows the
address the unit actually has.

## Time Sync

**SNTP Server** — NTP pool (usually `pool.ntp.org`). Change only if you have a local NTP server.

**Setting the time by hand** — there is no control for this in the drawer, despite what
earlier versions of this guide said. The clock is set from the FT8 screen: **Options ->
Sync Time**. See [Setting the time by hand](time-sync.md#5-setting-the-time-by-hand),
which also covers setting the seconds — the part that matters with no WiFi and no GPS.

**FT8-Derived Sync** — Estimates the UTC offset from decoded FT8 signal timing. **Offline fallback only**: it is automatically ignored while SNTP or GPS is available (those are authoritative), and only nudges the clock when you're off-grid with no better source. See [Time Sync](../guide/time-sync.md).

**QMX GPS** — Detected **automatically**, no setting to toggle. If your QMX (typically a QMX+) is GPS-disciplined, the Tab5 recognises it at connect by comparing the QMX's own second-tick against SNTP, and then phase-locks to the GPS second boundary (~10 ms) as an offline time source. On a non-GPS QMX nothing happens. The bottom-bar clock shows **UTC(GPS)** when a GPS-disciplined QMX is the active source. A clock the Tab5 has itself pushed into the radio is never accepted as evidence of GPS — see [Time Sync](../guide/time-sync.md#4-qmx-gps-time-sync-auto-detected).

**Unit GPS (PORT.A)** — not set here. Choose it under **Device -> [Port mode](#port-mode-porta)**, since the first question is what is plugged into the connector. When it is on, it beats the QMX's GPS and SNTP while it has a fresh lock, and it is the only offline source that also gives the date. See [Unit GPS Time Source](time-sync.md#unit-gps-time-source-porta).

## Display

**Flip 180°** — Invert the display for upside-down mounting or cable routing.

**QMX volume** — The radio's own AF gain, **in decibels: the same number the QMX shows on its own LCD**, not a percentage. Available in both Panadapter and FT8 modes. It reads the radio back each time you open the drawer, so if you turn the volume with the rig's own knob the slider follows instead of disagreeing with it. This exists mainly for QMX+ builds with no control panel, where there is no volume knob at all (Randy N4OPI's request). Nothing is sent to the radio until you move the slider, so switching on can never change your volume unexpectedly.

The slider runs 0–50 dB rather than the QMX's full 0–199 dB protocol range, so the useful part of the travel is not crammed into a couple of centimetres. 50 dB is Randy N4OPI's figure from a real radio with the antenna connected — an earlier "not loud enough" reading turned out to have been taken with the antenna off, where the missing loudness was band noise, not gain. If you turn the radio past 50 dB with its own knob the slider knob sits at the end of its travel, but the number still shows the radio's true dB — it has to agree with the LCD.

Two things worth knowing, both from Randy N4OPI's side-by-side check against a real QMX (the numbers do read identically): the QMX only shows the figure on its own LCD when you give its knob a click, and the Tab5 slider reads the radio when the drawer *opens* — so if you turn the rig's knob while the drawer is on screen, the slider catches up the next time you open it rather than tracking live.

**Display sleep** — Dropdown (Off / 1 / 2 / 5 / 10 / 30 min). After the chosen idle time the backlight turns off; FT8, the radio link, and the web UI keep running. Tap the screen to wake — the wake tap is swallowed, so it can't tune or press anything. A **two-finger double-tap** blanks the display immediately.

**Brightness** — Screen brightness (0–100%).

**Frequency format** — How a frequency is punctuated, everywhere it is shown: the readout in the top bar, the FT8/FT4
preset button and its band lists, the WSPR band picker, the frequency keypad and the scale under the spectrum.

The default, `14.074.000`, is what the Tab5 has always shown and what the QMX shows on its own LCD. It is not a
national convention — Icom, Yaesu and Kenwood group a frequency the same way, using the periods as visual anchors
between MHz, kHz and Hz rather than as a decimal point. Matching the radio sitting next to the Tab5 is why it is the
default.

The alternative, `14,074,000`, is US written grammar: a comma every three digits *(Don N2VGU, who reads and writes
frequencies that way and whose instruments offer the choice)*. It changes as soon as you pick it — there is nothing
to restart.

**Spectrum Mode** — 
- **Normal** — absolute dBm scale
- **Flat** — relative to per-bin noise floor (signals pop above baseline)

## Port mode (PORT.A)

**Advanced -> Device.** One connector, two possible owners, so there is one setting with two values:

- **Relay (default)** — the remote power-cycle relay drives GPIO53/54, exactly as it always has. A board that has never seen this setting is on **Relay**, so nothing changes when you update.
- **Unit GPS v1.1** — the M5Stack Unit GPS owns those pins as a UART instead, and disciplines the clock from the satellite: time **and the full date**, with no internet. See [Unit GPS Time Source](time-sync.md#unit-gps-time-source-porta).

Switching is live — the pins are handed straight over, and a toast confirms which side has PORT.A. It is refused while a relay pulse or power cycle is running (finish it first), and refused if the GPS UART cannot be brought up (the mode then stays as it was, rather than changing to something that is not working).

!!! warning "Never leave the Unit GPS plugged in while Port mode is Relay"

    Relay mode **drives both pins**. The Unit GPS transmits on one of them.
    They are mutually exclusive by hardware: either plug the GPS in and select
    *Unit GPS v1.1*, or unplug it and stay on *Relay*. The warning is shown
    right under the control, and the bottom-bar GPS indicator is hidden entirely
    while Relay owns the port.

**Tip: switch the mode first, then plug the GPS in.** The reverse order works but puts the GPS's transmitter against a driven pin for the moment between the two.

**Sharing PORT.A between the two — "Relay: drive only the selected pin"
(v1.20.2).** Relay mode normally holds **both** GPIO53 and GPIO54 as driven
outputs, whichever one is set to pulse, so that changing the pin cannot leave
the other one resting on its active side with a relay wired to it. If you have
a Unit GPS on one pin and a relay trigger on the other, that is the wrong
behaviour: entering Relay mode then drives a pin the GPS is transmitting on,
and it keeps driving it for as long as you stay in Relay mode - no pulse
required. Tick this setting and only the pin you selected is driven; the other
is left floating. A pulse on the floating pin is then refused rather than
silently doing nothing.

⚠ Only use it when the unused pin is unconnected or biased by its own
circuit. A floating pin's level is decided by whatever is wired to it, not by
the Tab5, so this is the wrong choice if you have relays on both pins.

⚠ **It protects the pin you did *not* select, so do not select the one the GPS
is on.** The setting leaves the *unselected* pin floating — if you pick GPIO54
as the pin to pulse while the Unit GPS is wired to it, you are back to driving
the GPS's transmitter and nothing has been gained. Put the relay trigger on
GPIO53, select GPIO53, and tick the box.

How much it matters, measured by **Randy N4OPI** with a scope on the Unit GPS's
TX line: in v1.20.1 entering Relay mode pulled that line from **3 V p-p down to
1.5 V p-p** — the GPS's own driver and the Tab5's output fighting over the same
pad — and held it there for as long as Relay mode was selected. With this
setting ticked in v1.20.2 the line is untouched in either mode.

The same control is in the web UI's **Misc** menu, above the remote relay row — the relay row greys out and says why whenever Unit GPS owns PORT.A. See [Web UI](web-ui.md).

## Transmitting outside the band plan

The Tab5 **refuses to key the radio** if the transmission would fall outside
your IARU region's allocation, and tells you which frequency and which region
it judged you against. It checks the frequency actually transmitted, not the
dial — in a digital mode the carrier is the dial plus the audio tone, so the
dial on its own is the wrong number.

**You need the IARU region set for this**, under Settings, or a grid for the
Tab5 to work it out from (the Unit GPS sets one for you). Without either, the
band cannot be checked and transmission is refused — the region matters as much
as your callsign and grid, both of which the Tab5 has always required before
transmitting.

**Allow transmitting outside the band plan** turns the check off. Only tick it
if your licence gives you access the built-in band plan does not know about —
an experimental or special allocation, for instance. The table is coarse by
design, and it has been wrong at a band edge before: until v1.20.3 its 60 m
upper limit was 500 Hz low, which made the correct WSPR frequency look illegal.

!!! info "60 m in the United States changed on 13 February 2026"
    The Tab5's band plan follows the current FCC rules (order 25-60): the
    contiguous **5351.5–5366.5 kHz** band at 9.15 W ERP, plus the four legacy
    channels centred on **5332, 5348, 5373 and 5405 kHz** at 100 W ERP. The old
    5358.5 kHz channel is gone — it now falls inside the new band. All 60 m
    emissions are limited to 2.8 kHz.

    The WSPR dial of **5.364700 MHz** transmits at 5366.1–5366.3 kHz, which is
    inside the new band, so it is the right choice in Region 2 as well as
    Region 1.

    The power limits are **not** enforced by the Tab5 — it checks frequencies.
    A QMX at 5 W is inside the 9.15 W figure anyway.

!!! info "What it covers, and the one thing it does not"
    FT8, FT4, JS8, RTTY and WSPR are checked, and so are **Antenna Tune** and
    **Calibrate Power**. From **v1.26.0** a **CW message** sent from the Tab5 or
    the web page is checked too: outside the band, or with no IARU region set,
    it is refused with a `CW not sent:` message and any queued text is dropped.

    A **paddle or key connected to the QMX is not checked**. The radio keys
    itself there, and the Tab5 is not in that path.

## Battery Care

**Charge Limit** — Optionally stop charging once the battery reaches a set percentage (default **80%**), to reduce long-term wear on the pack. Enable it and choose the target in the settings drawer; charging restarts automatically if the level later falls well below the target (5% hysteresis). Leave it off to always charge to 100%.

**Accurate charge reading while charging** — the displayed battery percentage (and the charge-limit trigger) now compensate for the voltage rise that occurs while charging current is flowing. Previously this made the reading jump around while plugged in, and made the charge limit either stick just short of the target or oscillate; both are fixed.

**"(limit)" on the battery reading** (v1.9.4) — once the cap trips, the battery text on both the Tab5 and the web UI grows a `(limit)` suffix. Without it, "capped on purpose at 80%" and "not charging for some other reason" looked identical.

## Waterfall Controls

**Black Level (dB)** — How far above noise floor to show as black (default 9 dB). Lower = more colour detail.

**Contrast (dB)** — Span of the colour ramp (default 45 dB). Lower = more contrast, higher = more gradation.

**FFT Window** — 
- **Blackman-Harris** (default) — best frequency resolution
- **Hann** — smoother peaks
- **Nuttall** — sharpest edges

**Waterfall rate** — in **rows per second**, default 10. The steps are 1 to 10,
then 20, 30 and 40. Before v1.16.12 this was a 1× to 4× multiplier over a fixed
10 rows/s, which could only go *faster*; slower is what was actually wanted,
both to put more history on one screen and to cut the waterfall's share of the
drawing work. The spectrum and S-meter update rate is unchanged either way.

The same control is in the browser, and the two lists match. **From v1.20.5 it
moves the browser's waterfall as well.** Before that it only changed the Tab5's
carpet while the web page drew one row per received frame whatever the setting
said. Both screens now run the same arithmetic, so they scroll alike.

The picture stream is a fixed ten frames a second, so **10 is the ceiling of
genuinely new rows**. Above it — 20, 30, 40 — the extra rows repeat the newest
frame, which scrolls faster but adds no detail, on the Tab5 and in the browser
alike.

**Spur suppression — withdrawn in v1.8.9.** The control is no longer in the
drawer.

At some dial frequencies the QMX puts a comb of evenly spaced artifacts into the
spectrum, and this setting was meant to remove them. It only ever worked at zoom
×1: above that the display is drawn from a second, finer analysis that the
suppression never reached, so turning it on or off made no difference at all —
and zooming in is exactly what you do when you are looking at a spur.

It also matters less than the original measurements suggested. Those were taken
with the antenna disconnected, where the strongest tooth stood nearly 40 dB above
the noise. With a real antenna on the same radio it measures about 23 dB, because
band noise rises and buries the weaker teeth.

Nothing is lost by its absence, and the work is kept for a future release.

Wherever something is being removed, the thin line under the frequency labels turns
teal. You can always see what is being touched.

!!! note "The 25 Hz nudge is real"

    Learning a frequency briefly moves the radio 25 Hz and puts it back. You may
    hear it on CW. It happens once per frequency, about two seconds after you stop
    tuning, and not at all on a frequency already learned. This is why the feature
    is off by default.

## Panadapter & Zoom

**Server mode** *(Device group, off by default; also in the browser menu)* — the
Tab5 stops drawing its screen and stops its own audio, and keeps serving the web
page. For running the radio from another room.

Measured with a browser on the page the whole time: **core 0 idle 10–13 % → 67 %,
core 1 idle 42–56 % → 72 %**. The drawing is what costs — serving the page is
about 1 % between the WebSocket push and the HTTP server.

The browser is unaffected: its spectrum and waterfall come from the DSP directly,
not from the Tab5's canvases. If you are listening to the audio in the browser,
that keeps working too — a web listener overrides the suspend.

**Touch the Tab5 to come back**, or switch it off from the browser. It is not
remembered across a reboot, deliberately: a unit that boots with a dark screen
and no explanation looks broken.

**Refuse TX from off-network** *(under Server mode, off by default, v2.0.2; in the
browser: Settings > Station > Refuse transmit from outside this network)* — the
web API can key the radio and has no password. With this on, a request that
would transmit is refused unless it comes from the Tab5's own network, and the
caller is told why. Receive, the display and every read-only call are not
affected. Stopping a transmission is never refused.

!!! warning "It is not a login"
    Anyone on the same WiFi still passes. For real remote access, put the Tab5
    behind a VPN or tunnel and use this as a second lock. Leave it off if you
    drive this radio from another network on purpose, for example through a
    shared-radio front end. See [Web API](../reference/web-api.md#transmitting-from-off-your-network).

**CW-Tune** *(a long press on the bandwidth in the top bar - not a drawer setting)*
- puts the dial on the nearest CW signal, searching **±400 Hz** either side of where
you are.

A keyed carrier is absent as often as it is present, so a single spectrum frame would
decide the answer by luck. It uses a **per-bin maximum over the last 4 seconds**
instead - the same history the waterfall is drawn from - keeps listening for up to
8 seconds on a quiet band, and accepts a peak at **+3 dB over the median** of the
search window.

⛔ **It moves the dial once, when you ask it to, and never by itself.** An aid that
retuned on its own could not be told apart from a fault.

The gesture is a long press because the top-bar zones open their own selectors on a
short click, so the two cannot collide. There is no CW-Tune on the spectrum itself: a
double-tap there already resets zoom and pan, and a long press on that surface is
tripped by a slow pan.

**CW peak filter** *(drawer: Radio > CW, under CW centre; off by default)* — a
narrow audio peak **on** the CW pitch: **250, 150 or 100 Hz** wide at -3 dB. It
sits in the Tab5's own audio, after the mode filter and **before the AGC**, so
the AGC rides the wanted note instead of the hiss either side of it — which is
most of what makes a peak filter feel like it works.

⚠ **It is not a second IF filter.** The radio's own CW filter still decides what
reaches the Tab5, so a strong signal 300 Hz away still works the QMX's AGC even
when you cannot hear it. What this does is pull the wanted note forward out of
the band noise.

Measured against the design at a 700 Hz pitch: the 100 Hz setting is 91 Hz wide
and 32 dB down 500 Hz away; 150 Hz is 137 Hz and -25 dB; 250 Hz is 227 Hz and
-18 dB. Peak gain is 0 dB, so switching it on does not also change the volume.

The same setting is in the browser as `rxaudio.cw_peak_hz`, where any width from
40 to 1000 Hz is accepted.

**Smoothing** *(Smoothing & peak hold; 60% by default)* — a running average on
the spectrum trace. **0 is off and higher is smoother.** The Tab5 slider and the
browser's `display.smooth_pct` are the same setting, and the browser draws its
own trace with it too.

The label also prints the time constant, because the scale is linear in the
underlying coefficient rather than in time: 50% is 0.14 s, 80% is 0.45 s, 90%
is 0.95 s and 95% is 1.95 s. Most of the change you can see is in the top fifth
of the travel.

!!! note "It used to run the other way"
    This was labelled **Alpha** and carried the coefficient itself until
    2026-10-24, so moving it right made the trace *less* smooth. The stored value is
    unchanged — `display.ema_pct` is still the coefficient × 100 and still
    accepted, so an older config file still means what it meant.

**Peak hold** *(Smoothing & peak hold; off by default)* — draws a second line over
the spectrum showing the highest each point of the band reached in the last
**1, 2, 3 or 5 seconds**. The browser has the same control and the two screens
run the same arithmetic. It is dim green on the Tab5 and cyan in the browser:
the line is context for the live trace and must not out-shout it, and the two
screens have different backgrounds to sit against.

It is a sliding window, not a latch. A latched maximum keeps the loudest thing
that ever happened and never lets it go, so after a few minutes the line is a
record of the past rather than a picture of the band. Here a peak falls on its
own once it is older than the window, which is what makes an intermittent
signal — an FT8 station that transmits every 15 seconds, a CW operator between
overs — visible as a peak that is still there seconds after the trace itself
has dropped back into the noise.

A retune, a zoom or a pan clears the hold: every column then means a different
frequency, and a peak carried across would be a peak on the wrong one.

Cost: about 25 KB of PSRAM while it is on, and nothing at all while it is off —
the buffers are not allocated until you switch it on.

**Still spectrum** *(Radio & display, on by default)* — the spectrum and waterfall hold
still and the VFO marker moves across them, so a signal stays where you last saw it while
you tune towards it. Switch it off and the display re-centres on the dial at every step
with the marker in the middle. Applies from **×2 zoom up**; at ×1 the view is already the
whole 48 kHz the radio sends, so there is no room to hold it still. The full behaviour,
including when the view re-frames, is in
[Panadapter -> Still Spectrum](panadapter.md#9-still-spectrum).

**Tune snap** *(Advanced)* — the grid a tap on the spectrum lands on, in SSB and
the digital modes: **Off**, 250 Hz, 500 Hz or 1 kHz. The default is 500 Hz, which
is what earlier versions always did.

Choose **Off** to tune exactly where you tap (asked for by Samuel W7STF). The
grid exists because SSB stations sit on whole kilohertz and the ones that stray
are usually at the half, so landing on a round number is normally what you want —
but it is a preference, and now it is one you can set. CW keeps its own 10 Hz
grid, AM its 1 kHz, and tap-to-RIT overrides all of them, because an
offset onto one caller's tone needs resolution rather than tidiness.

**Distance in Miles** — show distances in miles instead of kilometres, in the FT8
decode list **and on the WSPR page** (off by default). Until v1.12.0 the WSPR
list and its Best DX panel always printed kilometres regardless of this setting,
and the control was not reachable from the WSPR page at all.

!!! info "New in v1.20.3 — three more settings reach the browser"

    **SelfSpotter (spot map)** moved into *Spots & reporting*, and **Audio
    source** and **Line-in gain** into *Radio & display*. These were the last
    operator switches the Tab5 had and the web page did not.

    ⚠ From the browser, **Audio source** is stored and takes effect at the next
    restart; on the Tab5 the Audio Settings window restarts for you.

**Band-plan region** — Sets which region's band plan drives the coloured CW/Digi/Phone strip along the bottom of the screen. **Auto** derives it from your grid square; you can also force Region 1/2/3.

**Band Presets** — Add or remove custom bands. Standard bands (160–10 m) are always available.

## Bluetooth mouse and keyboard

A Bluetooth mouse works **while the QMX is plugged in** and needs no cable. A USB
mouse and a USB keyboard can do the same through a **USB hub**, with the QMX on the
same hub: see [USB Mouse, Keyboard and QMX on One Port](usb-hub.md) for what to buy
and how to connect it.

For anyone operating with cold or unsteady hands, that is the point: every menu,
button and drawer control becomes a click instead of a precise tap on glass.

!!! warning "The mouse must be Bluetooth 4.0 or later"
    Only **Bluetooth Low Energy** mice work. The Tab5 gets its Bluetooth from a
    co-processor that has no Bluetooth Classic radio in it at all, so an older
    Classic mouse cannot be made to work by any firmware change.

    Most mice sold since about 2014 are Low Energy. Look for **Bluetooth 4.0** or
    later on the box. A dual-mode mouse works on its Low Energy channel.

    **How to tell which problem you have.** A Classic mouse never appears to the
    Tab5 at all — the Bluetooth symbol keeps looking and never turns blue, because
    the Tab5 listens only for mice that announce themselves the Low Energy way. A
    mouse that *does* connect but moves the pointer oddly is a different matter,
    and that one is worth reporting.

**Setting it up**

1. Tick **Bluetooth mouse -> Enable** in the settings drawer.
2. **Restart the Tab5.** Bluetooth can only start once the radio link to the
   wireless co-processor is up, so the switch takes effect on the next boot —
   the toast says so at the time.
3. Put the mouse into pairing mode and wait a few seconds. It connects on its own.

You only do this once. The pairing is stored, survives a reboot and a firmware
update, and the mouse reconnects by itself from then on.

**The Bluetooth symbol in the bottom bar** sits just left of the WiFi indicator
and has three states:

| Symbol | Meaning |
|--------|---------|
| Dim grey | Bluetooth is switched off |
| Pale | On and looking for a device |
| **Blue** | A mouse or keyboard is ready to use |

**What works:** moving the pointer, left click, and the scroll wheel — the wheel
scrolls whatever is under the pointer, so the decode list, the settings drawer,
the manual and an open dropdown list all scroll. A long dropdown list stays on
screen *(v2.1.1)*.

!!! note "The pointer disappears when the mouse sleeps"
    A Bluetooth mouse switches itself off after about half a minute of not being
    moved, to save its battery. The pointer vanishes with it and comes back the
    instant you touch the mouse — reconnecting takes under a third of a second.
    This is the mouse looking after its own battery, not a fault.

### A Bluetooth keyboard

A Bluetooth keyboard works the same way and needs no separate setting — the same
**Bluetooth -> Enable** switch covers both. Pair it and it types into every text
field, exactly as the snap-on keyboard does: **Enter** presses Save in any
window, **Esc** presses Cancel, **Tab** moves to the next field, and the arrow
keys move the cursor.

**A keyboard and a mouse can be connected at the same time**, in either order.

**The on-screen keyboard steps aside** whenever a Bluetooth keyboard is
connected. That is most of the reason to have one: the on-screen keyboard covers
a large part of the display, and with a real keyboard you get that space back.

!!! warning "US keyboard layout only for now"
    A Bluetooth keyboard sends key *positions* rather than characters, and the
    Tab5 currently reads them through a US layout. Letters, digits, **Enter**,
    **Tab**, **Esc** and the arrow keys are the same on every layout, so typing a
    callsign, a grid, a frequency or a password works on any keyboard. Some
    punctuation on a non-US layout will produce a different character. National
    layouts are planned.

!!! note "A sleeping keyboard costs you nothing"
    Like the mouse, a Bluetooth keyboard switches itself off when idle. Pressing
    any key wakes it, and reconnecting takes a few seconds — but anything you
    type while it is waking up is held and delivered once the link is back, so
    you do not lose the first characters.

---

## Firmware updates

!!! warning "The next update after v1.14.4 needs a USB-C cable, once"

    v1.14.4 is the last release that installs over the air for a while. The one
    after it claims 2.81 MB of flash that no partition has ever used, which
    means rewriting the partition table — and an over-the-air update can only
    ever write the app, never the map of the flash. That is deliberate: it is
    what stops a failed download taking the layout with it.

    So the next firmware arrives as a **flasher download** — the same USB-C data
    cable and the same `flash.bat` / `flash.command` you used the first time.
    One time, and everything after it is over the air again.

    **Your settings and your log are kept.** Press **Enter** at the flash-type
    prompt. Do *not* press **E** — that erases the whole chip, including your
    QSO log and your LoTW private key, and it is not needed here.

    The Tab5 will tell you when the time comes: the update window says so
    instead of offering a download, and it refuses to fetch an image it cannot
    install.

**Updating is one route, and you are always asked** *(v1.14.4)* — when a newer
release appears, the version at the bottom of the screen changes to show it.
Tap it, and a window opens with **Download now**. The download runs in the
background, and when it finishes the same window offers **Restart now**.

Nothing is fetched and nothing is installed until you press something. The
earlier "download updates in the background" option is gone: it had been
suppressed by a memory guard for months and never actually ran, so removing it
made the behaviour match what it had always been in practice.

⚠ Applying an update
[Keeping It Up To Date](../quick-start.md#step-10-keeping-it-up-to-date).

---

## Live Spots

Draws other stations on the spectrum at the frequency they are operating on. Full
details, including what the colours mean, in [Live Spots](spots.md).

**Live spots (POTA)** — On by default. Fetches Parks On The Air activations about
once a minute and draws them over the spectrum. Needs WiFi. Switching it off
leaves the spectrum completely clean.

**RBN spots (CW skimmers)** — **Off** by default, and deliberately so: RBN is a
continuous global feed over a persistent connection, unlike POTA's occasional
fetch. Adds stations the skimmer network is hearing right now, filtered to the
band you are on. **Requires your callsign** to be set (the feed asks for one on
connect — it identifies you, it is not a password).

**DX cluster spots (phone)** — **Off** by default, same reasoning: a second
persistent connection. This is the source that carries **SSB**. Skimmers are
machines, and no machine recognises a callsign spoken into a microphone, so
phone activity is structurally invisible to RBN however long you leave it on. A
cluster is people typing, so it carries voice contacts, and park and summit
references written into the comment. Mode is worked out from the spotter's
comment, or from your band plan when the comment does not say. Relayed skimmer
spots are dropped, so the cluster cannot double what RBN is already showing.

Whatever you switch on, **one station is one entry**: the same callsign within
2 kHz is merged, an activation spot outranks a plain sighting, and a dropped
duplicate folds back in as corroboration — drawn brighter, meaning a receiver
copied them just now rather than someone having typed it an hour ago.

## Spot Map

There is no setting here any more — the full-screen map of stations that have
reported *your* signal runs its feeds from boot, always, and opens from the
**SelfSpotter** button in the drawer (below **Need guidance?**), not a
setting or a switch. Full details in [Spot Map](spot-map.md), including what
running the feeds all the time costs.

Wants **your grid square** (the map draws lines from it) and **your callsign**
(it is what the feeds are asked about). QRZ callbook credentials are optional and
only place RBN skimmers more precisely.

## FT8 Settings


**FT8 On/Off** — Globally enable/disable FT8 mode.

**Field Day Mode** — ARRL Field Day mode (on/off, class, section).

**Simulation Mode** — Practice QSOs with six phantom stations — no QMX needed at all, radio never keyed (red breathing border on screen). The same setting appears in the WSPR drawer as **Test station (simulation)** and in the web UI as **Simulation mode (practice)**; all three are one flag and move together. See [FT8 Transmit](ft8-tx.md#4-ft8-simulation-mode-practice-qsos).

**Fast pounce (early decode)** — On by default. Decodes surface ~1.8 s *before* the slot boundary (WSJT-X style), so a fresh CQ can be answered in the very next slot and mid-QSO replies land on the beat. Trade-off: the capture window closes early, so a station transmitting late in the slot can occasionally be missed. ⚠️ *Not yet A/B-verified on a live band — if your decodes-per-slot drop with it on, turn it off and please report your numbers.*

!!! tip "v1.16.4 made this actually deliver"

    Starting the decode early only helps if the *decision* to transmit is taken
    early too, and until v1.16.4 only one of the Tab5's two processors was
    allowed to take it. Which one happened to find the station calling you was
    chance — so the same situation answered immediately about half the time and
    a full cycle (30 s) late the rest, which is exactly how it looked from the
    operator's chair *(Gyula HA3HZ: "sometimes it works well, other times the
    transmission is delayed")*. Both halves may now decide. Verified on the air
    over three contacts, every message going out in the immediate slot.

**Distance in miles** — Show the decode list's distance column in miles instead of kilometres.

**Report to PSK Reporter** — **On by default.** Uploads the stations you decode to [PSK Reporter](https://pskreporter.info), the same as WSJT-X, so you appear on the map as a monitoring station and other operators can see where they were heard.

What is sent, over the internet only and **never on the air**: your callsign and grid square, and for each station you decode their callsign, their grid (if their message contained one), the frequency, the signal report and the mode. Reports are batched and sent at most once every five minutes.

It does nothing at all until both your **callsign and grid** are set, and it is disabled outright in **Simulation Mode**, so practice contacts can never reach the public map. Uncheck this box to switch it off entirely.

> The first report goes out 5–5½ minutes after switching on, so nothing appears immediately. To check it is working, look for **QMX Panadapter** under "Software in use" at [pskreporter.info/cgi-bin/pskstats.pl](https://pskreporter.info/cgi-bin/pskstats.pl).

**Band hopping (FT8/FT4)** *(v2.2.0)* — Shown on the FT8 and FT4 pages. **Choose bands...** opens the band picker: tick two or more bands and the Tab5 moves between them, with a stay time and a CQ period per stay. CQ and auto-answer go with it, so it transmits on every ticked band. See [Band hopping](ft8-tx.md#band-hopping-ft8-and-ft4-v220).

**FT8 Filters** — Include/exclude stations, set auto-reply priority, enable robot mode, grey-listing (see [FT8 Receive](ft8-rx.md) for details).

**FT8 Roster** *(v2.3.0)* — DXCC, State, LoTW and new-call filters, in their own window: FT8 page → **Options** → **Roster**. See [Roster](ft8-rx.md#roster-v230). In the config file:

| Key | Values | Meaning |
|---|---|---|
| `roster_only_wanted` | `yes` / `no` | Only wanted entities |
| `roster_wanted` | `new` / `not_confirmed` | Wanted: New entity, or Not confirmed |
| `roster_count` | `mixed` / `band` | Count: Mixed bands, or This band |
| `roster_new_calls` | `yes` / `no` | Also new calls |
| `roster_lotw_only` | `yes` / `no` | LoTW users only |
| `roster_rr73_cq` | `yes` / `no` | RR73 counts as CQ |
| `roster_wavelog` | `yes` / `no` | Confirmations from Wavelog |
| `roster_states` | e.g. `US,CA`, or `none` | Chase States/provinces in: any of `US`, `CA`, `AU`, `JA`, `RU`, `CN`, `MX`, `DE` |
| `only_cq` | `yes` / `no` | Show only CQ callers (Options window) |
| `hamqth_user`, `hamqth_pass` | text | HamQTH.com login for the State lookup. Set it in the browser: **QSO Logs → Set HamQTH login** |

The loaded DXCC confirmations are not in the config file. Load them again on a new Tab5.

**Keyboard** — M5Stack Tab5 snap-on keyboard support (if connected). See
[The snap-on keyboard](#the-snap-on-keyboard) below for everything it can do.

## WSPR

The **WSPR** group appears only while the WSPR page is up, and holds **Allow
transmitting**, **Declared power**, **Transmit schedule**, **Band hopping** and **Publish spots
to wsprnet**. They are described where they make sense — see [WSPR](wspr.md).

## The snap-on keyboard

If the M5Stack Tab5 70-key snap-on keyboard is attached it is detected and
needs no configuration. It does considerably more than fill in text fields.

**Snap it on any time** (v1.9.4) — attaching it after boot works too, found
and ready to type within a couple of seconds; the same is true of taking it
off and reattaching mid-session. Its two LEDs are deliberately dark once it's
found - the keyboard works identically regardless of when it was attached, so
there's nothing left for a light to usefully distinguish.

**Typing.** Any window with text fields takes the keyboard directly — WiFi
setup, your callsign and grid, CQ messages, FT8 filters, memory channels.
**Tab** moves between fields, **Enter** saves and **Escape** cancels.

**Getting around.**

| Key | Does |
|---|---|
| Arrows | Scroll the settings drawer and the manual. Press repeatedly and it scrolls further each time |
| Page Up / Page Down | Move a whole screen |
| Enter | The confirming button of whatever is open — Save, Transmit, Yes |
| Escape | Closes whatever is in front of you, including the settings drawer and the memory page |

**Shortcuts.** Hold **Ctrl** and press a letter:

| | | | |
|---|---|---|---|
| **Ctrl+R** Radio menus | **Ctrl+M** User manual | **Ctrl+H** Need guidance? | **Ctrl+L** QSO log |
| **Ctrl+K** Memory channels | **Ctrl+P** Panadapter | **Ctrl+F** FT8 | **Ctrl+S** Settings drawer |
| **Ctrl+D** Display off | | | |

Any key wakes the display again afterwards.

**Changing them.** The web page has a shortcuts editor — **Misc ▸
Keyboard shortcuts**. There are 25 actions to choose from, including zoom,
brightness, releasing the radio to its own front panel, and every setup window.
**Alt** is left completely unused so you can put your own bindings there without
disturbing anything. See [The web interface](web-ui.md).

!!! note "Nothing that transmits can be given a shortcut"
    Deliberately. A button you deliberately press is one thing; a two-key
    combination that a slipped finger can produce is another. Calling CQ,
    transmitting and tuning stay where you can see them.

This keyboard has no Shift and no Fn key — **Sym** and **Aa** are handled inside
the keyboard itself, so **Ctrl** and **Alt** are what shortcuts can use.

## Audio & DSP

**IQ Balance** — Adaptive I/Q phase correction (usually on). Suppresses mirror-image signals.

## Diagnostic Logging

The diagnostic log is **always on** — there is nothing to enable. All firmware log output is captured to a 5 MB memory ring, with a rolling copy persisted to internal flash (survives a reboot or power-off) and, if a microSD card is inserted, mirrored to the card as well (see [microSD Auto-Archive](#microsd-auto-archive-station-backup) for when the card copy is written — the flash copy is always complete). Download via:

- Web UI: open the **Files** menu in the bottom bar and click **Diagnostic download ↓** (downloads both the live session log and the flash-persisted copy from before the last reboot)
- microSD card: `/qmx-panadapter/qmx-log.txt`
- USB serial: `tools/capture_serial_log.ps1`

Useful for troubleshooting rare issues.

## microSD Auto-Archive — Station Backup

Insert a microSD card (FAT32 or exFAT, any size — a plain 32 GB FAT32 card is ideal) and it automatically mirrors your whole station to `/qmx-panadapter/` on the card. It's a **grab-and-go backup**: pull the card into a PC (or another Tab5) to back up or move your setup — no computer needed in the field.

| File | Contents |
|------|----------|
| `qso.adi` | ADIF QSO log, complete: the archive below plus the QSOs on the Tab5 — after each new entry with WiFi off, otherwise at the next start-up |
| `qso-archive.adi` | Older QSOs moved off the Tab5 — see **The QSO log and the card** below |
| `qso-worked.idx` | Which stations the archive has worked, on which band, for the worked-before marking |
| `qso.prev.adi` | The QSO log as it was just before it last got **smaller** — see below |
| `qmx-config.txt` | All settings + memory channels, as INI text (restore via **Config** upload) |
| `lotw_cert.b64`, `lotw_key.b64` | Your LoTW signing certificate + private key, so a restored device can sign for LoTW |
| `qmx-log.txt` (+`.1`) | Diagnostic log, rolling (rotated at 5 MB) |
| `README.txt` | A plain-text description of every file, written on each mount |

**After inserting the SD card your Tab5 needs a restart.** The Tab5 can only claim the card during a short window early in boot, so a card pushed in while it is running is not used until you restart.

### Benefits of a microSD card

The Tab5 works perfectly well without one. With a card in, you also get:

- **A full diagnostic history instead of the last few minutes.** Without a card, the log that survives a restart is held in a small area of internal flash and is overwritten roughly every 11 minutes of busy operating. On the card it is kept whole — so if something goes wrong overnight, or an hour ago, the evidence is still there when you come to report it.
- **A grab-and-go station backup.** Your QSO log, every setting, your WiFi details and your LoTW certificate and key, mirrored automatically. Move the card to another Tab5 and your station comes with it, with no computer involved.
- **A safety net for the QSO log.** The copy from just before the log last got *smaller* is kept beside it as `qso.prev.adi`, so a deletion you only notice two restarts later is still recoverable.
- **A QSO log that does not fill up.** See below.
- **Somewhere to put things.** Browse, download, upload and delete everything on the card from any computer at `http://qmx.local/files` — without pulling it out.

A plain 32 GB FAT32 card is ideal. There is no benefit to a fast or expensive one: the Tab5 writes a few kilobytes a minute.

### The QSO log and the card

The Tab5's internal storage holds about 2,000 QSOs. With a card in, it never has to:
at start-up the Tab5 keeps about the newest 500 to 700 QSOs and moves older ones to
`qso-archive.adi` on the card. `qso.adi` on the card is still the complete log - use that
one in your PC logger and for **Restore from SD**.

- A QSO that QRZ, eQSL, LoTW or Cloudlog has not sent yet is not moved. If an upload falls
  behind, the log on the Tab5 grows until it has caught up.
- QSOs on the card cannot be edited or deleted on the Tab5. Edit `qso.adi` with a PC.
- A log that is already full moves at the first or second start-up with the card in. To
  make room, the Tab5's own diagnostic log files are copied to `history/` on the card and
  removed from internal storage.
- If the Tab5 starts and its QSO log is missing - internal storage can be damaged by a power
  cut during a write - it restores the log from the card.
- Without a card nothing moves. From 300 KB the Tab5 shows **QSO log nearly full**: download
  the log, then clear it.
- **A large old log can live on the card** *(v2.0.0, Randy N4OPI; fixed in v2.0.1)*. A log
  too large to restore into the Tab5 can be copied onto the card by hand as `qso-archive.adi`.
  At the next start-up the Tab5 asks **N contacts on the card - use them as your log
  history?** With **Use them**, the records stay on the card and new QSOs are added as usual.
  They count as worked before from the next start, which is slower (about 2.5 s for 2,900
  contacts). **Leave it** is remembered. The Tab5 never takes a file over without asking,
  because the same file could be another station's card. Leave out the contacts that are
  already on the Tab5, or the card's `qso.adi` lists them twice. Tested on a Tab5 with 2,903
  contacts and WiFi on.

**After inserting the SD card your Tab5 needs a restart.**

### When the mirror runs

The microSD card and the WiFi co-processor share a bus on this hardware and cannot both use it reliably. Rather than fail at an unpredictable moment, the Tab5 picks the behaviour that works:

| | What happens |
|---|---|
| **WiFi off** (POTA/SOTA) | Continuous mirroring the whole time the card is in |
| **WiFi on** | One complete backup within a few seconds of switching on, then file mirroring stops — but the diagnostic log and the CW transcript keep going, every 30 seconds |

Either way your QSO log, config, and LoTW certificate and key are backed up. With WiFi on, QSOs made later in that session reach the card at the **next start-up** — so if you have been operating with WiFi up and want them on the card now, restart the Tab5.

### What the SD dot means (changed in v1.16.3)

The dot reports whether writes are actually **landing**, not merely whether a card mounted:

| Dot | Meaning |
|---|---|
| **Green** | A write succeeded in the last 90 seconds |
| **Yellow** | A card is mounted, but nothing has been written lately |
| **Grey, struck through** | No card in the slot — not an error |

Before v1.16.3 the dot went yellow about ten seconds into any WiFi session and stayed yellow for the rest of it, whatever the card was doing — so it read the same on a perfectly healthy unit and on one where every write was failing. It now distinguishes those.

A short spell of yellow is not a fault: on a quiet session there may be nothing to write. Yellow that persists while the Tab5 is clearly busy means writes are failing — see [Troubleshooting](../reference/troubleshooting.md).

**While a browser is watching the spectrum, those 30-second writes wait.** The
card and the WiFi co-processor share a bus, and writing the card holds the
spectrum stream for several seconds — long enough to look like the web page has
frozen. The writes go through regardless after three minutes, so a crash still
reaches the card; close the browser tab if you want the card fully current
sooner.

> **⚠️ The card holds credentials.** A full backup that can *restore* a station necessarily includes secrets: `qmx-config.txt` stores your WiFi password and QRZ/eQSL logins in clear text, and `lotw_key.b64` is your LoTW **private key**. Keep the card as physically secure as a house key. (The on-card `README.txt` repeats this warning.)

> The diagnostic log is always-on regardless of whether an SD card is present. If no card is inserted, the log still persists to internal flash (see [Diagnostic Logging](#diagnostic-logging) above) and survives a power-off.

### Taking the card out, and restarting the Tab5

**The quick way: tap the battery** in the bottom bar *(v2.2.0)*. A window opens with two
large buttons, a red **Power off** and a blue **Restart**. One tap on either acts
at once; the window itself is the confirmation. Tap outside the window or
**Cancel** to close it with nothing done. Power off here is the same safe
shutdown as the drawer button below: the radio is put back into receive first.

In the settings drawer:

- **Eject microSD** finishes whatever is being written, closes the card and
  tells you when it is safe to pull it out. The confirmation stays on screen
  until you close it, so you can look at the card slot without missing it.
  Pulling the card without ejecting risks losing the last thing written to it.
- **Restart the Tab5** reboots cleanly from the screen instead of the power
  button. The card is released first.
- **Power off the Tab5** (from v1.20.1) shuts the unit down from the screen,
  directly under Restart. It is in the **Advanced** section, not Basic, because
  unlike Restart it does not come back. It asks twice: the first tap changes the
  button to *Tap again to power off*.

    This is a real shutdown, not a sleep, and it holds with 5 V still present on
    the USB-C input - measured, because that is how a Tab5 powered from the
    radio's own battery pack is wired *(Randy N4OPI, whose QMX+ is headless and
    who had already lost a set of 18650s to undervoltage)*.

    **The radio is put back into receive first.** The robot is stood down,
    transmit is disarmed, `TA0;` then `RX;` go to the radio, and settings are
    flushed - so a transmission in progress cannot be left keyed by shutting the
    Tab5 down. The same control is in the browser, under Misc.

    ⚠ The **power button** on the case cuts power in hardware. No firmware runs,
    so none of the above happens. Tap the battery and use **Power off** instead,
    above all if the radio might be transmitting.

The card is now also released automatically before a firmware update. Before
v1.16.11 a reset caught the card mid-transaction, and because the Tab5 cannot
power the card down on its own the card stayed confused until the whole unit was
powered off - which is why a card could take several attempts to mount after an
update, or not come back at all.

### Restoring the log from the card

The card copy used to be one-way: the Tab5 wrote `qso.adi` to it and could never
read it back, so a log lost to an erase-and-reinstall needed a computer, a
browser, and knowing the file was on the card at all. It now restores from the
device itself.

- **On the Tab5:** open the log window (**ADIF Log**) and press **Restore from
  SD**.
- **In the browser:** **QSO Logs ▲ -> ↳ Restore from SD card**.

Both merge: contacts already in the log are skipped, nothing is duplicated, and
nothing already logged is lost — so it is safe to press twice. You are told what
happened, including how many were already there and how many could not be read.

**`qso.prev.adi` — the copy from before.** The card mirrors the *present*, so a
QSO deleted before a restart is gone from the card at the next start-up too.
Whenever the log about to be written is **smaller** than the one already on the
card, the older copy is kept as `qso.prev.adi` first. Normal logging grows the
file and never disturbs it, so it holds the last larger version for as long as
it takes you to notice.

To use it, copy `qso.prev.adi` off the card (**Files ▲ -> SD Files** in the
browser, or a card reader) and restore it with **ADIF restore ↑**.

## Activation (POTA / SOTA / WWFF and four more)

*The drawer now lists the station sections in this order: **Activation (POTA, SOTA etc...)**, **Log a contact**, **Callsign & Grid square**, **Web radio**.*

When you are activating a park, a summit, a nature reserve or a castle, every
contact you make has to be logged as belonging to **that reference** — it is
what the programme reads to credit the activation, for you and for the people
who worked you.

Open **Activation** in the settings drawer, pick the programme, type the
reference, and tap **Start activation**. From then on every logged QSO carries
it automatically. There is nothing to remember per contact.

**Seven programmes are supported**, each with its own reference style and its
own qualifying count:

| Programme | What it is | Example reference | Target |
|---|---|---|---|
| **POTA** | Parks on the Air — national, state and regional parks | `DL-0123` | 10 |
| **SOTA** | Summits on the Air — mountain tops, scored by height | `OZ/SJ-001` | 4 |
| **WWFF** | World Wide Flora & Fauna — nature reserves and protected land | `DLFF-0123` | 44 |
| **IOTA** | Islands on the Air — islands and island groups, run by the RSGB | `EU-005` | — |
| **GMA** | Global Mountain Activity — summits, huts and castles worldwide | `DL/BE-001` | — |
| **WCA** | World Castles Award — castles and fortifications | `DL-00123` | — |
| **WWBOTA** | World Wide Bunkers on the Air | `DL-00123` | — |

A dash means that programme has no single qualifying number, so the counter
just counts.

**The right ADIF field goes in, not just a generic one.** Every record carries
`MY_SIG` and `MY_SIG_INFO`, and POTA, SOTA, WWFF and IOTA additionally get the
dedicated field their uploader actually reads — `MY_POTA_REF`, `MY_SOTA_REF`,
`MY_WWFF_REF`, `MY_IOTA`. Without it an upload can be accepted and still not
count.

The screen shows your **contact count against that programme's target** and
turns green when you reach it. That number is read from the log itself, so it
survives a reboot and can never disagree with what was actually written. The
same count appears on the Activation button, as `OZ-0001  3/10`, so you can see
it without opening anything.

**Stopping matters as much as starting.** While a session is running the main
button is a red **Stop activation**, and the drawer button itself shows the live
reference rather than a generic label. The failure that actually happens is
driving home with it still switched on, quietly stamping every later contact with
a park you have left.

**Stopping also writes that activation's own ADIF file.** When you stop, the
contacts made during the session are exported to the microSD card on their own,
named for the reference and the date — `OZFF-0001-20261028.adi`. That is the
file you submit, without having to cut it out of your whole log afterwards.
Stopping from the web UI does exactly the same thing as stopping on the Tab5.

The session persists across a restart on purpose — a battery change in the field
should not lose it — but it is deliberately **not** included in a config backup,
so restoring an old backup can never re-activate a park you are nowhere near.

### Places nearby, On air now and Self-spot

The Activation window also has **Places nearby** (parks, summits and other places around your grid, 20 kinds of place), **On air now** (activators spotted in the last 30 minutes) and, for POTA, **Self-spot**. A tap on a place fills in the programme and the reference. See [Activations: Self-spot, On air now, Places nearby and Spot alerts](field-work.md).

### Scheduled events — what is on

The Activation window carries a **Scheduled events** button (keyboard shortcut
**27**, and **Scheduled** in the web menu). It puts the contest calendar and
announced POTA/SOTA activations on **one timeline**, soonest first, with what
is on the air now above what is coming.

Filter to **Contests** or **Activations** when you have already decided what
kind of evening it is.

It is fetched **on demand, at most every 15 minutes** — never a standing poll,
because the radio's link and the spot feeds matter more. **Refresh** asks for
it now. The source being down is not an error: the last list stays up and the
age line tells you how old it is.

**Chasing** works without any setup: if you work a station the panadapter has
seen spotted at a park or summit, that reference is written into your log entry
automatically.

**Uploading just one activation:** the web UI's ADIF download can be limited to a
single reference, so you get that park's log rather than your entire file.

---

## SWR protection

While transmitting, the QMX reports its SWR back over the control link. If the
reading reaches the limit you set here the transmitter is **latched off** —
nothing will transmit again until you clear it by tapping the red warning on the
FT8 screen.

Choose **Off, 2.0:1, 2.5:1, 3.0:1 or 4.0:1**. The default is **3.0:1**.

This is one station-wide setting and one latch. A bad antenna is a fact about
your station, not about the mode you happened to be using, so a trip in WSPR
stops FT8 as well and the other way round.

**In FT8 the burst is cut short**; the SWR is sampled part-way through and the
transmission stops there. **In WSPR the burst is cut short too**, from v1.19.0:
the SWR is sampled every few seconds through the transmission and a burst that
goes bad is stopped where it stands rather than running its full 110 seconds,
and the next one is refused the moment you arm it. **In FT4 the check happens
after the burst**, so the one burst completes and every later one is blocked. That is not an oversight:
FT4 symbols are 48 ms and a control-link query takes about 50 ms, so asking
mid-burst would disturb the transmission it is trying to protect. A reading is
only acted on if there is real power behind it — the radio can report a
meaningless ratio when the amplifier is not actually loaded. That is high enough not to trip on a merely mediocre
match, and low enough to stop a burst going into a disconnected antenna, a
wrong-band antenna or a damaged feedline — which is how this usually goes wrong
in the field. An FT8 transmission is nearly thirteen seconds of continuous
key-down, so there is real time to save.

The latch is deliberately sticky. A bad antenna does not repair itself, and
resuming automatically would simply transmit into the same fault on the next
slot.

!!! note "Set it to Off if you use a tuner"
    With a matched antenna the protection never fires, but if you are
    deliberately loading something unusual you may prefer no interference at
    all.

---

## Who has heard me (last 24 h)

This asks PSK Reporter which receivers have copied **your** callsign recently.
It is the reverse of the reports the panadapter *sends*, and the two are
separate settings — you can have either without the other.

It answers a question no amount of local processing can: **am I actually getting
out?** The valuable case is the mismatch. Stations you can hear that cannot hear
you is a transmit-side problem — antenna, power, a bad connector — and from the
receiving side alone it looks exactly like a dead band.

**This one lives in the browser, not on the Tab5.** There is no drawer control
for it — the answer is a list of stations with distances and bearings, which
wants a screen you are already sitting in front of. In the web UI open
**Settings -> Spots & reporting** and tick **Who has heard me (last 24 h)**,
then **Misc -> Who has heard me (24 h)** for the list: receiver,
country, distance, bearing and the signal report they gave you, sorted by
distance.

It is read-only and asks at most once every five minutes, which is the rate PSK
Reporter requests.

!!! note "An empty list is the normal answer if you have not transmitted"
    Nobody can report hearing you until you have been on the air. Give it a few
    minutes after a CQ run.

---

## ADIF & Logging

### Log a contact by hand (CW and SSB)

FT8, FT4 and JS8 log themselves — every field is exchanged, so there is nothing
to type. **CW and phone are not like that**, and until now there was no way to
get them into the log at all *(Gyula HA3HZ, Brian KB9WFS)*.

Open the settings drawer and tap **Log a contact (CW/SSB)**, or use keyboard
shortcut **26**. On the Panadapter page, the **Log** button at the top right of
the waterfall opens it in one tap *(v2.0.2)*; it logs in the radio's current
mode. In the browser it is **Log a contact** in the menu.

You type **the callsign and the two reports. Nothing else.** The frequency,
mode, band, date, time, your own callsign and grid, and the running activation
reference all come from the radio and the device.

- The reports arrive **filled in**. The one you *send* comes from the mode —
  `599` for CW, `59` for phone — because that is your judgement of a signal
  this device cannot hear. From v1.23.0 the **S digit of the report you
  received is measured**, off the S-meter's own 10-second peak hold, instead of
  being a `9` every time *(Gyula HA3HZ)*. R and T stay at the mode default: no
  measurement here answers readability, and every synthesised rig on the air is
  T9. With no reading to hand it falls back to the mode default rather than
  offering S0 — an absent measurement is not a weak signal.
- Clearing a report logs the contact *without* it rather than with a wrong one.
- The window **stays open** after Log, with the callsign cleared and the
  reports kept. A run of contacts is not one dialog at a time.
- **The window does not block the screen** *(v2.0.2, Pete WK8S)*. Drag it by
  its body to anywhere on the screen; it keeps its place the next time it
  opens. Taps outside it reach the page, so you can tune with it open. While
  you type, it moves up above the on-screen keyboard.
- **Tapping a spot** in the spots lane opens this window with that callsign
  already filled in.
- It is **refused when the radio is not connected**, because the record would
  have no frequency — and a QSO with no frequency is not a QSO.

The record lands in the same log as everything else, so the ADIF download, the
activation count and the uploaders all see it immediately.

### Viewing the log

**ADIF Log** — View the QSO log on-device. The viewer shows a proper column table:

| Column | Content |
|--------|---------|
| Call | Callsign |
| Grid | Their Maidenhead grid square, when they sent one |
| Country | DXCC entity (looked up from the callsign prefix) |
| Mode | FT8 or FT4 |
| Band | Band (20m, 40m, …) |
| Date | UTC date |
| Time | UTC time |
| Sent | Your signal report (SNR) |
| Rcvd | Their signal report (SNR) |
| Ref | The park or summit *they* were activating, when the contact came from a spot |

A sticky header row stays pinned while you scroll. Even-numbered rows are lightly shaded so long logs stay easy to scan.

**Search** — the field under the title filters the list as you type. It matches
**callsign, country, mode, band, date, grid and the park/summit reference**, on
any part of a word, and several words must all match: `ha3 20m` finds HA3-prefix
contacts on 20 m only. Country is searchable even though the ADIF file does not
store it — it comes from the same prefix lookup the Country column shows, so the
two can never disagree.

If nothing matches, the list says so in as many words: *"Nothing matches X — so
this one has not been worked."* That is the question the search exists to
answer. The decode list already greys out a station you have worked, but only
while that station happens to be on the air; this asks the same question
whenever you like *(Gyula HA3HZ)*.

Tapping the field brings up the keyboard, and the window moves up and shortens
so the matches stay visible while you type. Clear the field to see the whole log
again; the search also clears itself each time you open the window.

**Today/All filter** — the toggle button shows the view you *switch to* by pressing it; the title shows the current view with counts. **Your choice is remembered**, including across a restart, so the viewer reopens on whichever of the two you last picked *(Bruce N9JCV)*. Out of the box that is **Today**, which is what the activation counter below is for. The fallback is unchanged and is not a choice: if Today comes out empty while there are records, the viewer switches to All for that visit without changing what it reopens on next time.

**Activation counter** — in the Today view the title reads "Today: N (M total)" and turns **green** once today reaches the running programme's target: 10 for POTA, 4 for SOTA, 44 for WWFF. With no activation running it counts without a target.

**Delete a single record** — **long-press** a QSO row: the row highlights red and list scrolling locks. Drag up/down to move the highlight, then release — a Delete/Cancel bar appears at the bottom. **Delete** removes just that one record (useful for duplicates).

**Restore from SD** — the middle button reads the QSO log back off the microSD
card. See [Restoring the log from the card](#restoring-the-log-from-the-card)
below; there is nothing to choose, and contacts already logged are skipped, so
pressing it twice does nothing.

**Delete all** — the red-bordered button at the bottom-left erases the **whole** log. Two-tap confirm: the first tap arms it (the label changes to "ALL *N*?"), a second tap within 5 seconds deletes; wait and it disarms itself. There is no undo — download the ADIF from the web UI first if you want a copy. Handy before a POTA activation: start with an empty log and the ADIF at the end is exactly the file you submit.

Anything this window does — a restore, a delete — reports back in a small panel
with an **OK** button rather than a message that fades on its own. The result of
something you asked for is worth reading, and dismissing it is how you say you
did.

Use the web UI to download the full ADIF file for import into WSJT-X, EQSL, or any other logging software — or view and edit it in the browser (**QSO Logs -> View / edit log**).

**Exclude Worked Before** — When FT8 filtering, skip stations you've already logged QSOs with (requires you to import your own prior ADIF log first).

## Config Import/Export

**Config Download** — Export all settings + memory channels + ADIF log as a text file (INI format).

**Config Upload** — Restore settings from a backup file (settings only; memory channels merge).

Use this to:
- Back up your settings before a factory reset
- Transfer settings to another Tab5
- Recover from accidental changes

## Resets — in the browser, not the drawer

**These two live in the browser, not in the drawer** — a reset you can trigger by
mistake on a touchscreen in the field is a worse idea than one that needs a
computer. Both are in the web UI's **Misc ▲** menu.

**Reset settings** — Erases the stored settings and memory channels, returning
everything to defaults, and reboots. Use if something is stuck in a state you
cannot get out of. Take a **Config ↓** backup first and you can restore it in
seconds.

**Reset WiFi** — Erases the WiFi credentials and the stored radio/link state.
This is the one for a WiFi setup that will not come up no matter what you enter.

**Neither of them touches your QSO log.** The ADIF log lives in a separate area
of flash that is deliberately left alone, so a reset cannot cost you contacts —
and neither can a firmware update, which is why a normal flash keeps your log.
The only things that erase the log are the **Delete all** button in the ADIF
viewer, the same in the web log viewer, and a **clean/erase flash** from the
flasher.

---

**Next:** Troubleshoot an issue via [Troubleshooting](../reference/troubleshooting.md) or explore the [API](../reference/web-api.md).
