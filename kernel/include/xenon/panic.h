/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — fatal error handling.
 *
 * panic() reports the failure on serial first (most robust path), then on
 * the framebuffer console if one is active, and halts the CPU with
 * interrupts masked. It never returns.
 */
#ifndef XENON_PANIC_H
#define XENON_PANIC_H

#include <xenon/compiler.h>

XN_NORETURN XN_COLD void panic_at(const char *file, int line, const char *fmt, ...)
    XN_PRINTF(3, 4);

/*
 * As panic_at, plus `details`: preformatted multi-line text (e.g. a register
 * dump) printed after the message, one indented line per text line.
 */
XN_NORETURN XN_COLD void panic_at_details(const char *file, int line, const char *details,
                                          const char *fmt, ...) XN_PRINTF(4, 5);

#define panic(...) panic_at(__FILE__, __LINE__, __VA_ARGS__)

/* Always-on assertion: kernel invariants are checked in release builds too. */
#define KASSERT(cond)                                                  \
    do {                                                               \
        if (XN_UNLIKELY(!(cond)))                                      \
            panic("assertion failed: %s", #cond);                      \
    } while (0)

#endif /* XENON_PANIC_H */
