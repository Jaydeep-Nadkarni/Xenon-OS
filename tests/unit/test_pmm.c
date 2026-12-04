/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/lib/bitmap.c and kernel/mm/pmm.c.
 *
 * The bitmap is checked differentially against a one-byte-per-bit model
 * under random operations. The frame allocator runs over simulated memory
 * maps; its bitmap lives in host memory.
 */
#include <stdint.h>
#include <stdlib.h>
#include "test.h"
#include <xenon/bitmap.h>
#include <xenon/pmm.h>

#define MIB (1024ull * 1024ull)

/* ---- bitmap ------------------------------------------------------------ */

TEST(test_bitmap_ranges)
{
    uint64_t map[4];
    bitmap_fill(map, 256, false);
    CHECK_U64(bitmap_set_range(map, 60, 10), 10);          /* crosses a word */
    CHECK_U64(bitmap_set_range(map, 65, 10), 5);           /* half already set */
    CHECK_U64(bitmap_count_set(map, 0, 256), 15);
    CHECK(bitmap_test(map, 60) && bitmap_test(map, 74) && !bitmap_test(map, 75));
    CHECK_U64(bitmap_find_set(map, 256, 0), 60);
    CHECK_U64(bitmap_find_clear(map, 256, 60), 75);
    CHECK_U64(bitmap_clear_range(map, 0, 256), 15);
    CHECK_U64(bitmap_set_range(map, 0, 256), 256);         /* whole words */
    CHECK_U64(bitmap_find_clear(map, 256, 0), 256);        /* none: returns bits */
    CHECK_U64(bitmap_clear_range(map, 128, 64), 64);
    CHECK_U64(bitmap_find_clear(map, 256, 0), 128);
    CHECK_U64(bitmap_find_set(map, 256, 128), 192);
    CHECK_U64(bitmap_find_set(map, 256, 256), 256);
}

TEST(test_bitmap_tail_bits)
{
    /* 70 bits: the last word has 58 bits past the end that must never be found. */
    uint64_t map[2];
    bitmap_fill(map, 70, true);
    bitmap_clear_range(map, 0, 70);
    bitmap_set_range(map, 0, 70);
    map[1] &= 0x3f;                     /* clear the tail bits */
    CHECK_U64(bitmap_find_clear(map, 70, 0), 70);
    CHECK_U64(bitmap_find_clear_run(map, 70, 0, 1, 1), 70);
}

TEST(test_bitmap_runs)
{
    uint64_t map[4];
    bitmap_fill(map, 256, false);
    bitmap_set_range(map, 3, 1);
    bitmap_set_range(map, 10, 1);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 3, 1), 0);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 4, 1), 4);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 6, 1), 4);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 7, 1), 11);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 4, 4), 4);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 8, 8), 16);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 64, 64), 64);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 245, 1), 11);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 246, 1), 256);
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 0, 1), 256);   /* count 0 */
    CHECK_U64(bitmap_find_clear_run(map, 256, 0, 1, 3), 256);   /* align not 2^n */
}

/* Naive reference for one random step. */
static size_t model_find_run(const unsigned char *m, size_t bits, size_t from, size_t count,
                             size_t align)
{
    for (size_t s = (from + align - 1) & ~(align - 1); s + count <= bits; s += align) {
        size_t k = 0;
        while (k < count && !m[s + k])
            k++;
        if (k == count)
            return s;
    }
    return bits;
}

TEST(test_bitmap_differential)
{
    enum { BITS = 1000 };
    uint64_t map[(BITS + 63) / 64];
    unsigned char model[BITS] = { 0 };
    bitmap_fill(map, BITS, false);
    srand(12345);
    int mismatches = 0;
    for (int iter = 0; iter < 20000; iter++) {
        size_t a = (size_t)rand() % BITS;
        size_t len = 1 + (size_t)rand() % 150;
        if (len > BITS - a)
            len = BITS - a;
        switch (rand() % 4) {
        case 0: {
            size_t expect = 0;
            for (size_t i = a; i < a + len; i++) {
                expect += !model[i];
                model[i] = 1;
            }
            mismatches += bitmap_set_range(map, a, len) != expect;
            break;
        }
        case 1: {
            size_t expect = 0;
            for (size_t i = a; i < a + len; i++) {
                expect += model[i];
                model[i] = 0;
            }
            mismatches += bitmap_clear_range(map, a, len) != expect;
            break;
        }
        case 2: {
            size_t align = (size_t)1 << (rand() % 5);
            size_t count = 1 + (size_t)rand() % 40;
            mismatches += bitmap_find_clear_run(map, BITS, a, count, align) !=
                          model_find_run(model, BITS, a, count, align);
            break;
        }
        default: {
            size_t c = a, s = a;
            while (c < BITS && model[c])
                c++;
            while (s < BITS && !model[s])
                s++;
            mismatches += bitmap_find_clear(map, BITS, a) != c;
            mismatches += bitmap_find_set(map, BITS, a) != s;
            size_t n = 0;
            for (size_t i = a; i < a + len; i++)
                n += model[i];
            mismatches += bitmap_count_set(map, a, len) != n;
            break;
        }
        }
    }
    CHECK(mismatches == 0);
    for (size_t i = 0; i < BITS; i++)
        if (bitmap_test(map, i) != model[i])
            mismatches++;
    CHECK(mismatches == 0);
}

