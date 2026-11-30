# USB Mouse, Keyboard and QMX on One Port

<!-- OPEN before release: replace "(new)" below with the release version, e.g. (v2.2.0). -->

The Tab5 has one USB port that can take devices: the **USB-A** port, where the QMX
normally goes. With a **USB hub** on that port, the QMX, a USB mouse and a USB
keyboard all work at the same time *(new)*.

## Why use USB instead of Bluetooth

- **Always ready.** A USB receiver is powered by the Tab5 and never sleeps. A
  Bluetooth mouse switches itself off after about half a minute, and the pointer
  disappears until you move it again.
- **No pairing.** Plug the receiver in and the pointer appears when you move the
  mouse.
- **Bluetooth can stay off.** Bluetooth is off by default. If you switched it on
  for a Bluetooth mouse and now use USB only, switch it off again: the Bluetooth
  stack takes about 5 KB of the Tab5's internal memory, which is the memory the
  Tab5 has least of.

A USB mouse and keyboard do everything a Bluetooth one does: pointer, click, the
wheel (it scrolls lists and tunes over the spectrum), and typing in every field.
See [Bluetooth mouse and keyboard](settings.md#bluetooth-mouse-and-keyboard) for
the keys and the wheel.

## What you need

| Item | What to look for |
|------|------------------|
| USB hub | Any USB 2.0 or 3.0 hub with a **USB-A plug**, or a USB-C plug and a USB-C to USB-A adapter. **Powered or unpowered** both work. |
| QMX cable | The same **USB-A to USB-C data cable** you use today. It now goes into the hub. |
| Mouse | A **wireless mouse with a USB receiver** (a small dongle). |
| Keyboard | A **wireless keyboard with a USB receiver**. A combined mouse and keyboard set with **one receiver** also works and uses only one hub port. |

Four different hubs were tested and all worked. Three of them were
**unpowered**: an old 4-port USB 2.0 hub, a 4-port USB 3.0 hub with a USB-C
plug (through a USB-C to USB-A adapter), and a USB-C dock with an HDMI port. A
large powered hub also worked, but a power supply for the hub is not needed. No
particular hub is needed either; the order in which you connect things matters
more.

!!! warning "Behind a hub, the mouse must be a full-speed device"
    USB mice come in two speeds. **Full-speed** devices work behind the hub.
    **Low-speed** devices do not: the Tab5 does not detect them behind a hub. Most
    wireless receivers are full-speed. Many cheap **wired** mice are low-speed.

    You cannot see the speed on the box. To test a mouse: if the pointer never
    appears with the mouse in the hub, but appears with the mouse plugged straight
    into the Tab5 (QMX unplugged), the mouse is low-speed. Use a wireless one
    behind the hub.

## How to connect it

```text
Tab5 USB-A port
  └── USB hub
        ├── QMX              (USB-A to USB-C data cable)
        ├── mouse receiver
        └── keyboard receiver  (or one combined receiver)

Tab5 USB-C port ── power supply, 5 V 2 A (as before)
```

Connect it in this order:

1. **Switch the QMX off.**
2. Plug the hub into the Tab5's **USB-A** port. The USB-C port cannot take devices;
   it is for power and for the PC.
3. Plug the mouse receiver, the keyboard receiver and the QMX cable into the hub.
4. **Switch the QMX on.** It connects as it does without a hub.
5. Move the mouse. The pointer appears.

!!! note "After you unplug or replug the hub, switch the QMX off and on"
    To the QMX, a hub that is unplugged and plugged in again looks the same as a
    Tab5 restart, and the QMX then does not connect until it is switched off and on
    again. The same is true after a Tab5 restart or a firmware update.

Set the hub and its cables down where they do not get moved during operation.
On the test bench, handling the hub on the USB-A port also restarted the Tab5
twice.

A USB mouse and keyboard can also be used at the same time as a Bluetooth
mouse.

You can plug a receiver in or pull it out while the QMX is running. The audio
continues. Sometimes the QMX control link drops when a receiver is pulled; it
connects again by itself within about 6 seconds.

## Switching Bluetooth off

If you use only USB devices and Bluetooth is on:

1. Open the settings drawer and clear **Bluetooth mouse -> Enable**.
2. **Restart the Tab5.** The change takes effect at the next start.
3. Switch the QMX off and on (as after every Tab5 restart).

The Bluetooth symbol in the bottom bar is dim grey when Bluetooth is off.

## If something does not work

| What you see | Cause | What to do |
|--------------|-------|------------|
| Flat spectrum and `Band: ---` | The QMX did not connect after the hub was replugged or the Tab5 restarted | Switch the QMX off and on |
| No pointer with the mouse in the hub | The mouse is low-speed | Use a wireless mouse with a USB receiver |
| No pointer with any mouse | The hub is on the USB-C port, or the receiver is not plugged in | Use the USB-A port |
| Typing gives the wrong punctuation | The keyboard is read as a US layout | Letters, digits, Enter and the arrow keys are correct on any layout |
| The Tab5 restarts when you touch the hub | Seen on the test bench, cause not known | Fix the hub and its cables in place; switch the QMX off and on after |

If the QMX keeps dropping out behind the hub, connect it straight to the Tab5
again to see if the hub is the cause, and report it with a
[diagnostic log](../getting-help.md).
