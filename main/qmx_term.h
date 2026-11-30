#pragma once
/* A terminal session on the QMX's SECOND serial port.
 *
 * WHY PORT 2. The QMX manual is explicit that closing a terminal session without
 * choosing "Exit terminal" leaves the radio refusing CAT commands. On the shared
 * port that would kill the panadapter. Measured 2026-08-16: with "USB serial
 * ports" set to 2 the radio's second CDC function starts at INTERFACE 5, our USB
 * host opens it, and CAT keeps polling on interface 0 throughout. So a session
 * here cannot take the panadapter down even if it ends badly.
 *
 * The extra port is off by default and is itself settable over CAT
 * (System config|GPS & Ser. ports|USB serial ports), which is what makes this
 * usable on a HEADLESS QMX+ - otherwise enabling the port would require the menu
 * that the terminal exists to reach.
 */
#include <stdbool.h>
#include "util/ansi_term.h"

/* Open port 2 and enter terminal mode (the radio switches on a bare CR).
 * Returns false if the port is not there - almost always because the radio is
 * still set to one serial port. */
bool qmx_term_open(void);

/* Leave terminal mode PROPERLY and close the port. Safe to call when not open.
 *
 * This drives the radio's own "Exit terminal" menu item rather than just
 * dropping the connection, because dropping it is precisely what the manual
 * warns against. It reads the screen to find the item instead of sending a
 * fixed number of cursor keys, so it still works if the menu changes.
 *
 * A session also closes ITSELF after two minutes with no activity. That is not
 * housekeeping: a browser tab can close, WiFi can drop, a laptop can go flat,
 * and the watchdog is then the only thing left that can walk the radio out of
 * terminal mode. Every screen read and keystroke counts as activity. */
void qmx_term_close(void);

bool qmx_term_is_open(void);

/* True when the last session's close could not confirm that the radio left
 * its menus. A radio left there need not answer CAT, so the IQ check fails and
 * the IQ banner says so instead of blaming the IQ Mode setting. */
bool qmx_term_left_in_menus(void);

/* Send a keystroke. Names: "up", "down", "left", "right", "enter", "esc",
 * "ctrl-q", "bksp" (sends 0x7F - see below), or a single printable character.
 *
 * The delete key sends 0x7F, MEASURED on the radio - not 0x08.
 *
 * Randy N4OPI answered the open question from PuTTY ("Backspace deletes leftward,
 * Del does nothing"), and I read "Backspace" as 0x08. PuTTY's Backspace sends
 * 0x7F by default, so his Backspace WAS 0x7F. Measured on 1_04_004 in
 * Protection -> Max. PA voltage, with up/down as the control: 0x08, left, right
 * and Enter do NOTHING; 0x7F deletes leftward and typing then appends.
 *
 * The key is still NAMED "bksp" and labelled BS, because backspace is what it does
 * to the operator - only the byte changed.
 *
 * ⚠ The model is backspace-and-retype, not arrow-adjust, and the arrows moving
 * between columns in a TABLE is correct behaviour - do not "fix" that. */
/* ⛔ THERE IS NO UNCHECKED qmx_term_key() ANY MORE (T65).
 * It was a thin wrapper that passed no reason buffer, and it read as the
 * plain way to send a key - which is how a refusal would quietly become
 * optional again. check_tx_guard.py refuses the build if the name comes
 * back anywhere but this file. */

/* ⛔ T65: THE SAME KEY, WITH THE REFUSAL TEXT.
 *
 * Several rows of the radio’s Hardware tests menu key the transmitter, and
 * on the Diagnostics screen a single `t` keys at FULL PA VOLTAGE WITH NO SWR
 * PROTECTION (operating manual 1_04_001 §8.6.10). Keystrokes arrive here from
 * the browser and from the Tab5, and nothing checked them - the same class as
 * T64 on the CAT port, one port over.
 *
 * Both entry points refuse those keys. This one also hands back WHY, so the
 * operator is told which tool was refused instead of watching a keypress do
 * nothing. See qmx_term_tx_rows.h for the list and its limits.
 *
 * err/err_len: optional; set to the reason on a refusal.
 * Returns false both when there is no session and when the key was refused -
 * err[0] tells them apart. */
bool qmx_term_key_checked(const char *name, char *err, size_t err_len);

/* Walk to a menu item by its TEXT and select it.
 *
 * Screen-driven, exactly like the exit walk: find the row containing `label`,
 * step ONE key at a time toward the reverse-video selection, re-read, and
 * press Enter when they meet. A fixed key count would break the moment a menu
 * gains an item or the radio starts somewhere else.
 *
 * ⛔ IT PRESSES ENTER. Only ever call it with a label you are certain of:
 * "Hardware tests" is a submenu, but its siblings include SWR sweep, LPF sweep
 * and PA mod. test, which KEY THE TRANSMITTER. The walk uses arrows alone
 * until the selection is on the named row, so a label that is not on screen
 * returns false without pressing anything.
 *
 * Blocks for up to a couple of seconds. Call it from a worker task, never from
 * the LVGL task. */
bool qmx_term_select(const char *label);

/* Borrow the screen for reading. Returns NULL when no session is open (or the
 * lock could not be had), otherwise a pointer that stays valid until the
 * matching unlock - which the caller MUST make, promptly, because the USB RX
 * callback blocks on the same lock while it is held.
 *
 * Read it in place rather than copying: ansi_term_t is ~4 KB, and a local that
 * size is a stack-protection fault on most tasks on this board. `dirty_seq`
 * lets a UI skip a redraw when nothing has changed. */
const ansi_term_t *qmx_term_lock_screen(void);
void qmx_term_unlock_screen(void);
