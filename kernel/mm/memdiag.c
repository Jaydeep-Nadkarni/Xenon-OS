/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — memory manager diagnostics (see xenon/memdiag.h).
 *
 * The self-test runs on the live allocators, so it also proves that the
 * kernel's page tables, direct map and kernel virtual area work on the
 * real machine. Its leak check uses one invariant: free frames plus the
 * frames held as allocator metadata (page tables, slab pages, large
 * kmalloc pages) must be the same before and after. Metadata may grow
 * (a KVA page table stays once created; a cache keeps one empty slab),
 * but nothing may disappear.
 */
#include <arch/cpu.h>
#include <xenon/clock.h>
#include <xenon/console.h>
#include <xenon/memdiag.h>
#include <xenon/mm.h>
#include <xenon/physmap.h>
#include <xenon/slab.h>
#include <xenon/string.h>
#include <xenon/units.h>
#include <xenon/vmm.h>

#define MIB (1024ull * 1024ull)

static void field(const char *name)
{
    console_set_color(THEME_DIM);
    kprintf("  %-15s", name);
    console_reset_color();
}

static size_t slab_pages(void)
{
    size_t n = 0;
    for (const struct kmem_cache *c = kmem_cache_list(); c; c = c->next)
        n += c->slabs;
    return n;
}

void memdiag_report(void)
{
    struct mm_stats m = mm_stats();
    struct vmm_stats v = vmm_stats();
    struct kmalloc_stats k = kmalloc_stats();
    char a[32], b[32];

    field("Frames");
    format_bytes(a, sizeof(a), (uint64_t)m.frames_managed * PAGE_SIZE);
    format_bytes(b, sizeof(b), (uint64_t)m.frames_free * PAGE_SIZE);
    kprintf("%zu managed (%s), %zu free (%s), %zu reclaimed from the bootloader\n",
            m.frames_managed, a, m.frames_free, b, m.frames_reclaimed);
    field("Frame bitmap");
    format_bytes(a, sizeof(a), m.bitmap_bytes);
    kprintf("%s at %p\n", a, (void *)(uintptr_t)m.bitmap_phys);
    field("Page tables");
    format_bytes(a, sizeof(a), v.direct_map_bytes);
    kprintf("%u-level, %zu frames; direct map %s (%zu x 2 MiB pages)\n", v.paging_levels,
            v.page_table_frames, a, v.direct_map_large_pages);
    field("Kernel virtual");
    kprintf("%zu of %u pages reserved, %zu mapped (%zu device/firmware), %zu areas\n",
            v.kva_pages_reserved, VMM_KVA_PAGES, v.kva_pages_mapped, v.physmap_pages, v.areas);
    field("Kernel stack");
    kprintf("%u KiB at %p, guard page below\n", KERNEL_STACK_PAGES * PAGE_SIZE / 1024,
            m.kernel_stack);
    field("Protection");
    kprintf("W^X kernel image%s; PAT WB/WC/UC%s\n", v.nx ? ", NX" : ", no NX (CPU lacks it)",
            v.pat_reprogrammed ? " (reprogrammed at boot)" : "");

    console_set_color(THEME_DIM);
    kprintf("  %-14s %6s %8s %6s %7s %10s %10s\n", "Cache", "Object", "Per slab", "Slabs",
            "In use", "Allocs", "Frees");
    console_reset_color();
    for (const struct kmem_cache *c = kmem_cache_list(); c; c = c->next)
        kprintf("  %-14s %6u %8u %6zu %7zu %10llu %10llu\n", c->name, c->object_size,
                c->capacity, c->slabs, c->in_use, (unsigned long long)c->allocs,
                (unsigned long long)c->frees);
    field("Large kmalloc");
    kprintf("%zu live, %zu pages (%llu allocs, %llu frees)\n", k.large_allocations,
            k.large_pages, (unsigned long long)k.large_allocs, (unsigned long long)k.large_frees);
}

