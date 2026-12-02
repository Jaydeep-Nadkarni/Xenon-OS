/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — keyboard input.
 *
 * kbd_set1_* is a pure scancode translator (PS/2 scancode set 1, US QWERTY),
 * independent of any hardware so it can be unit-tested on the host.
 * ps2kbd_* drives the i8042 controller by polling (no IRQs in V0.1).
 */
#ifndef XENON_DRIVERS_KEYBOARD_H
#define XENON_DRIVERS_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

#define KBD_NONE (-1)

struct kbd_state {
    bool lshift, rshift;
    bool lctrl, rctrl;
    bool caps_lock;
    bool extended;        /* previous byte was the 0xE0 prefix */
    uint8_t skip;         /* bytes left to discard (0xE1 Pause sequence) */
};

void kbd_set1_reset(struct kbd_state *st);

/*
 * Feed one scancode byte. Returns an ASCII character (Enter = '\n',
 * Backspace = '\b', Tab = '\t', Esc = 0x1B, Ctrl+letter = 0x01..0x1A) or
 * KBD_NONE if the byte produced no character (modifier, release, prefix,
 * or an unmapped key such as F1-F12 and arrows).
 */
int kbd_set1_feed(struct kbd_state *st, uint8_t scancode);

/* Detect the i8042 and flush stale output. False if no controller responds. */
bool ps2kbd_init(void);
bool ps2kbd_present(void);

/* Non-blocking: returns a character or KBD_NONE. */
int ps2kbd_poll(void);

#endif /* XENON_DRIVERS_KEYBOARD_H */
