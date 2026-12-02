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
    RUN(test_ticks_to_us);
    return test_summary("memmap/clock");
}