/* ---- frame allocator ---------------------------------------------------- */

/* Shape of the QEMU q35 / 512 MiB map under Limine, plus the 1 TiB reserved hole. */
static const struct memmap_region qemu_map[] = {
    { 0x0000000000000000, 0x000000000009f000, MEM_USABLE },
    { 0x000000000009fc00, 0x0000000000000400, MEM_RESERVED },
    { 0x00000000000f0000, 0x0000000000010000, MEM_RESERVED },
    { 0x0000000000100000, 0x000000001eb00000, MEM_USABLE },
    { 0x000000001ec00000, 0x0000000000300000, MEM_BOOTLOADER_RECLAIMABLE },
    { 0x000000001ef00000, 0x0000000000100000, MEM_KERNEL_AND_MODULES },
    { 0x000000001f000000, 0x0000000000fe0000, MEM_USABLE },
    { 0x000000001ffe0000, 0x0000000000020000, MEM_RESERVED },
    { 0x00000000fd000000, 0x0000000000400000, MEM_FRAMEBUFFER },
    { 0x000000fd00000000, 0x0000000300000000, MEM_RESERVED },
};
#define QEMU_N (sizeof(qemu_map) / sizeof(qemu_map[0]))

struct sim {
    struct pmm p;
    struct pmm_layout layout;
    uint64_t *storage;
};

static int sim_init(struct sim *s, const struct memmap_region *map, size_t n, uint64_t limit)
{
    if (pmm_plan(map, n, limit, &s->layout) != PMM_OK)
        return 0;
    s->storage = malloc(s->layout.bitmap_bytes);
    pmm_init(&s->p, &s->layout, s->storage, map, n);
    return 1;
}

static int in_type(const struct memmap_region *map, size_t n, uint64_t phys, uint32_t type)
{
    for (size_t i = 0; i < n; i++)
        if (map[i].type == type && phys >= map[i].base && phys + 4096 <= map[i].base + map[i].length)
            return 1;
    return 0;
}

TEST(test_pmm_plan_and_init)
{
    struct sim s;
    CHECK(sim_init(&s, qemu_map, QEMU_N, 1ull << 39));
    /* Tracking stops at the end of allocatable memory, not at the 1 TiB hole. */
    CHECK_U64(s.layout.frames, 0x1ffe0000ull / 4096);
    CHECK_U64(s.layout.bitmap_bytes, (0x1ffe0ull + 63) / 64 * 8);
    CHECK(s.layout.bitmap_phys >= MIB);
    CHECK(in_type(qemu_map, QEMU_N, s.layout.bitmap_phys, MEM_USABLE));

    /* Usable: 0x9f frames + 0x1eb00 + 0xfe0, minus frame 0 and the bitmap (4 frames). */
    uint64_t usable = 0x9f + 0x1eb00 + 0xfe0;
    CHECK_U64(s.p.managed_frames, usable - 1);
    CHECK_U64(s.p.free_frames, usable - 1 - 4);
    CHECK(pmm_frame_used(&s.p, 0));
    CHECK(pmm_frame_used(&s.p, 0x9f000));                 /* touched by reserved */
    CHECK(pmm_frame_used(&s.p, s.layout.bitmap_phys));
    CHECK(pmm_frame_used(&s.p, 0x1ec00000));              /* bootloader-reclaimable */
    CHECK(!pmm_frame_used(&s.p, 0x1000));
    CHECK(!pmm_frame_used(&s.p, 0x1f000000));
    free(s.storage);

    /* phys_limit clips the tracked range. */
    CHECK(sim_init(&s, qemu_map, QEMU_N, 0x10000000));
    CHECK_U64(s.layout.frames, 0x10000);
    free(s.storage);
}

