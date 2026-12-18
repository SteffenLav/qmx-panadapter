# WSJT-X UDP

The Tab5 can send its FT8 and FT4 decodes and your logged contacts to a program on another computer in the **WSJT-X UDP format**. GridTracker, JTAlert, N1MM+ and other programs that listen for WSJT-X read it. The Tab5 only **sends**. It receives nothing from the program.

It is **off until you give it an address.**

## Set it up

- **On the Tab5:** open the settings drawer, in the FT8 section, tap **WSJT-X UDP**. Type the **PC address** (an IPv4 address such as `192.168.1.20`) and the **Port**, then tap **Save**. The default port is **2237**, the port WSJT-X uses. **Turn off** removes the address. **Clear** empties the field. An entry that is not an IPv4 address and a port is refused.
- **In the browser:** menu, **WSJT-X UDP**.
- **By API:** `{"action":"wsjtx_udp","host":"192.168.1.20","port":2237}`. An empty `host` turns it off. Without a host the call returns the stored address.

Set the receiving program to listen for WSJT-X on the same port. The Tab5 and the PC must be on the same network.

## What is sent

- **Heartbeat and status** every 15 seconds, and at once when the dial changes. The status carries the dial frequency, FT8 or FT4, your callsign and your grid. The receiving program takes the band of a decode from the last status.
- **Decodes** as the FT8 page hears them: time, signal-to-noise, time offset, audio frequency and message text.
- **Logged contacts.** A contact is sent as an ADIF record **after it was written to the log**. Contacts logged on the other pages (RTTY, PSK31, Olivia and others) are sent too.

The program name in the messages is `QMX-Panadapter`.

## Limits

- The Tab5 sends to one address only.
- The format was checked on the PC with a test program. A run against GridTracker or JTAlert with real decodes has not been done by the author.