/* ---- self-test ---- */

static unsigned errors;

#define EXPECT(cond)          \
    do {                      \
        if (!(cond))          \
            errors++;         \
    } while (0)

static void report_step(const char *name, unsigned errors_before)
{
    kprintf("  %-34s", name);
    bool ok = errors == errors_before;
    console_set_color(ok ? THEME_OK : THEME_ERROR);
    kprintf("%s\n", ok ? "ok" : "FAILED");
    console_reset_color();
}

static uint64_t pattern(uint64_t seed, size_t i)
{
    return seed ^ (i * 0x9e3779b97f4a7c15ull);
}

#define FRAME_TEST_COUNT 256u

static void test_frames(void)
{
    uint64_t *frames = kmalloc(FRAME_TEST_COUNT * sizeof(uint64_t));
    EXPECT(frames != 0);
    if (!frames)
        return;
    size_t got = 0;
    for (; got < FRAME_TEST_COUNT; got++) {
        frames[got] = page_alloc_phys(1);
        if (!frames[got])
            break;
        uint64_t *p = phys_to_virt(frames[got]);
        for (size_t w = 0; w < PAGE_SIZE / 8; w++)
            p[w] = pattern(frames[got], w);
    }
    EXPECT(got == FRAME_TEST_COUNT);
    for (size_t i = 0; i < got; i++) {
        EXPECT(frames[i] % PAGE_SIZE == 0);
        for (size_t j = 0; j < i; j++)
            EXPECT(frames[i] != frames[j]);
        const uint64_t *p = phys_to_virt(frames[i]);
        for (size_t w = 0; w < PAGE_SIZE / 8; w++)
            EXPECT(p[w] == pattern(frames[i], w));
    }
    for (size_t i = 0; i < got; i++)
        page_free_phys(frames[i], 1);
    kfree(frames);
}

static void test_contiguous(void)
{
    uint64_t phys = page_alloc_phys_aligned(512, 512);     /* 2 MiB, 2 MiB-aligned */
    EXPECT(phys != 0);
    if (!phys)
        return;
    EXPECT(phys % (2 * MIB) == 0);
    for (size_t i = 0; i < 512; i++) {
        uint64_t *p = phys_to_virt(phys + i * PAGE_SIZE);
        p[0] = pattern(phys, i);
        p[PAGE_SIZE / 8 - 1] = ~pattern(phys, i);
    }
    for (size_t i = 0; i < 512; i++) {
        const uint64_t *p = phys_to_virt(phys + i * PAGE_SIZE);
        EXPECT(p[0] == pattern(phys, i) && p[PAGE_SIZE / 8 - 1] == ~pattern(phys, i));
    }
    page_free_phys(phys, 512);
}

static void test_vmm(void)
{
    struct vmm_stats before = vmm_stats();
    uint64_t *p = vmm_alloc(4, VM_WRITE, "memtest");
    EXPECT(p != 0);
    if (!p)
        return;
    uint64_t va = (uint64_t)(uintptr_t)p;
    size_t words = 4 * PAGE_SIZE / 8;
    for (size_t i = 0; i < words; i++)
        EXPECT(p[i] == 0);                                  /* zeroed */
    for (size_t i = 0; i < words; i++)
        p[i] = pattern(va, i);
    for (size_t i = 0; i < words; i++)
        EXPECT(p[i] == pattern(va, i));
    unsigned flags = 0;
    EXPECT(vmm_translate(va, 0, &flags));
    EXPECT((flags & VM_WRITE) && !(flags & VM_EXEC));
    EXPECT(!vmm_translate(va - PAGE_SIZE, 0, 0));          /* guard page */
    vmm_free(p, 4);
    EXPECT(!vmm_translate(va, 0, 0));
    struct vmm_stats after = vmm_stats();
    EXPECT(after.kva_pages_reserved == before.kva_pages_reserved);
    EXPECT(after.kva_pages_mapped == before.kva_pages_mapped);
    EXPECT(after.areas == before.areas);
}

