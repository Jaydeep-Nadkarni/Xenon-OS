/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — printf-style formatting without allocation.
 *
 * Supported conversions: %c %s %d %i %u %x %X %p %%
 * Flags: '-' (left-justify), '0' (zero-pad); field width (number or '*');
 * precision for %s ('.N' or '.*'); length modifiers: hh h l ll z.
 * Floating point is intentionally unsupported (the kernel is built without
 * FP/SIMD). Unknown conversions are emitted verbatim so mistakes are visible.
 */
#ifndef XENON_FORMAT_H
#define XENON_FORMAT_H

#include <stdarg.h>
#include <stddef.h>
#include <xenon/compiler.h>

/* Character sink used by the streaming formatter. */
typedef void (*format_emit_fn)(char c, void *ctx);

/* Stream formatted output through `emit`. Returns the number of characters emitted. */
size_t kvformat(format_emit_fn emit, void *ctx, const char *fmt, va_list ap);

/*
 * C99 snprintf semantics: writes at most size-1 characters plus a NUL
 * terminator (when size > 0) and returns the length the full output would
 * have had.
 */
size_t kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
size_t ksnprintf(char *buf, size_t size, const char *fmt, ...) XN_PRINTF(3, 4);

#endif /* XENON_FORMAT_H */
