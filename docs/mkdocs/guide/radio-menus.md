# Radio Menus

The QMX's own menu system, on the Tab5's screen — the same 80×24 terminal you
would get from a laptop running PuTTY, without the laptop.

This exists because a QMX+ with no control panel has **no other way in**. If you
built a headless radio to save weight and space, this is how you reach
Configuration, Band config, System config and everything else.

It is equally useful on a radio that *does* have a panel: two lines of LCD and a
rotary encoder is a slow way to move around a deep menu, and the Tab5 shows the
whole thing at once.

---

### 1. First: give the radio a second serial port

The terminal runs on the QMX's **second** USB serial port, and that port is off by
default. You only have to do this once — the setting survives a power cycle.

On the radio: **System config -> GPS & Ser. ports -> USB serial ports -> 2**

!!! note "Why a second port, and not the one already in use"
    The QMX manual is explicit that leaving a terminal session without choosing
    *Exit terminal* leaves the radio refusing CAT commands. On the port the
    panadapter is already using, that would take the whole display down with it.

    On its own port it cannot. CAT frequency, mode and the S-meter were measured
    running normally for the entire length of a terminal session — the panadapter
    keeps working while you are in the menus.

If the port has not been enabled, the Tab5 tells you so rather than failing
quietly — and it puts **the whole menu path on screen**, in both the Tab5 panel and
the browser, laid out to be followed while you are looking at the radio. The person
who needs that instruction is the one who never read this page, so it belongs where
the failure happens rather than in a message that disappears. *(Michael KZ4LY)*

---

### 2. Opening it

=== "On the Tab5"

    **Settings drawer -> Radio -> Radio menus**

    The keys are along the top, all the same size: **▲ ▼ ◀ ▶**, **Enter**,
    **Back**, **BS**, the **keyboard** toggle, and **Close**.

    **With the snap-on keyboard attached you can skip all of that** and drive
    the radio's menus directly: arrows to move, Enter to select, digits to type
    into a numeric field, Backspace to delete, and **Esc to leave the screen**.
    Typing a value is far quicker than the on-screen keys.

    Or open it without touching the screen at all: **Ctrl+R**.

=== "In the browser"

    **Radio ▸ Radio menus**

    The on-screen buttons work, and so does your actual keyboard — arrow keys,
    Enter, Esc, and typing. For entering a value into a menu field, the keyboard
    is much the faster route.

The radio's menus **cascade**: opening a submenu draws a new box over the top of
the one you came from, so you can see the path you took. The highlighted row is
where you are.

---

### 3. Leaving it

Use **Close**.

The Tab5 walks the radio back out through its own *Exit terminal* item — it reads
the screen to find it, so it still works however deep in the menus you were. That
matters: simply dropping the connection is what leaves a QMX ignoring CAT.

From **v2.2.0** the Tab5 backs out one menu level at a time and waits for the
radio to finish drawing each screen before it acts. It never presses Enter on a
menu it has not read. If an earlier session left the radio inside its menus, the
next **Radio menus** opens by backing out to the main menu, without pressing
Enter on whatever item was selected. Before v2.2.0 that opening Enter could walk
the radio into a submenu *(Randy N4OPI)*.

If the Tab5 cannot get the radio out of its menus, the IQ banner says **The QMX is
still in its menus**. Open **Radio menus** and tap **Close** again, or
power-cycle the QMX.

Two things happen automatically so you cannot get stuck:

- If you close the browser tab, the session is closed for you.
- **There is no idle timeout.** A session ends only when you tap **Close** or the
  connection drops. An idle limit cut off tests that were still running.

**The Tab5 pauses its CAT polling while the session is open** and starts it again
when the session closes, unless you had paused it yourself before. The reason:
the SSB Calibration run did not start with the polling on and did start with it
paused (bench test, twice each). The dial and mode on the Tab5 do not update
while the session is open. On closing, the Tab5 resumes the polling and reads the
dial and mode again before it compares them.

If you close while a full-screen test page is showing (for example the SSB
Calibration result), the Tab5 leaves that page and then walks out of the menus.