static void test_physmap(void)
{
    uint64_t phys = page_alloc_phys(1);
    EXPECT(phys != 0);
    if (!phys)
        return;
    uint64_t *direct = phys_to_virt(phys);
    for (size_t w = 0; w < PAGE_SIZE / 8; w++)
        direct[w] = pattern(phys, w);
    /* A second, read-only view of the same frame, starting 8 bytes in. */
    const volatile uint64_t *view = physmap_map(phys + 8, PAGE_SIZE - 8, PHYSMAP_READONLY);
    EXPECT(view != 0);
    if (view) {
        EXPECT(((uintptr_t)view & (PAGE_SIZE - 1)) == 8);
        for (size_t w = 0; w < PAGE_SIZE / 8 - 1; w++)
            EXPECT(view[w] == pattern(phys, w + 1));
        unsigned flags = 0;
        EXPECT(vmm_translate((uint64_t)(uintptr_t)view, 0, &flags));
        EXPECT(!(flags & VM_WRITE) && !(flags & VM_EXEC));
        physmap_unmap((void *)(uintptr_t)view, PAGE_SIZE - 8);
        EXPECT(!vmm_translate((uint64_t)(uintptr_t)view, 0, 0));
    }
    page_free_phys(phys, 1);
}

#define KM_COUNT 512u

