/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — freestanding memory and string primitives.
 *
 * memcpy/memset/memmove/memcmp use their standard names because GCC may emit
 * calls to them even in freestanding mode (struct copies, zero-init).
 */
#ifndef XENON_STRING_H
#define XENON_STRING_H

#include <stddef.h>

void  *memcpy(void *restrict dst, const void *restrict src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
void  *memset(void *dst, int value, size_t n);
int    memcmp(const void *a, const void *b, size_t n);

size_t strlen(const char *s);
size_t strnlen(const char *s, size_t max);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);

#endif /* XENON_STRING_H */
