/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel console multiplexer.
 */
#include <arch/cpu.h>
#include <xenon/console.h>
#include <xenon/drivers/fbcon.h>
#include <xenon/drivers/keyboard.h>
#include <xenon/drivers/serial.h>
#include <xenon/format.h>
#include <xenon/string.h>

void console_putc(char c)
{
    serial_putc(c);
    fbcon_putc(c);
}

void console_write(const char *s, size_t n)
{
    serial_write(s, n);
    fbcon_write(s, n);
}

void console_puts(const char *s)
{
    console_write(s, strlen(s));
}

/* kprintf batches characters so each sink is driven in runs, not per byte. */
struct batch {
    char buf[128];
    size_t len;
};

static void batch_flush(struct batch *b)
{
    if (b->len) {
        console_write(b->buf, b->len);
        b->len = 0;
    }
}

static void batch_emit(char c, void *ctx)
{
    struct batch *b = ctx;
    b->buf[b->len++] = c;
    if (b->len == sizeof(b->buf))
        batch_flush(b);
}

size_t kvprintf(const char *fmt, va_list ap)
{
    struct batch b = { .len = 0 };
    size_t n = kvformat(batch_emit, &b, fmt, ap);
    batch_flush(&b);
    return n;
}

size_t kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    size_t n = kvprintf(fmt, ap);
    va_end(ap);
    return n;
}

void console_set_color(enum theme_color fg)
{
    fbcon_set_color(fg, THEME_BG);
}

void console_reset_color(void)
{
    fbcon_set_color(THEME_FG, THEME_BG);
}

void console_clear(void)
{
    fbcon_clear();
    static const char ansi_clear[] = "\x1b[2J\x1b[H";
    serial_write(ansi_clear, sizeof(ansi_clear) - 1);
}

void console_set_cursor_visible(bool visible)
{
    fbcon_set_cursor_visible(visible);
}

bool console_input_pending(void)
{
    return serial_rx_pending() || ps2kbd_pending();
}

int console_poll_char(void)
{
    int c = serial_try_getc();
    if (c >= 0)
        return c;
    c = ps2kbd_poll();
    return c == KBD_NONE ? -1 : c;
}
