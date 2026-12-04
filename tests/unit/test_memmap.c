/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/core/memmap.c and the clock's tick conversion.
 */
#include <stdint.h>
#include "test.h"
#include <xenon/clock.h>
#include <xenon/memmap.h>

TEST(test_typical_map)
{
    /* Shape of a QEMU q35 / 512 MiB map as reported by Limine. */
    const struct memmap_region map[] = {
        { 0x0000000000000000, 0x000000000009f000, MEM_USABLE },
        { 0x000000000009fc00, 0x0000000000000400, MEM_RESERVED },
        { 0x00000000000f0000, 0x0000000000010000, MEM_RESERVED },
        { 0x0000000000100000, 0x000000001fe00000, MEM_USABLE },
        { 0x000000001ff00000, 0x0000000000080000, MEM_BOOTLOADER_RECLAIMABLE },
        { 0x000000001ff80000, 0x0000000000020000, MEM_KERNEL_AND_MODULES },
        { 0x00000000fd000000, 0x0000000000400000, MEM_FRAMEBUFFER },
    };
    struct memmap_summary s;
    size_t bad = 99;
    CHECK(memmap_analyze(map, 7, &s, &bad) == MEMMAP_OK);
    CHECK(bad == 99);
    CHECK_U64(s.count, 7);
    CHECK_U64(s.bytes_by_type[MEM_USABLE], 0x9f000ull + 0x1fe00000ull);
    CHECK_U64(s.bytes_by_type[MEM_RESERVED], 0x400ull + 0x10000ull);
    CHECK_U64(s.bytes_by_type[MEM_FRAMEBUFFER], 0x400000ull);
    CHECK_U64(s.highest_end, 0xfd400000ull);
    CHECK(s.unsorted == 0 && s.overlaps == 0 && s.misaligned == 0 && s.zero_length == 0);
}

TEST(test_errors)
{
    struct memmap_summary s;
    size_t bad = 0;
    CHECK(memmap_analyze(NULL, 0, &s, &bad) == MEMMAP_ERR_EMPTY);

    const struct memmap_region wrap[] = {
        { 0x1000, 0x1000, MEM_USABLE },
        { 0xfffffffffffff000ull, 0x2000, MEM_RESERVED },   /* wraps past 2^64 */
    };
    CHECK(memmap_analyze(wrap, 2, &s, &bad) == MEMMAP_ERR_OVERFLOW);
    CHECK(bad == 1);

    /* An exclusive end of exactly 2^64 is not representable: rejected. */
    const struct memmap_region edge[] = {
        { 0xfffffffffffff000ull, 0x1000, MEM_RESERVED },
    };
    CHECK(memmap_analyze(edge, 1, &s, &bad) == MEMMAP_ERR_OVERFLOW);
    /* Ending at UINT64_MAX is the largest representable region. */
    const struct memmap_region top[] = {
        { 0xfffffffffffff000ull, 0xfff, MEM_RESERVED },
    };
    CHECK(memmap_analyze(top, 1, &s, &bad) == MEMMAP_OK);
    CHECK_U64(s.highest_end, UINT64_MAX);
}

TEST(test_anomalies)
{
    const struct memmap_region map[] = {
        { 0x100000, 0x100000, MEM_USABLE },
        { 0x180000, 0x100000, MEM_USABLE },          /* overlaps previous */
        { 0x080000, 0x001000, MEM_RESERVED },        /* unsorted */
        { 0x300800, 0x001000, MEM_USABLE },          /* misaligned base */
        { 0x400000, 0x000000, MEM_RESERVED },        /* zero length */
        { 0x500000, 0x001000, 77 },                  /* unknown type */
    };
    struct memmap_summary s;
    CHECK(memmap_analyze(map, 6, &s, NULL) == MEMMAP_OK);
    CHECK(s.overlaps == 1);
    CHECK(s.unsorted == 1);
    CHECK(s.misaligned == 1);
    CHECK(s.zero_length == 1);
    CHECK_U64(s.bytes_by_type[MEM_UNKNOWN], 0x1000);
    CHECK_STR(memmap_type_name(77), "Unknown");
    CHECK_STR(memmap_type_name(MEM_BOOTLOADER_RECLAIMABLE), "Bootloader reclaimable");
}