static uint32_t lcg(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static size_t cache_objects_in_use(void)
{
    size_t n = 0;
    for (const struct kmem_cache *c = kmem_cache_list(); c; c = c->next)
        n += c->in_use;
    return n;
}

static void fill(uint8_t *p, size_t len, size_t tag)
{
    for (size_t i = 0; i < len; i++)
        p[i] = (uint8_t)(tag * 31 + i);
}

static bool intact(const uint8_t *p, size_t len, size_t tag)
{
    for (size_t i = 0; i < len; i++)
        if (p[i] != (uint8_t)(tag * 31 + i))
            return false;
    return true;
}

static void test_kmalloc(void)
{
    size_t objects_before = cache_objects_in_use();
    size_t large_before = kmalloc_stats().large_allocations;
    uint8_t **ptrs = kzalloc(KM_COUNT * sizeof(*ptrs));
    size_t *lens = kzalloc(KM_COUNT * sizeof(*lens));
    EXPECT(ptrs && lens);
    if (!ptrs || !lens) {
        kfree(ptrs);
        kfree(lens);
        return;
    }
    uint32_t seed = 12345;
    for (int pass = 0; pass < 2; pass++) {
        /* Pass 0 fills every slot; pass 1 refills the odd ones after freeing them. */
        for (size_t i = pass; i < KM_COUNT; i += pass + 1) {
            uint32_t r = lcg(&seed);
            size_t size = (r % 8 == 0) ? 1025 + r % 12000 : 1 + r % 1024;
            ptrs[i] = kmalloc(size);
            EXPECT(ptrs[i] != 0);
            if (!ptrs[i]) {
                lens[i] = 0;
                continue;
            }
            EXPECT((uintptr_t)ptrs[i] % 16 == 0 && ksize(ptrs[i]) >= size);
            lens[i] = size;
            fill(ptrs[i], size, i);
        }
        for (size_t i = 0; i < KM_COUNT; i++)
            EXPECT(!ptrs[i] || intact(ptrs[i], lens[i], i));
        if (pass == 0)
            for (size_t i = 1; i < KM_COUNT; i += 2) {
                kfree(ptrs[i]);
                ptrs[i] = 0;
            }
    }
    for (size_t i = KM_COUNT; i-- > 0;)
        kfree(ptrs[i]);
    kfree(ptrs);
    kfree(lens);
    EXPECT(cache_objects_in_use() == objects_before);
    EXPECT(kmalloc_stats().large_allocations == large_before);
}

static void test_cache(void)
{
    static struct kmem_cache cache;
    static bool registered;
    if (!registered) {
        EXPECT(kmem_cache_init(&cache, "memtest-200", 200, 64));
        registered = true;
    }
    void *objs[100];
    for (size_t i = 0; i < 100; i++) {
        objs[i] = kmem_cache_alloc(&cache);
        EXPECT(objs[i] != 0 && (uintptr_t)objs[i] % 64 == 0);
        if (objs[i])
            fill(objs[i], 200, i);
    }
    for (size_t i = 0; i < 100; i++) {
        EXPECT(!objs[i] || intact(objs[i], 200, i));
        kmem_cache_free(&cache, objs[i]);
    }
    EXPECT(cache.in_use == 0);
}

static size_t accounted_frames(void)
{
    return mm_stats().frames_free + mm_stats().table_frames + slab_pages() +
           kmalloc_stats().large_pages;
}

bool memdiag_selftest(void)
{
    errors = 0;
    size_t free_before = mm_stats().frames_free;
    size_t accounted_before = accounted_frames();

    static const struct {
        const char *name;
        void (*run)(void);
    } steps[] = {
        { "frames: 256 x 4 KiB, patterns", test_frames },
        { "frames: 2 MiB aligned run", test_contiguous },
        { "vmm_alloc: zeroed, RW NX, guard", test_vmm },
        { "physmap: read-only alias of RAM", test_physmap },
        { "kmalloc: 768 mixed sizes", test_kmalloc },
        { "kmem_cache: 100 x 200 B, 64-aligned", test_cache },
    };
    for (size_t i = 0; i < XN_ARRAY_SIZE(steps); i++) {
        unsigned before = errors;
        steps[i].run();
        report_step(steps[i].name, before);
    }

    unsigned before = errors;
    size_t accounted_after = accounted_frames();
    EXPECT(accounted_after == accounted_before);
    report_step("no frames leaked", before);
    kprintf("  (free frames %zu -> %zu; the difference is allocator metadata)\n", free_before,
            mm_stats().frames_free);

    console_set_color(errors ? THEME_ERROR : THEME_OK);
    if (errors)
        kprintf("memtest: FAIL (%u errors)\n", errors);
    else
        kprintf("memtest: PASS\n");
    console_reset_color();
    return errors == 0;
}

/* ---- benchmark ---- */

#define BENCH_ROUNDS 9u

/* Tenths of a nanosecond per operation (raw TSC ticks if the TSC rate is unknown). */
static uint64_t per_op(uint64_t ticks, size_t ops)
{
    uint64_t hz = clock_frequency_hz();
    if (!hz)
        return ticks * 10 / ops;
    return (uint64_t)((unsigned __int128)ticks * 10000000000ull / hz / ops);
}

static uint64_t median(uint64_t *v, size_t n)
{
    for (size_t i = 1; i < n; i++)
        for (size_t j = i; j > 0 && v[j - 1] > v[j]; j--) {
            uint64_t t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
    return v[n / 2];
}

static void print_row(const char *name, size_t batch, uint64_t *alloc, uint64_t *free_)
{
    uint64_t a = median(alloc, BENCH_ROUNDS), f = median(free_, BENCH_ROUNDS);
    kprintf("  %-24s %6zu %8llu.%llu %8llu.%llu\n", name, batch, (unsigned long long)(a / 10),
            (unsigned long long)(a % 10), (unsigned long long)(f / 10),
            (unsigned long long)(f % 10));
}

static bool bench_frames(const char *name, size_t batch, size_t count, uint64_t *slots)
{
    uint64_t alloc[BENCH_ROUNDS], free_[BENCH_ROUNDS];
    for (size_t r = 0; r < BENCH_ROUNDS; r++) {
        uint64_t t0 = arch_read_timestamp();
        for (size_t i = 0; i < batch; i++)
            slots[i] = page_alloc_phys_aligned(count, count);
        uint64_t t1 = arch_read_timestamp();
        bool ok = true;
        for (size_t i = 0; i < batch; i++) {
            if (slots[i])
                page_free_phys(slots[i], count);
            else
                ok = false;
        }
        uint64_t t2 = arch_read_timestamp();
        if (!ok)
            return false;
        alloc[r] = per_op(t1 - t0, batch);
        free_[r] = per_op(t2 - t1, batch);
    }
    print_row(name, batch, alloc, free_);
    return true;
}

static bool bench_kmalloc(const char *name, size_t batch, size_t size, void **slots)
{
    uint64_t alloc[BENCH_ROUNDS], free_[BENCH_ROUNDS];
    for (size_t r = 0; r < BENCH_ROUNDS; r++) {
        uint64_t t0 = arch_read_timestamp();
        for (size_t i = 0; i < batch; i++)
            slots[i] = kmalloc(size);
        uint64_t t1 = arch_read_timestamp();
        bool ok = true;
        for (size_t i = 0; i < batch; i++) {
            ok = ok && slots[i];
            kfree(slots[i]);
        }
        uint64_t t2 = arch_read_timestamp();
        if (!ok)
            return false;
        alloc[r] = per_op(t1 - t0, batch);
        free_[r] = per_op(t2 - t1, batch);
    }
    print_row(name, batch, alloc, free_);
    return true;
}

static bool bench_vmm(const char *name, size_t batch, size_t pages, void **slots)
{
    uint64_t alloc[BENCH_ROUNDS], free_[BENCH_ROUNDS];
    for (size_t r = 0; r < BENCH_ROUNDS; r++) {
        uint64_t t0 = arch_read_timestamp();
        for (size_t i = 0; i < batch; i++)
            slots[i] = vmm_alloc(pages, VM_WRITE, "membench");
        uint64_t t1 = arch_read_timestamp();
        bool ok = true;
        for (size_t i = 0; i < batch; i++) {
            if (slots[i])
                vmm_free(slots[i], pages);
            else
                ok = false;
        }
        uint64_t t2 = arch_read_timestamp();
        if (!ok)
            return false;
        alloc[r] = per_op(t1 - t0, batch);
        free_[r] = per_op(t2 - t1, batch);
    }
    print_row(name, batch, alloc, free_);
    return true;
}

#define BENCH_SLOTS 4096u

void memdiag_benchmark(void)
{
    void **slots = kmalloc(BENCH_SLOTS * sizeof(void *));
    if (!slots) {
        kprintf("membench: no memory for the benchmark's slot array\n");
        return;
    }
    console_set_color(THEME_DIM);
    kprintf("  %-24s %6s %10s %10s   (%s per op, median of %u rounds)\n", "Operation", "Batch",
            "alloc", "free", clock_frequency_hz() ? "ns" : "TSC ticks", BENCH_ROUNDS);
    console_reset_color();

    bool ok = bench_frames("frame 4 KiB", 4096, 1, (uint64_t *)slots) &&
              bench_frames("frames 2 MiB aligned", 32, 512, (uint64_t *)slots) &&
              bench_kmalloc("kmalloc 16", 4096, 16, slots) &&
              bench_kmalloc("kmalloc 64", 4096, 64, slots) &&
              bench_kmalloc("kmalloc 256", 4096, 256, slots) &&
              bench_kmalloc("kmalloc 1024", 4096, 1024, slots) &&
              bench_kmalloc("kmalloc 4000 (pages)", 1024, 4000, slots) &&
              bench_vmm("vmm_alloc 16 pages", 16, 16, slots);
    kfree(slots);
    if (!ok)
        kprintf("membench: an allocation failed; results incomplete\n");
    kprintf("membench: done (%s build; interrupts enabled; timer ticks included)\n",
            XENON_DEBUG ? "debug" : "release");
}
