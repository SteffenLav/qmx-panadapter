# Activations: Self-spot, On air now, Places nearby and Spot alerts

These four tools sit around the [Activation window](settings.md#activation-pota-sota-wwff-and-four-more). All four need an internet connection. All four work on the Tab5 and in the browser.

---

## Choosing the place: Places nearby

**Places nearby** lists parks, summits, castles, bunkers and other award places around your grid square, nearest first. Open it from the Activation window. A tap on a row closes the list and **fills the programme and the reference** into the Activation window. You then tap **Start activation**.

- **Source:** the list comes from Spothole. **Update** fetches it. Opening the list fetches it by itself when your grid has no stored list yet.
- **Rail on the left:** one button per programme (POTA, WWFF, SOTA, GMA, IOTA, LLOTA, ARLHS, WCA, WWBOTA, BOTA, MOTA, Towers, HOTA, SIOTA, PARC, PPOTA, BIWOTA, Railways, Toilets, Other) and **All**. The list keeps the 60 nearest places of each programme.
- **Columns:** *Type*, *Name*, *Reference* and *Distance*. A tap on a column title sorts by it, and a second tap reverses the order.
- Names with local letters are shown as sent. Names that Spothole sent encoded twice are repaired.
- **Other** is an activation type for a place whose programme has no button of its own. The Activation window asks you to pick the place under *Places nearby* first.

### Places on the SD card

The list is stored on the SD card, so it is there with no internet in the field.

- **Area** opens a window with a grid field (for example `JO65`) and the buttons **Store**, **Delete**, **Make mine** and **Cancel**.
- **Store** fetches the list for that grid and writes it to the card. It needs internet and an SD card, and it takes about 30 seconds. Use it at home for the place where you will be.
- Under *Places stored on the SD card* each stored grid is a button. Pick one, then **Make mine** to use that grid as your own grid, or **Delete** to remove it. Delete asks you to type the grid first. **Delete refuses your own grid.** **Make mine** keeps the grid it replaces on the card.
- If the card write fails, the list is not reported as stored.

---

## Who is on the air: On air now

**On air now** lists activators spotted in the last 30 minutes on all bands, with the same rail and the columns *Freq*, *Mode*, *Call*, *Type*, *Reference* and *Age*. A tap on a row tunes the radio to the spot. If the open page cannot show the spot (the FT8 page on an SSB spot, for example), the Tab5 switches to the panadapter first and tunes there. If the page does not change within 3 seconds, the Tab5 says *Page did not change - not tuned*.

The rail has a **Cluster** entry. It needs the DX cluster to be switched on in Settings. If it is off, the list says so.

---

## Telling others you are on: Self-spot

**Self-spot** posts a spot of your own activation to the **POTA** spot service. It shows in the Activation window **only while a POTA activation is running**.

1. Start a POTA activation. Set the radio on your frequency.
2. Tap **Self-spot**. A box shows one line: your callsign, the reference, the frequency in kHz and the mode. Add a comment if you want one. The comment is optional.
3. Tap **Post spot** to send it, or **Cancel**. **The spot goes public at once.** Nothing is posted until you tap.

- The mode is read from the page you are on (FT8, FT4, JS8, RTTY, PSK31, Olivia) or from the radio (CW, USB, LSB, DiGi).
- On the RTTY, PSK31 and Olivia pages the spot carries the **signal frequency**, the number the page shows as *Freq*, and not the dial.
- The Tab5 refuses with a message if your callsign is not set, no activation runs, or the radio frequency is unknown.
- In the browser the button is **Spot me**.

!!! note "What has been proven"
    The message format and the post were tested against a catcher on the local network. A post to the real POTA service has not been tested by the author. Test it during a real activation.

---

## Wanted calls: Spot alerts

A spot alert is a notice on the Tab5 screen when a call or prefix from your list is **spotted** or **decoded**. It makes no sound. It is **off until you set a list**.

- **Set the list in the browser:** menu, **Spot alerts**. Enter calls or prefixes separated by commas, spaces or semicolons, for example `DL1ABC, 9A*, VK9/*`. An empty list switches the alerts off. The list is kept on the Tab5. The Tab5 holds up to 16 entries.
- **Matching:** a plain entry matches the call and any `/` part of it (`DL1ABC` matches `DL1ABC/P` and `9A/DL1ABC`). An entry that ends in `*` is a prefix and matches the start of the whole call.
- **Spot notice:** `SPOT <call> <MHz> <source>`. It covers the internet spot feeds. One notice carries up to three spots, then `+n more`. A spot that is already old when it arrives does not trigger one.
- **Decode notice:** `HEARD <call> <MHz>`. It comes from your own FT8 and FT4 decodes.
- The same call on the same frequency does not alert twice.
- The API action is `{"action":"spot_alert","list":"DL1ABC, 9A*"}`. Without `list` it returns the stored list.