TEST(test_overlaps)
{
    const struct memmap_region map[] = {
        { 0x100000, 0x100000, MEM_USABLE },
        { 0x300000, 0x001000, MEM_KERNEL_AND_MODULES },
        { 0x400000, 0x000000, MEM_USABLE },                  /* zero length */
        { 0x500000, 0x001000, 77 },                          /* type >= 32 */
        { 0xfffffffffffff000ull, 0xfff, MEM_ACPI_NVS },      /* ends at 2^64 - 1 */
    };
    const size_t n = 5;
    /* Device registers outside RAM: allowed. */
    CHECK(!memmap_overlaps(map, n, 0xfec00000, 0x1000, MEMMAP_RAM_TYPES));
    /* Touching usable RAM, kernel image, either edge. */
    CHECK(memmap_overlaps(map, n, 0x100000, 0x1000, MEMMAP_RAM_TYPES));
    CHECK(memmap_overlaps(map, n, 0x0ff000, 0x2000, MEMMAP_RAM_TYPES));
    CHECK(memmap_overlaps(map, n, 0x1ff000, 0x1000, MEMMAP_RAM_TYPES));
    CHECK(memmap_overlaps(map, n, 0x300fff, 1, MEMMAP_RAM_TYPES));
    /* Adjacent but not overlapping. */
    CHECK(!memmap_overlaps(map, n, 0x0ff000, 0x1000, MEMMAP_RAM_TYPES));
    CHECK(!memmap_overlaps(map, n, 0x200000, 0x100000, MEMMAP_RAM_TYPES));
    CHECK(!memmap_overlaps(map, n, 0x301000, 0x1000, MEMMAP_RAM_TYPES));
    /* Zero-length regions, zero-size ranges and unknown types never match. */
    CHECK(!memmap_overlaps(map, n, 0x400000, 0x1000, MEMMAP_RAM_TYPES));
    CHECK(!memmap_overlaps(map, n, 0x100000, 0, MEMMAP_RAM_TYPES));
    CHECK(!memmap_overlaps(map, n, 0x500000, 0x1000, 0xffffffffu));
    /* Only the requested types count. */
    CHECK(!memmap_overlaps(map, n, 0x100000, 0x1000, MEMMAP_TYPE_BIT(MEM_RESERVED)));
    /* A range running past 2^64 is clipped, not wrapped to address 0. */
    CHECK(memmap_overlaps(map, n, 0xffffffffffff0000ull, 0x20000, MEMMAP_RAM_TYPES));
    CHECK(!memmap_overlaps(map, n, 0xffffffffffff0000ull, 0x20000,
                           MEMMAP_TYPE_BIT(MEM_USABLE)));
}

/* Collect the clear stretches of [start, end) into out[]; returns how many. */
static size_t clear_stretches(const struct memmap_region *map, size_t n, uint32_t block,
                              uint64_t align, uint64_t start, uint64_t end, uint64_t out[][2],
                              size_t max)
{
    size_t k = 0;
    uint64_t cur = start, stop;
    while (k < max && memmap_next_clear(map, n, block, align, &cur, end, &stop)) {
        out[k][0] = cur;
        out[k][1] = stop;
        k++;
        cur = stop;
    }
    return k;
}

