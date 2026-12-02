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

/* Print `details` line by line, with `prefix` before each line. */
static void emit_details(void (*out)(const char *s), const char *prefix, const char *details)
{
    char line[160];
    while (*details) {
        size_t n = 0;
        while (details[n] && details[n] != '\n')
            n++;
        size_t copy = n < sizeof(line) - 1 ? n : sizeof(line) - 1;
        memcpy(line, details, copy);
        line[copy] = '\0';
        out(prefix);
        out(line);
        out("\n");
        details += n;
        if (*details == '\n')
            details++;
    }
}

XN_NORETURN static void vpanic(const char *file, int line, const char *details,
                               const char *fmt, va_list ap)
{
    arch_irq_disable();

    bool nested = panicking;
    panicking = true;

    char lineno[16];
    line_number(lineno, sizeof(lineno), line);

    serial_str(nested ? "\n[XENON] *** NESTED KERNEL PANIC ***\n"
                      : "\n[XENON] *** KERNEL PANIC ***\n");
    serial_str("[XENON] panic: ");
    va_list ap_serial;
    va_copy(ap_serial, ap);
    kvformat(serial_emit, 0, fmt, ap_serial);
    va_end(ap_serial);
    serial_str("\n");
    if (details)
        emit_details(serial_str, "[XENON]   ", details);
    serial_str("[XENON]   at ");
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
        screen_str("\n");
        fbcon_set_color(THEME_FG, THEME_BG);
        if (details)
            emit_details(screen_str, " ", details);
        fbcon_set_color(THEME_DIM, THEME_BG);
        screen_str(" at ");
        screen_str(file);
        screen_str(":");
        screen_str(lineno);
        fbcon_set_color(THEME_FG, THEME_BG);
        screen_str("\n System halted.\n");
    }

    arch_halt_forever();
}

void panic_at(const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vpanic(file, line, 0, fmt, ap);
}

void panic_at_details(const char *file, int line, const char *details, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vpanic(file, line, details, fmt, ap);
}
