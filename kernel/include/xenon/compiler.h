/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — compiler attribute helpers.
 *
 * Thin wrappers over GCC attributes so intent is visible at call sites.
 * Only GCC-compatible compilers are supported (x86_64-elf-gcc for the
 * kernel, the host gcc for unit tests).
 */
#ifndef XENON_COMPILER_H
#define XENON_COMPILER_H

#define XN_NORETURN        __attribute__((noreturn))
#define XN_UNUSED          __attribute__((unused))
#define XN_USED            __attribute__((used))
#define XN_PACKED          __attribute__((packed))
#define XN_ALIGNED(n)      __attribute__((aligned(n)))
#define XN_SECTION(s)      __attribute__((section(s)))
#define XN_PRINTF(fmt, va) __attribute__((format(printf, fmt, va)))
#define XN_COLD            __attribute__((cold))

#define XN_LIKELY(x)       __builtin_expect(!!(x), 1)
#define XN_UNLIKELY(x)     __builtin_expect(!!(x), 0)

#define XN_ARRAY_SIZE(a)   (sizeof(a) / sizeof((a)[0]))

/* Compile-time assertion (C11). */
#define XN_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)

#endif /* XENON_COMPILER_H */
