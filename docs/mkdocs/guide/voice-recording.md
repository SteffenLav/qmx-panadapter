# SSB voice messages and the receive recorder

Both features need the **SD card**. Both are in the **Audio Settings** window (from the drawer).

---

## Voice messages (SSB)

The Tab5 stores **four voice messages** and sends them on the air in **USB or LSB**. The four slots are named **CQ**, **Report**, **QRZ** and **73**. Each message can be up to **30 seconds** long. The files are WAV files in `qmx-panadapter/voice` on the SD card.

The Tab5 has no microphone input for this. You add the messages on the **web page**.

### Add a message

1. Open the web page. In the menu, tap **Voice messages (SSB)**.
2. For a slot, tap **Record** or **File**.
    - **Record** opens a small window for the microphone. A browser gives the microphone only to pages on HTTPS, and the Tab5 serves plain HTTP. So the recorder page is loaded from `tab5.lav.dk`. **It needs internet.** The page hands the audio back to the Tab5 page in your browser. It makes no network request of its own with the audio.
    - **File** takes any audio file the browser can play.
3. The browser converts the audio to 12 kHz mono 16-bit, keeps the first 30 seconds and uploads it. The slot then shows its length instead of *empty*.

### Listen and send

- **Listen** plays the message on the Tab5 speaker, not on the radio. It needs RX audio to be on. If it is off, the Tab5 says *Speaker not available - turn RX audio on*.
- **SEND** keys the radio and sends the message. The level is set so that the peak is -6 dBFS. The slot shows **ON AIR** while it runs.
- **STOP TX** ends the over. A stop is never refused. Closing the Tab5 window also stops the over.
- On the Tab5, the **Voice TX** button in Audio Settings opens a window with the same four rows (**Listen** and send). Messages are added on the web page only.

### When the Tab5 refuses

The Tab5 sends nothing and says why:

- no callsign set
- simulation mode is on
- no radio connected, or no USB audio out on the radio
- another transmission holds the radio, or WSPR is running
- the radio is not in **USB or LSB**
- the band guard does not allow the band. The guard checks the audio range 200–3000 Hz above (USB) or below (LSB) the dial.
- no message in that slot

If the TX interlock is on (see the Web API page), a send from a computer outside the Tab5's subnet is refused.

API: `{"action":"voice"}` reports the slots. `{"action":"voice","send":1}` sends slot 1 and **keys the radio**. `{"action":"voice","stop":true}` stops.

---

## Receive recorder

The recorder writes the audio you hear to the SD card.

- **Start and stop:** in Audio Settings, tap **Record**. The button turns red and reads **Stop rec** while it records. Tap it again to stop. The Tab5 says *Recording saved*. Without an SD card it says *Cannot record: no SD card*.
- **File:** `qmx-panadapter/rec/REC_<date>_<time>.wav`, 12 kHz, mono, 16 bit.
- **What it records:** the demodulated audio after the mode filter, AGC and limiter, the same audio as the speaker and the browser get. It does not need the speaker, and the speaker can be muted.
- **Slow card:** the recorder keeps a 10-second buffer. If the card is too slow, samples are dropped and counted.
- **API:** `{"action":"rx_rec","on":true}` starts and `{"on":false}` stops. Without `on` it returns `on`, `seconds`, `bytes` and `dropped`.

The recorder keys nothing. A recording that runs unseen fills the card, so the button stays red while it runs.