TEST(test_pmm_plan_errors)
{
    struct pmm_layout l;
    const struct memmap_region none[] = { { 0, 0x100000, MEM_RESERVED } };
    CHECK(pmm_plan(none, 1, 1ull << 39, &l) == PMM_ERR_NO_USABLE);
    CHECK(pmm_plan(NULL, 0, 1ull << 39, &l) == PMM_ERR_NO_USABLE);
    /* 1 GiB of RAM tracked but only 8 KiB of it usable: no room for 32 KiB of bitmap. */
    const struct memmap_region tiny[] = {
        { 0x1000, 0x2000, MEM_USABLE },
        { 0x3ffff000, 0x1000, MEM_BOOTLOADER_RECLAIMABLE },
    };
    CHECK(pmm_plan(tiny, 2, 1ull << 39, &l) == PMM_ERR_NO_ROOM);
    /* Only low memory: the bitmap falls back below 1 MiB, never at frame 0. */
    const struct memmap_region low[] = { { 0, 0x80000, MEM_USABLE } };
    CHECK(pmm_plan(low, 1, 1ull << 39, &l) == PMM_OK);
    CHECK_U64(l.bitmap_phys, 0x1000);
}

/*
 * A malformed map where the usable entry at 1 MiB also covers the kernel
 * image and bootloader memory: the bitmap (filled before any region is
 * marked) must not land on either.
 */
TEST(test_pmm_plan_overlapping_map)
{
    const struct memmap_region map[] = {
        { 0x00100000, 0x1fe00000, MEM_USABLE },
        { 0x00100000, 0x00030000, MEM_KERNEL_AND_MODULES },     /* at the start of usable */
        { 0x00130000, 0x00000800, MEM_BOOTLOADER_RECLAIMABLE }, /* half a frame, right after */
        { 0x00134000, 0x00001000, MEM_RESERVED },               /* gap of 3 frames before it */
    };
    struct pmm_layout l;
    CHECK(pmm_plan(map, 4, 1ull << 39, &l) == PMM_OK);
    /* 0x1ff00 frames need a 4-frame bitmap; the 3-frame gap at 0x131000 is too small. */
    CHECK_U64(l.bitmap_bytes, (0x1ff00ull + 63) / 64 * 8);
    CHECK_U64(l.bitmap_phys, 0x135000);
    CHECK(!memmap_overlaps(map + 1, 3, l.bitmap_phys, l.bitmap_bytes,
                           ~MEMMAP_TYPE_BIT(MEM_USABLE)));

    /* The initialised allocator never hands out the overlapped frames either. */
    struct sim s;
    CHECK(sim_init(&s, map, 4, 1ull << 39));
    CHECK(pmm_frame_used(&s.p, 0x100000));
    CHECK(pmm_frame_used(&s.p, 0x12f000));
    CHECK(pmm_frame_used(&s.p, 0x130000));
    CHECK(pmm_frame_used(&s.p, 0x134000));
    CHECK(pmm_frame_used(&s.p, 0x135000));                     /* the bitmap */
    CHECK(!pmm_frame_used(&s.p, 0x131000));
    CHECK(!pmm_frame_used(&s.p, 0x139000));
    free(s.storage);

    /* If every usable frame is claimed by another entry, there is no room. */
    const struct memmap_region covered[] = {
        { 0x00100000, 0x00100000, MEM_USABLE },
        { 0x00000000, 0x00300000, MEM_KERNEL_AND_MODULES },
    };
    CHECK(pmm_plan(covered, 2, 1ull << 39, &l) == PMM_ERR_NO_ROOM);
}