**You come back to the frequency and mode you left.** A trip through the radio's own
menus can move the dial on its own — go into Hardware Tests -> Diagnostics to read
the supply voltage, come out, and the radio is on 160 m whatever band you started on
*(Randy N4OPI)*. On closing, the Tab5 puts the frequency and mode back if they moved,
along with re-enabling I/Q mode and re-reading the noise floor.

!!! note "If you changed band on purpose"
    That gets put back too — the Tab5 cannot tell a band you chose in Band
    Configuration from one the menus changed behind your back. Set the band again
    from the Tab5 afterwards.

!!! tip "Where you land"
    A session opens on the **first** menu item, not on *Exit terminal* — even
    though *Exit terminal* is where the previous session left the highlight. That
    is deliberate: otherwise your first Enter would drop you straight back out.

---

### 4. Typing and editing a value

A **block cursor** shows where you are typing — in a field like one of the Messages,
that is the difference between editing and guessing. *(Randy N4OPI)*

**BS deletes leftward.** Land on a value, backspace away the digits you don't want,
and type the new ones — the cursor sits on the rightmost digit to begin with. In the
browser both your Backspace and Delete keys do this.

!!! note "There is an on-screen keyboard"
    Tap the **keyboard button** in the top row and a full QWERTY appears along the
    bottom. It types straight into whatever field the radio has open — there is no
    separate text box to fill in first. Tap the keyboard button on the keyboard
    itself (bottom left) to put it away again.

    Useful on a Tab5 without the snap-on keyboard, which otherwise has no way to
    type a value at all. *(Randy N4OPI, Michael KZ4LY)*

!!! tip "Band config tables: E and D change a setting, and the arrows do not move you"
    In the **band config** table the Enable/Disable entries accept either **◀ ▶**
    *or* the letters **E** and **D** — type them straight in from the on-screen
    keyboard. Because those fields use the arrows to change the *value*, the arrows
    will not move you to the next column while you are sitting on one: step onto a
    numeric column first, then move across.

    That is the radio's own behaviour, not a Tab5 limitation, and it explains
    something that otherwise reads as the arrows being broken in tables.
    *(Stan Dye KC7XE.)*

!!! tip "Longer values are backspace-and-retype, not arrow-adjust"
    Short values — one or two digits — change with **◀ ▶**. Anything longer, and
    anything inside a table, does not: on those the arrows do nothing at all, and in
    a table they move between columns, which is the radio's own intended behaviour.

    For those, use **BS** and type the value instead. `Max. PA voltage`, the band
    config columns, `CAT Config -> Timeout`, `System config -> TCXO frequency` and the
    Virtual U3S values all edit this way. *(Randy N4OPI worked this out from PuTTY
    and told us — it is how the radio has always behaved, not a Tab5 limitation.)*

### 4b. CW keyer speed

*Asked for by Ralph Hellmig.*

The radio's **CW keyer speed** is now a slider in the drawer, directly above IF
calibration, and the same control is on the web page - so you can change it without
walking into the radio's own menus.

It sets the speed over CAT and then **reads back what the radio actually took**. The
radio is the authority here: it does not store the keyer speed itself, so the read-back
is the only honest answer about where the speed ended up.

⛔ **A speed of 0 means a straight key**, not "no speed set" - the keyer is off and the
radio keys straight through. That is a real setting, so the slider treats it as one.

### 5. What it does not do

- **No key is refused.** Tools such as **SSB Calibration** run when you press
  Enter, as they do on the radio's own front panel, and some of them transmit.
  The Tab5 does not check the band for what the radio does inside its own menus.
  You decide, as you do at the radio. The TX interlock of the Tab5 still applies to the
  terminal connection when it is switched on.
- **It does not know what you changed.** If you alter something the panadapter
  displays — a filter, a band setting — the Tab5 finds out the same way it always
  does, from its next CAT poll.
- **It is the radio's interface, not ours.** What the menus contain, and what each
  item does, is documented in the QRP Labs QMX operating manual.
