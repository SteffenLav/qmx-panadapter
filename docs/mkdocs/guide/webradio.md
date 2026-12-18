# Web Radio

An internet radio player on the Tab5, for when the bands are quiet *(from v1.24.0)*. It has nothing to do with the QMX — the radio and its I/Q are
untouched while you listen.

---

## Opening it

Swipe ← from the right edge for the settings drawer, then tap **Web Radio**.

**The radio plays only while its window is open.** Closing the window (the
**X** at the top) stops the stream at once. The player did keep playing in the
background before, and that slowed list scrolling on other screens.

While the window is open, the stream reader and the MP3 decoder run at a higher
priority than the FFT and the receive audio. This keeps high-rate streams
(320 kbps) from breaking up. The panadapter and the FT8 decoder
are behind the window, so do not rely on them while it is open.

The window has two columns. The left column has the search box, the genre
buttons, the volume bar and the six favourite tiles. The right column shows what
is playing and a taller list of stations. The round **Play** and **Stop**
buttons are under the station name.

---

## Finding a station

The directory comes from [radio-browser.info](https://www.radio-browser.info),
a community-run list of internet radio streams. The Tab5 asks for the stations
**within 450 km of your grid**. It loads the stations of **both countries** when
your grid lies near a border, so a station just across the border is in the
list. The refresh button asks the directory again and also clears the stations
the list had hidden after a failed start. Two filters compose together:

- **Search** — station name, free text. Letters with accents match their plain
  letters, so `koben` finds København. **The search applies when you tap the
  check mark on the keyboard**, not on each key. The check mark also closes the
  keyboard.
- **Genre** — ten buttons: All, News, Pop, Rock, Dance, Jazz, Classical, Oldies,
  Chill and Culture. Each button matches several tags of the directory.
  The list is filtered locally, so picking a genre costs no network round
  trip and composes at once with the search text.

If nothing matches, the list says `Nothing matches "<text>"`.

Tap a station in the list to play it. The station name and the **ICY**
programme title (what's actually playing right now) are shown, and the title
updates on its own as the stream changes track.

---

## Memory slots

Six favourite tiles, the same tap and long-press pattern as other memory
features in this app. An empty tile reads *Hold to save*. A stored tile shows
the station name and a round badge with its first letter.

- **Tap** a tile to play the station stored there.
- **Long-press** a tile to store whatever is currently playing.

Stored in NVS, so they survive a reboot — this board reboots on every flash,
and a memory that didn't would not be much of one.

---

## What it costs

- Runs over the Tab5's own WiFi — no extra port, no extra setup, no PC.
- Audio is decoded on the Tab5 (an MP3 decoder running on its own core);
  measured at roughly 20% of that core once its hot buffers were moved out
  of slow internal RAM — low enough to leave the panadapter and FT8/CW
  decoding alongside it undisturbed.
- A stream of 320 kbps plays. The earlier limit of 192 kbps is removed: the
  break-up at 320 kbps came from the reader task being starved, and the priority
  boost while the window is open fixes that.
- Playback is local to the Tab5 — it comes out of the Tab5's own speaker or
  headphone jack, the same output the rest of the audio features use (see
  [Audio](audio.md)), not streamed to a browser.

---

## Known limitations

- Latin-1 station names and programme text (Danish, Swedish, German — æøå
  and friends) render correctly; this is new and worth a report if you see
  a station name come through as boxes instead.
- There is no sort order beyond the six favourite tiles and the search and
  genre filters.
- The player stops when you close its window. There is no background playback.
