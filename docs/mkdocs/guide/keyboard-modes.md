# PSK31, Olivia, NavTex, WeFax and SSTV

These five modes share one page with RTTY. The Tab5 decodes them itself from the radio's audio, and the picture and text modes need no PC. To open one, open the **page picker** (swipe right from the left edge, or tap the left grip) and tap its tile: **PSK31/63**, **OLIVIA**, **NAVTEX**, **WEFAX** or **SSTV**. The picker is one screen with a tile for every mode. Each tile has a pictogram, the mode name, a small picture of the page, and a frame in the colour of its group. A small gold dot marks the page you came from. A mode that is switched off is dimmed and does not react to a tap. In the browser, use the same names in the menu.

All five are **on by default**. Each has its own switch: the browser's Misc menu, or `{"action":"psk31","on":false}` (and `olivia`, `navtex`, `wefax`, `sstv`) in the [Web API](../reference/web-api.md). A mode that is switched off has no door.

!!! note "What has been proven"
    Each decoder is tested on the PC against generated signals. PSK31 and Olivia are also tested against fldigi. Olivia and PSK31 sending, and SSTV sending, were keyed on 20 m into a dummy load. **NavTex and WeFax were not received off air by the author.** Their frequencies are listed below so users can test them.

---

## PSK31 and PSK63

PSK31 is a text mode of 31.25 baud. PSK63 sends the same text at 62.5 baud.

- **Tune:** tap the signal on the waterfall, as on the RTTY page. The decoder takes the signal at 1500 Hz audio and follows it with AFC.
- **Band change:** the page jumps to the band's PSK31 calling frequency: 1.838, 3.580, 7.040, 10.142, 14.070, 18.100, 21.070, 24.920 or 28.120 MHz (dial, USB).
- **Rate:** the speed button shows both rates and puts brackets round the one in use: `[31] 63` or `31 [63]`. A tap switches. The title reads **MODE: PSK31** or **MODE: PSK63**. The rate is kept across restarts. The button does nothing while you transmit, because the over in progress keeps its rate.
- **Level bar:** **Sig** shows the signal over the noise 94 Hz to each side. The decoder has AFC and squelch.

### Sending

The messages are the four buttons **CQ**, **Answer**, **Exch** and **73**, and **Type...** for free text. They work as on the RTTY page: set your callsign first, and pick the other station's callsign before **Answer**, **Exch** or **73**.

- The over runs in **USB mode**. DiGi mode sends a constant-level carrier, which would lose the amplitude shaping of PSK. The radio goes back to DiGi afterwards.
- The over is aborted if the radio reports no RF. The usual cause is the radio's **SSB Input** menu not set to USB.
- The band guard applies, as for every transmit path. **Use a dummy load for tests.**
- The log card and the log dialog work as for RTTY. A contact is saved as `MODE=PSK`, `SUBMODE=PSK31` (or `PSK63`). LoTW receives it as PSK31.

---

## Olivia

Olivia is a text mode that decodes below the noise. The **speed button** shows the setting as *tones/bandwidth*, for example `8/250`. A tap opens a grid with all combinations from 125 to 1000 Hz of bandwidth. The default is **8/250**.

- **Band change:** the page jumps to the Olivia calling frequency of the band: 1.8375 (R2: 1.8255), 3.5815, 7.071 (R2: 7.0385), 10.1415, 14.071, 18.0975, 21.071, 24.921 or 28.121 MHz (dial, USB, for 1500 Hz audio). The R2 values apply when the IARU region is 2.
- **Sending** is as for PSK31: **CQ**, **Answer**, **Exch**, **73** and **Type...**, in USB mode.
- The log card saves the contact with the ADIF submode of the setting in use, for example `OLIVIA 8/250`.
- The decoder uses about 27 % of one CPU core while the page is open (measured).
- 8/250, 16/500 and 32/1000 were checked against fldigi 4.2.06 in both directions.

---

## NavTex

NavTex is the maritime text broadcast in SITOR-B. It is **receive only**.

- The page tunes **4209.5 kHz** (dial 4208.5 kHz, USB, tones centred at 1000 Hz audio). The 490 and 518 kHz channels are not offered because the QMX+ here did not tune to them. If the radio does not accept the frequency, the page shows *The radio did not take it*.
- The page shows the **last message** and a **Messages** list. A message starts at `ZCZC` and ends at `NNNN`. A message that ended without `NNNN` is marked *(incomplete)*.
- The page has no transmit controls, no band strip and no spot lane.

---

## WeFax

WeFax receives weather charts. The page shows the picture as it arrives, line by line.

- **Station list.** The page lists **DWD** (Pinneberg, Germany) on 3855, 7880 and 13882.5 kHz, and **GYA** (Northwood, United Kingdom) on 2618.5, 4610, 8040 and 11086.5 kHz. The columns are *Station*, *kHz*, *Transmitter* and *Country*. The default is DWD 7880. The dial is set 1900 Hz below the assigned frequency, in USB.
- **Start.** A picture starts after a start tone or phasing. A page that is not started from phasing is not saved.
- **Edge and slant.** **< Edge** and **Edge >** move the picture sideways. **Slant +** and **Slant -** straighten a skewed picture in 5 ppm steps, and hold-to-repeat works. The slant is measured from the phasing lines and kept: it is a property of this radio's sample clock.
- **New picture** clears the screen. **Save to card** writes the picture as a BMP to `/qmx-panadapter/wefax` on the SD card. **Saved pictures** opens a gallery of thumbnails.
- The page has no band strip, no spot lane and no band change.

---

## SSTV

SSTV receives and sends pictures. The mode buttons on the page are **Robot 36**, **Martin M1** and **Scottie S1**.

### Receive

A picture starts by itself when the decoder finds the VIS header. The status line says *Waiting for a picture* until it does. The page shows the rows as they arrive. **Signal** shows the level. **Clear** empties the screen. **Save** writes the picture to `/qmx-panadapter/sstv` on the SD card. **Saved picture** opens the gallery.

**If you missed the start**, tap one of the three buttons under *Missed the start? Tap here:* (**Robot 36**, **Martin M1**, **Scottie S1**). The decoder places the lines by their sync pulses and ends the picture when the pulses stop. On the PC it locks at 1.9 dB signal-to-noise (3 kHz) where the header decoder fails.

The frequency list shows only the bands the radio has: 3.730, 7.165, 7.171, 14.230 (default), 14.233, 21.340 and 28.680 MHz. The radio is set to LSB below 10 MHz.

### Transmit

The two steps are labelled on the page: *Step 1: choose mode*, then *Step 2: transmit*.

1. Tap the mode: **Robot 36**, **Martin M1** or **Scottie S1**.
2. Tap **Transmit picture**. The panel offers **Choose picture to send** and two sources: **My card**, a generated card with your callsign and grid, or a picture from **Saved pictures** (**Send this one**).
3. While the over runs, the same big button stops it. The status line shows *Sending* and then *Picture sent*.

- **Transmit is allowed from 14 MHz upward.** LSB transmit is not implemented.
- The radio's **SSB Input** menu must be set to USB. If it is not, no audio is emitted and the over is aborted.
- Set your callsign first. The band guard applies. **Use a dummy load for tests.**

---

## Memory use while you send

A transmitted over in these modes leaves the Tab5's internal RAM lower than during receive. The low point was measured at 13–18 KB on 20 m (receive: 25 KB). Nothing failed in the measurements.
