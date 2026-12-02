/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel logging.
 *
 * Every line is prefixed "[XENON] " and written to serial immediately.
 * Lines logged before the framebuffer console exists are kept in a small
 * early buffer and replayed onto the screen when it attaches, so the screen
 * shows the complete boot log in order.
 */
#ifndef XENON_LOG_H
#define XENON_LOG_H

#include <xenon/compiler.h>

enum log_level {
    LOG_DEBUG,
    LOG_INFO,
    LOG_OK,     /* milestone reached (rendered green on screen) */
    LOG_WARN,
    LOG_ERROR,
};

/* Log one line (no trailing newline needed). */
void klog(enum log_level level, const char *fmt, ...) XN_PRINTF(2, 3);

/* Replay buffered early log lines onto the framebuffer console and attach it. */
void log_attach_screen(void);

#define log_info(...)  klog(LOG_INFO, __VA_ARGS__)
#define log_ok(...)    klog(LOG_OK, __VA_ARGS__)
#define log_warn(...)  klog(LOG_WARN, __VA_ARGS__)
#define log_error(...) klog(LOG_ERROR, __VA_ARGS__)

#if defined(XENON_DEBUG) && XENON_DEBUG
#  define log_debug(...) klog(LOG_DEBUG, __VA_ARGS__)
#else
#  define log_debug(...) ((void)0)
#endif

#endif /* XENON_LOG_H */