TEST(test_pmm_exhaust_and_free)
{
    struct sim s;
    CHECK(sim_init(&s, qemu_map, QEMU_N, 1ull << 39));
    size_t total = s.p.free_frames;
    unsigned char *seen = calloc(s.layout.frames, 1);
    uint64_t *got = malloc(total * sizeof(uint64_t));
    size_t n = 0, bad = 0;
    uint64_t phys;
    while (pmm_alloc(&s.p, 1, 1, &phys)) {
        size_t f = (size_t)(phys / 4096);
        if (phys == 0 || seen[f] || !in_type(qemu_map, QEMU_N, phys, MEM_USABLE) ||
            (phys >= s.layout.bitmap_phys && phys < s.layout.bitmap_phys + 4 * 4096))
            bad++;
        seen[f] = 1;
        got[n++] = phys;
    }
    CHECK_U64(n, total);
    CHECK_U64(bad, 0);
    CHECK_U64(s.p.free_frames, 0);
    CHECK(!pmm_alloc(&s.p, 1, 1, &phys));

    /* Free in a scrambled order; every frame must come back exactly once. */
    size_t fails = 0;
    for (size_t i = 0; i < n; i++)
        fails += pmm_free(&s.p, got[(i * 7919) % n], 1) != PMM_OK;
    CHECK_U64(fails, 0);
    CHECK_U64(s.p.free_frames, total);
    CHECK(pmm_free(&s.p, got[0], 1) == PMM_ERR_NOT_ALLOCATED);
    free(seen);
    free(got);
    free(s.storage);
}

TEST(test_pmm_free_errors)
{
    struct sim s;
    CHECK(sim_init(&s, qemu_map, QEMU_N, 1ull << 39));
    uint64_t phys;
    CHECK(pmm_alloc(&s.p, 4, 1, &phys));
    size_t before = s.p.free_frames;
    CHECK(pmm_free(&s.p, phys + 8, 1) == PMM_ERR_ALIGN);
    CHECK(pmm_free(&s.p, phys, 0) == PMM_ERR_ALIGN);
    CHECK(pmm_free(&s.p, 0x40000000, 1) == PMM_ERR_RANGE);
    CHECK(pmm_free(&s.p, 0x1ffdf000, 2) == PMM_ERR_RANGE);   /* runs past the end */
    /* One frame of the range already free: nothing changes. */
    CHECK(pmm_free(&s.p, phys, 1) == PMM_OK);
    CHECK(pmm_free(&s.p, phys, 4) == PMM_ERR_NOT_ALLOCATED);
    CHECK_U64(s.p.free_frames, before + 1);
    CHECK(pmm_free(&s.p, phys + 4096, 3) == PMM_OK);

    /* Frame 0 and the bitmap are refused in every build, strict mode or not. */
    CHECK(!s.p.strict);
    CHECK(pmm_free(&s.p, 0, 1) == PMM_ERR_NOT_RAM);
    CHECK(pmm_free(&s.p, s.layout.bitmap_phys, 1) == PMM_ERR_NOT_RAM);
    CHECK(pmm_free(&s.p, s.layout.bitmap_phys + 3 * 4096, 1) == PMM_ERR_NOT_RAM);
    CHECK(pmm_free(&s.p, s.layout.bitmap_phys - 4096, 2) == PMM_ERR_NOT_RAM);  /* straddles */
    CHECK_U64(s.p.free_frames, before + 4);
    CHECK(pmm_frame_used(&s.p, 0));
    CHECK(pmm_frame_used(&s.p, s.layout.bitmap_phys));

    /* Without strict mode a reserved frame looks allocated; strict mode refuses it. */
    s.p.strict = true;
    CHECK(pmm_free(&s.p, 0x1ec00000, 1) == PMM_ERR_NOT_RAM);    /* bootloader memory */
    CHECK(pmm_free(&s.p, 0x9f000, 1) == PMM_ERR_NOT_RAM);       /* partial usable frame */
    CHECK(pmm_free(&s.p, 0, 1) == PMM_ERR_NOT_RAM);
    CHECK(pmm_free(&s.p, s.layout.bitmap_phys, 1) == PMM_ERR_NOT_RAM);
    CHECK(pmm_alloc(&s.p, 2, 1, &phys));
    CHECK(pmm_free(&s.p, phys, 2) == PMM_OK);
    free(s.storage);
}

TEST(test_pmm_contiguous)
{
    struct sim s;
    CHECK(sim_init(&s, qemu_map, QEMU_N, 1ull << 39));
    uint64_t a, b;
    CHECK(pmm_alloc(&s.p, 512, 512, &a));                     /* 2 MiB, 2 MiB-aligned */
    CHECK_U64(a % (2 * MIB), 0);
    CHECK(in_type(qemu_map, QEMU_N, a, MEM_USABLE) &&
          in_type(qemu_map, QEMU_N, a + 511 * 4096, MEM_USABLE));
    CHECK(pmm_alloc(&s.p, 3, 1, &b));
    CHECK(b + 3 * 4096 <= a || b >= a + 512 * 4096);
    CHECK(!pmm_alloc(&s.p, 0, 1, &b));
    CHECK(!pmm_alloc(&s.p, 1, 3, &b));
    CHECK(!pmm_alloc(&s.p, 0x100000, 1, &b));                  /* more than exists */
    CHECK(pmm_free(&s.p, a, 512) == PMM_OK);
    free(s.storage);
}

