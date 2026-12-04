/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — fixed-size bit arrays.
 *
 * Bits are stored least-significant first in 64-bit words: bit i is
 * (map[i / 64] >> (i % 64)) & 1. Callers own the storage, which must hold
 * bitmap_words(bits) words. Every range argument must lie inside
 * [0, bits); the functions do not check it (callers validate once).
 *
 * Pure code with no kernel dependencies, so it is host-tested.
 */
#ifndef XENON_BITMAP_H
#define XENON_BITMAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline size_t bitmap_words(size_t bits)
{
    return bits / 64 + (bits % 64 != 0);
}

static inline bool bitmap_test(const uint64_t *map, size_t bit)
{
    return (map[bit / 64] >> (bit % 64)) & 1u;
}

/* Set every word to all ones (true) or all zeros (false). */
void bitmap_fill(uint64_t *map, size_t bits, bool value);

/* Set / clear [start, start + count). Return how many bits changed. */
size_t bitmap_set_range(uint64_t *map, size_t start, size_t count);
size_t bitmap_clear_range(uint64_t *map, size_t start, size_t count);

/* Number of set bits in [start, start + count). */
size_t bitmap_count_set(const uint64_t *map, size_t start, size_t count);

/* First clear / set bit in [from, bits), or `bits` if there is none. */
size_t bitmap_find_clear(const uint64_t *map, size_t bits, size_t from);
size_t bitmap_find_set(const uint64_t *map, size_t bits, size_t from);

/*
 * First run of `count` clear bits in [from, bits) whose start is a multiple
 * of `align` (a power of two, >= 1). Returns `bits` if there is none or
 * count is 0.
 */
size_t bitmap_find_clear_run(const uint64_t *map, size_t bits, size_t from, size_t count,
                             size_t align);

#endif /* XENON_BITMAP_H */
