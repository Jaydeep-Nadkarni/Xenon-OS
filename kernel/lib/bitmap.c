/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — fixed-size bit arrays (see xenon/bitmap.h).
 *
 * Range operations work a word at a time: a partial first and last word
 * use a mask, and the words in between are handled whole. Searches skip
 * full (or empty) words with one comparison each.
 */
#include <xenon/bitmap.h>

/* Mask of bits [lo, hi) within one word, 0 <= lo < hi <= 64. */
static inline uint64_t word_mask(unsigned lo, unsigned hi)
{
    uint64_t upper = hi == 64 ? ~0ull : (1ull << hi) - 1;
    return upper & ~((1ull << lo) - 1);
}

void bitmap_fill(uint64_t *map, size_t bits, bool value)
{
    size_t words = bitmap_words(bits);
    for (size_t i = 0; i < words; i++)
        map[i] = value ? ~0ull : 0;
}

/*
 * Apply `op` to [start, start + count) one word-mask at a time. Written as
 * a macro body shared by the three range functions so each compiles to a
 * tight loop without an indirect call.
 */
#define FOR_EACH_WORD_MASK(start, count, BODY)                                \
    do {                                                                     \
        size_t pos_ = (start), end_ = (start) + (count);                     \
        while (pos_ < end_) {                                                \
            size_t w = pos_ / 64;                                            \
            unsigned lo_ = (unsigned)(pos_ % 64);                            \
            size_t room_ = 64 - lo_;                                         \
            unsigned hi_ = end_ - pos_ < room_ ? (unsigned)(lo_ + (end_ - pos_)) : 64u; \
            uint64_t m = word_mask(lo_, hi_);                                \
            BODY;                                                            \
            pos_ += hi_ - lo_;                                               \
        }                                                                    \
    } while (0)

size_t bitmap_set_range(uint64_t *map, size_t start, size_t count)
{
    size_t changed = 0;
    FOR_EACH_WORD_MASK(start, count, {
        changed += (size_t)__builtin_popcountll(~map[w] & m);
        map[w] |= m;
    });
    return changed;
}

size_t bitmap_clear_range(uint64_t *map, size_t start, size_t count)
{
    size_t changed = 0;
    FOR_EACH_WORD_MASK(start, count, {
        changed += (size_t)__builtin_popcountll(map[w] & m);
        map[w] &= ~m;
    });
    return changed;
}

size_t bitmap_count_set(const uint64_t *map, size_t start, size_t count)
{
    size_t n = 0;
    FOR_EACH_WORD_MASK(start, count, { n += (size_t)__builtin_popcountll(map[w] & m); });
    return n;
}

/* Shared search: first bit in [from, bits) equal to `want`. */
static size_t find_bit(const uint64_t *map, size_t bits, size_t from, bool want)
{
    if (from >= bits)
        return bits;
    size_t w = from / 64;
    size_t words = bitmap_words(bits);
    /* Invert so the search is always for a set bit. */
    uint64_t v = want ? map[w] : ~map[w];
    v &= ~0ull << (from % 64);
    for (;;) {
        if (v) {
            size_t bit = w * 64 + (size_t)__builtin_ctzll(v);
            return bit < bits ? bit : bits;
        }
        if (++w >= words)
            return bits;
        v = want ? map[w] : ~map[w];
    }
}

size_t bitmap_find_clear(const uint64_t *map, size_t bits, size_t from)
{
    return find_bit(map, bits, from, false);
}

size_t bitmap_find_set(const uint64_t *map, size_t bits, size_t from)
{
    return find_bit(map, bits, from, true);
}

size_t bitmap_find_clear_run(const uint64_t *map, size_t bits, size_t from, size_t count,
                             size_t align)
{
    if (count == 0 || align == 0 || (align & (align - 1)) != 0)
        return bits;
    size_t pos = from;
    while (pos < bits) {
        pos = bitmap_find_clear(map, bits, pos);
        if (pos >= bits)
            return bits;
        size_t start = (pos + align - 1) & ~(align - 1);
        if (start < pos || start >= bits || count > bits - start)
            return bits;
        /* A set bit inside the candidate run means it fails; resume after it. */
        size_t blocker = bitmap_find_set(map, start + count, start);
        if (blocker >= start + count)
            return start;
        pos = blocker + 1;
    }
    return bits;
}
