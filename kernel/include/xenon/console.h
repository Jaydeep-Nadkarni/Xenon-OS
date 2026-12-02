/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel console: fans output out to every available sink
 * (serial and framebuffer console) and merges input from every source
 * (serial and PS/2 keyboard).
 */
#ifndef XENON_CONSOLE_H
#define XENON_CONSOLE_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <xenon/compiler.h>
#include <xenon/theme.h>

void console_putc(char c);
void console_write(const char *s, size_t n);
void console_puts(const char *s);

size_t kprintf(const char *fmt, ...) XN_PRINTF(1, 2);
size_t kvprintf(const char *fmt, va_list ap);

/* Colour affects the framebuffer console only; serial output stays plain text. */
void console_set_color(enum theme_color fg);
void console_reset_color(void);

/* Clear the framebuffer console and send an ANSI clear to the serial terminal. */
void console_clear(void);
void console_set_cursor_visible(bool visible);

/* Non-blocking: next input character from serial or keyboard, or -1. */
int console_poll_char(void);

/*
 * True if any input source has unconsumed bytes (even ones that will not
 * produce a character, such as key releases). Used to decide whether it
 * is safe to halt until the next interrupt.
 */
bool console_input_pending(void);

#endif /* XENON_CONSOLE_H */