TEST(test_next_clear)
{
    const uint32_t not_usable = ~MEMMAP_TYPE_BIT(MEM_USABLE);
    uint64_t s[8][2];

    /* Nothing blocks: the whole range comes back in one stretch. */
    const struct memmap_region plain[] = { { 0x100000, 0x400000, MEM_USABLE } };
    CHECK(clear_stretches(plain, 1, not_usable, 0x1000, 0x100000, 0x500000, s, 8) == 1);
    CHECK_U64(s[0][0], 0x100000);
    CHECK_U64(s[0][1], 0x500000);

    /*
     * A usable entry that a kernel image and an unaligned reserved entry
     * overlap (a malformed map): both are cut out, the reserved one widened
     * to whole pages, and two blockers back to back are skipped together.
     */
    const struct memmap_region bad[] = {
        { 0x100000, 0x400000, MEM_USABLE },
        { 0x200000, 0x010000, MEM_KERNEL_AND_MODULES },
        { 0x210000, 0x001000, MEM_BOOTLOADER_RECLAIMABLE },  /* right after the kernel */
        { 0x3ff800, 0x000400, MEM_RESERVED },                /* inside one page */
    };
    CHECK(clear_stretches(bad, 4, not_usable, 0x1000, 0x100000, 0x500000, s, 8) == 3);
    CHECK_U64(s[0][0], 0x100000);
    CHECK_U64(s[0][1], 0x200000);
    CHECK_U64(s[1][0], 0x211000);
    CHECK_U64(s[1][1], 0x3ff000);
    CHECK_U64(s[2][0], 0x400000);
    CHECK_U64(s[2][1], 0x500000);

    /* Unsorted input gives the same answer. */
    const struct memmap_region shuffled[] = { bad[3], bad[1], bad[0], bad[2] };
    CHECK(clear_stretches(shuffled, 4, not_usable, 0x1000, 0x100000, 0x500000, s, 8) == 3);
    CHECK_U64(s[1][0], 0x211000);

    /* A blocker covering the whole range leaves nothing. */
    uint64_t cur = 0x201000, stop = 0;
    CHECK(!memmap_next_clear(bad, 4, not_usable, 0x1000, &cur, 0x20f000, &stop));

    /* A blocker running to 2^64 - 1 ends the walk without wrapping. */
    const struct memmap_region top[] = { { 0xfffffffffffff800ull, 0x7ff, MEM_RESERVED } };
    CHECK(clear_stretches(top, 1, not_usable, 0x1000, 0xffffffffffffe000ull, UINT64_MAX, s,
                          8) == 1);
    CHECK_U64(s[0][0], 0xffffffffffffe000ull);
    CHECK_U64(s[0][1], 0xfffffffffffff000ull);

    /* Zero-length and type >= 32 entries never block; bad alignment is refused. */
    const struct memmap_region odd[] = {
        { 0x200000, 0, MEM_RESERVED },
        { 0x300000, 0x1000, 40 },
    };
    CHECK(clear_stretches(odd, 2, 0xffffffffu, 0x1000, 0x100000, 0x500000, s, 8) == 1);
    cur = 0x100000;
    CHECK(!memmap_next_clear(odd, 2, not_usable, 0, &cur, 0x500000, &stop));
    CHECK(!memmap_next_clear(odd, 2, not_usable, 0x1800, &cur, 0x500000, &stop));
}

TEST(test_ticks_to_us)
{
    CHECK_U64(ticks_to_us(0, 1000000000), 0);
    CHECK_U64(ticks_to_us(3000000000ull, 3000000000ull), 1000000);
    CHECK_U64(ticks_to_us(1500, 3000000000ull), 0);          /* 0.5 us truncates */
    CHECK_U64(ticks_to_us(3000, 3000000000ull), 1);
    CHECK_U64(ticks_to_us(123, 0), 0);                       /* uncalibrated */
    /* ~195 years of ticks at 3 GHz: a naive ticks*1e6 would overflow. */
    uint64_t ticks = UINT64_MAX;
    uint64_t hz = 3000000000ull;
    uint64_t expect = (ticks / hz) * 1000000ull + (ticks % hz) * 1000000ull / hz;
    CHECK_U64(ticks_to_us(ticks, hz), expect);
    CHECK(ticks_to_us(ticks, hz) > 6000000000000000ull);
}

int main(void)
{
    RUN(test_typical_map);
    RUN(test_errors);
    RUN(test_anomalies);
    RUN(test_overlaps);
    RUN(test_next_clear);
    RUN(test_ticks_to_us);
    return test_summary("memmap/clock");
}