TEST(test_pmm_reclaim)
{
    struct sim s;
    CHECK(sim_init(&s, qemu_map, QEMU_N, 1ull << 39));
    size_t free0 = s.p.free_frames, managed0 = s.p.managed_frames;
    size_t freed = pmm_reclaim(&s.p, qemu_map, QEMU_N, MEM_BOOTLOADER_RECLAIMABLE);
    CHECK_U64(freed, 0x300);
    CHECK_U64(s.p.free_frames, free0 + 0x300);
    CHECK_U64(s.p.managed_frames, managed0 + 0x300);
    CHECK(!pmm_frame_used(&s.p, 0x1ec00000));
    /* Reclaimed memory is now valid to free in strict mode. */
    s.p.strict = true;
    CHECK(pmm_free(&s.p, 0x1ec00000, 1) == PMM_ERR_NOT_ALLOCATED);
    free(s.storage);

    /* An overlapping kernel region keeps its frames; frame 0 is never reclaimed. */
    const struct memmap_region odd[] = {
        { 0x0000, 0x10000, MEM_BOOTLOADER_RECLAIMABLE },
        { 0x4000, 0x2800, MEM_KERNEL_AND_MODULES },             /* frames 4..6 */
        { 0x100000, 0x100000, MEM_USABLE },
    };
    CHECK(sim_init(&s, odd, 3, 1ull << 39));
    freed = pmm_reclaim(&s.p, odd, 3, MEM_BOOTLOADER_RECLAIMABLE);
    CHECK_U64(freed, 16 - 1 - 3);
    CHECK(pmm_frame_used(&s.p, 0));
    CHECK(pmm_frame_used(&s.p, 0x4000) && pmm_frame_used(&s.p, 0x6000));
    CHECK(!pmm_frame_used(&s.p, 0x7000) && !pmm_frame_used(&s.p, 0x3000));
    CHECK_U64(pmm_reclaim(&s.p, odd, 3, MEM_BOOTLOADER_RECLAIMABLE), 0);   /* idempotent */
    CHECK_U64(pmm_reclaim(&s.p, odd, 3, MEM_USABLE), 0);
    free(s.storage);
}

TEST(test_pmm_random)
{
    /* Random allocations and frees against a shadow ownership array. */
    struct sim s;
    CHECK(sim_init(&s, qemu_map, QEMU_N, 1ull << 39));
    s.p.strict = true;
    enum { SLOTS = 512 };
    uint64_t addr[SLOTS];
    size_t cnt[SLOTS] = { 0 };
    unsigned char *owner = calloc(s.layout.frames, 1);
    size_t start_free = s.p.free_frames, outstanding = 0, errors = 0;
    srand(777);
    for (int iter = 0; iter < 50000; iter++) {
        int k = rand() % SLOTS;
        if (cnt[k]) {
            errors += pmm_free(&s.p, addr[k], cnt[k]) != PMM_OK;
            for (size_t i = 0; i < cnt[k]; i++)
                owner[addr[k] / 4096 + i] = 0;
            outstanding -= cnt[k];
            cnt[k] = 0;
        } else {
            size_t c = 1 + (size_t)rand() % 16;
            size_t align = (size_t)1 << (rand() % 4);
            if (!pmm_alloc(&s.p, c, align, &addr[k]))
                continue;
            if ((addr[k] / 4096) % align)
                errors++;
            for (size_t i = 0; i < c; i++)
                errors += owner[addr[k] / 4096 + i]++ != 0;
            cnt[k] = c;
            outstanding += c;
        }
        errors += s.p.free_frames != start_free - outstanding;
    }
    CHECK_U64(errors, 0);
    free(owner);
    free(s.storage);
}

int main(void)
{
    RUN(test_bitmap_ranges);
    RUN(test_bitmap_tail_bits);
    RUN(test_bitmap_runs);
    RUN(test_bitmap_differential);
    RUN(test_pmm_plan_and_init);
    RUN(test_pmm_plan_errors);
    RUN(test_pmm_plan_overlapping_map);
    RUN(test_pmm_exhaust_and_free);
    RUN(test_pmm_free_errors);
    RUN(test_pmm_contiguous);
    RUN(test_pmm_reclaim);
    RUN(test_pmm_random);
    return test_summary("pmm");
}
