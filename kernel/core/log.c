/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel logging with early-boot replay.
 */
#include <stdbool.h>
#include <xenon/drivers/fbcon.h>
#include <xenon/drivers/serial.h>
#include <xenon/format.h>
#include <xenon/log.h>
#include <xenon/string.h>

#define LOG_TAG        "[XENON] "
#define LOG_LINE_MAX   256
#define EARLY_LOG_SIZE 4096

/*
 * Early buffer format: one record per line, "<level byte><text>\n".
 * Only used until the framebuffer console attaches.
 */
static char early_log[EARLY_LOG_SIZE];
static size_t early_len;
static bool early_overflow;
static bool screen_attached;

static const char *level_label(enum log_level level)
{
    switch (level) {
    case LOG_DEBUG: return "debug: ";
    case LOG_WARN:  return "warning: ";
    case LOG_ERROR: return "error: ";
    default:        return "";
    }
}

static enum theme_color level_color(enum log_level level)
{
    switch (level) {
    case LOG_DEBUG: return THEME_DIM;
    case LOG_OK:    return THEME_OK;
    case LOG_WARN:  return THEME_WARN;
    case LOG_ERROR: return THEME_ERROR;
    default:        return THEME_ACCENT;
    }
}

static void screen_line(enum log_level level, const char *text, size_t len)
{
    enum theme_color tag = level_color(level);
    fbcon_set_color(tag, THEME_BG);
    fbcon_write(LOG_TAG, sizeof(LOG_TAG) - 1);
    const char *label = level_label(level);
    fbcon_write(label, strlen(label));
    fbcon_set_color(level == LOG_OK ? THEME_OK :
                    level == LOG_DEBUG ? THEME_DIM : THEME_FG, THEME_BG);
    fbcon_write(text, len);
    fbcon_putc('\n');
    fbcon_set_color(THEME_FG, THEME_BG);
}

static void early_store(enum log_level level, const char *text, size_t len)
{
    if (early_len + len + 2 > sizeof(early_log)) {
        early_overflow = true;
        return;
    }
    early_log[early_len++] = (char)level;
    memcpy(&early_log[early_len], text, len);
    early_len += len;
    early_log[early_len++] = '\n';
}

void klog(enum log_level level, const char *fmt, ...)
{
    char line[LOG_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    size_t full = kvsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    size_t len = full < sizeof(line) ? full : sizeof(line) - 1;
    if (full >= sizeof(line) && len >= 3)
        memcpy(&line[len - 3], "...", 3);   /* make truncation visible */

    serial_write(LOG_TAG, sizeof(LOG_TAG) - 1);
    const char *label = level_label(level);
    serial_write(label, strlen(label));
    serial_write(line, len);
    serial_putc('\n');

    if (screen_attached)
        screen_line(level, line, len);
    else
        early_store(level, line, len);
}

void log_attach_screen(void)
{
    if (screen_attached || !fbcon_active())
        return;
    size_t pos = 0;
    while (pos < early_len) {
        enum log_level level = (enum log_level)early_log[pos++];
        size_t start = pos;
        while (pos < early_len && early_log[pos] != '\n')
            pos++;
        screen_line(level, &early_log[start], pos - start);
        pos++; /* skip '\n' */
    }
    screen_attached = true;
    early_len = 0;
    if (early_overflow)
        klog(LOG_WARN, "early boot log exceeded %u bytes; some lines are missing on screen",
             (unsigned)EARLY_LOG_SIZE);
}
