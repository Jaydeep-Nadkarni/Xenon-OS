/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel panic.
 *
 * Order of operations matters: interrupts off, report on serial (the most
 * robust sink, and what automated tests read), then the screen, then halt.
 * A panic raised while panicking (e.g. inside the framebuffer console)
 * reports on serial only and halts immediately.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <arch/cpu.h>
#include <xenon/drivers/fbcon.h>
#include <xenon/drivers/serial.h>
#include <xenon/format.h>
#include <xenon/panic.h>
#include <xenon/string.h>

static volatile bool panicking;

static void serial_emit(char c, void *ctx)
{
    (void)ctx;
    serial_putc(c);
}

static void screen_emit(char c, void *ctx)
{
    (void)ctx;
    fbcon_putc(c);
}

static void serial_str(const char *s)
{
    serial_write(s, strlen(s));
}

static void screen_str(const char *s)
{
    fbcon_write(s, strlen(s));
}

static void line_number(char *buf, size_t size, int line)
{
    ksnprintf(buf, size, "%d", line);
}

void panic_at(const char *file, int line, const char *fmt, ...)
{
    arch_irq_disable();

    bool nested = panicking;
    panicking = true;

    char lineno[16];
    line_number(lineno, sizeof(lineno), line);

    va_list ap;
    va_start(ap, fmt);

    serial_str(nested ? "\n[XENON] *** NESTED KERNEL PANIC ***\n"
                      : "\n[XENON] *** KERNEL PANIC ***\n");
    serial_str("[XENON] panic: ");
    va_list ap_serial;
    va_copy(ap_serial, ap);
    kvformat(serial_emit, 0, fmt, ap_serial);
    va_end(ap_serial);
    serial_str("\n[XENON]   at ");
    serial_str(file);
    serial_str(":");
    serial_str(lineno);
    serial_str("\n[XENON] System halted.\n");

    if (!nested && fbcon_active()) {
        fbcon_set_cursor_visible(false);
        fbcon_set_color(THEME_WHITE, THEME_PANIC_BG);
        screen_str("\n *** KERNEL PANIC *** ");
        fbcon_set_color(THEME_ERROR, THEME_BG);
        screen_str("\n ");
        va_list ap_screen;
        va_copy(ap_screen, ap);
        kvformat(screen_emit, 0, fmt, ap_screen);
        va_end(ap_screen);
        fbcon_set_color(THEME_DIM, THEME_BG);
        screen_str("\n at ");
        screen_str(file);
        screen_str(":");
        screen_str(lineno);
        fbcon_set_color(THEME_FG, THEME_BG);
        screen_str("\n System halted.\n");
    }

    va_end(ap);
    arch_halt_forever();
}
