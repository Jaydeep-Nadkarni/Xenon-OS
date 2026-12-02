/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — keyboard input.
 *
 * kbd_set1_* is a pure scancode translator (PS/2 scancode set 1, US QWERTY),
 * independent of any hardware so it can be unit-tested on the host.
 * ps2kbd_* drives the i8042 controller; input arrives on ISA IRQ 1.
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

enum ps2kbd_status {
    PS2KBD_OK = 0,
    PS2KBD_ABSENT,      /* no i8042 decodes port 0x64 */
    PS2KBD_TIMEOUT,     /* controller did not accept a command */
    PS2KBD_NO_IRQ,      /* IRQ 1 could not be routed */
};

/*
 * Configure the i8042 for keyboard interrupts (mouse port disabled) and
 * route IRQ 1. Call with interrupts disabled.
 */
enum ps2kbd_status ps2kbd_init(void);
const char *ps2kbd_status_str(enum ps2kbd_status st);
bool ps2kbd_present(void);

/* Scancode bytes waiting / dropped because the buffer was full. */
bool ps2kbd_pending(void);
uint32_t ps2kbd_dropped(void);

/* Non-blocking: translates buffered scancodes; a character or KBD_NONE. */
int ps2kbd_poll(void);

#endif /* XENON_DRIVERS_KEYBOARD_H */
