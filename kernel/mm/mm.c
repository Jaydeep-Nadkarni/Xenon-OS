/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — memory management bring-up and the page-level API.
 *
 * Owns the single frame allocator instance. The bitmap is written through
 * the bootloader's direct map before the kernel page tables exist; that
 * is valid because the bitmap sits in usable memory, which both the
 * bootloader's and the kernel's direct maps cover at the same addresses.
 */
#include <arch/cpu.h>
#include <arch/mmu.h>
#include <xenon/bitmap.h>
#include <xenon/bootinfo.h>
#include <xenon/log.h>
#include <xenon/mm.h>
#include <xenon/panic.h>
#include <xenon/slab.h>
#include <xenon/string.h>
#include <xenon/units.h>
#include <xenon/vmm.h>

/* Debug builds poison reclaimed bootloader memory so a stale reference faults loudly. */
#define RECLAIM_POISON 0xa5

static struct pmm pmm;
static uint64_t hhdm;
static size_t table_frames;
static void *kernel_stack;
static bool reclaimed;

void *phys_to_virt(uint64_t phys)
{
    return (void *)(uintptr_t)(hhdm + phys);
}

uint64_t virt_to_phys(const void *p)
{
    uint64_t v = (uint64_t)(uintptr_t)p;
    if (v < hhdm)
        panic("virt_to_phys(%p): not a direct-map address", p);
    return v - hhdm;
}

uint64_t mm_direct_map_offset(void)
{
    return hhdm;
}

uint64_t page_alloc_phys_aligned(size_t count, size_t align_frames)
{
    uint64_t phys;
    return pmm_alloc(&pmm, count, align_frames, &phys) ? phys : 0;
}

uint64_t page_alloc_phys(size_t count)
{
    return page_alloc_phys_aligned(count, 1);
}

void page_free_phys(uint64_t phys, size_t count)
{
    enum pmm_status st = pmm_free(&pmm, phys, count);
    if (st != PMM_OK)
        panic("page_free_phys(%p, %zu): %s", (void *)(uintptr_t)phys, count,
              pmm_status_str(st));
}

void *page_alloc(size_t count)
{
    uint64_t phys = page_alloc_phys(count);
    return phys ? phys_to_virt(phys) : 0;
}

void page_free(void *virt, size_t count)
{
    page_free_phys(virt_to_phys(virt), count);
}

uint64_t mm_alloc_table_frame(void)
{
    uint64_t phys = page_alloc_phys(1);
    if (phys) {
        memset(phys_to_virt(phys), 0, PAGE_SIZE);
        table_frames++;
    }
    return phys;
}

/* ---- slab page source ---- */

static void *slab_page_alloc(size_t count, void *ctx)
{
    (void)ctx;
    return page_alloc(count);
}

static void slab_page_free(void *p, size_t count, void *ctx)
{
    (void)ctx;
    page_free(p, count);
}

static void slab_fault(const char *what, const void *ptr, void *ctx)
{
    (void)ctx;
    panic("heap: %s (%p)", what, ptr);
}

static const struct slab_page_source page_source = {
    .alloc_pages = slab_page_alloc,
    .free_pages = slab_page_free,
    .fault = slab_fault,
    .debug = XENON_DEBUG,
};

/* ---- bring-up ---- */

void mm_init(void)
{
    const struct boot_info *bi = bootinfo();
    hhdm = bi->hhdm_offset;

    struct cpu_info cpu;
    arch_cpu_identify(&cpu);
    struct pmm_layout layout;
    enum pmm_status st = pmm_plan(bi->memmap, bi->memmap_count, 1ull << cpu.phys_addr_bits,
                                  &layout);
    if (st != PMM_OK)
        panic("frame allocator: %s", pmm_status_str(st));
    pmm_init(&pmm, &layout, phys_to_virt(layout.bitmap_phys), bi->memmap, bi->memmap_count);
    pmm.strict = XENON_DEBUG;

    char managed[32], free_bytes[32], bitmap[32];
    format_bytes(managed, sizeof(managed), (uint64_t)pmm.managed_frames * PAGE_SIZE);
    format_bytes(free_bytes, sizeof(free_bytes), (uint64_t)pmm.free_frames * PAGE_SIZE);
    format_bytes(bitmap, sizeof(bitmap), layout.bitmap_bytes);
    log_info("Frame allocator: %s managed, %s free (bitmap %s at %p)", managed, free_bytes,
             bitmap, (void *)(uintptr_t)layout.bitmap_phys);

    vmm_init(bi);

    slab_init(&page_source);
    log_info("Heap: slab allocator ready (%u size classes, %u-%u bytes; larger sizes use whole pages)",
             SLAB_CLASS_COUNT, SLAB_MIN_SIZE, SLAB_MAX_SIZE);
}

void mm_run_on_kernel_stack(void (*fn)(void))
{
    kernel_stack = vmm_alloc(KERNEL_STACK_PAGES, VM_WRITE, "kernel stack");
    if (!kernel_stack)
        panic("no memory for the kernel stack");
    log_info("Kernel stack: %u KiB at %p, guard page below", KERNEL_STACK_PAGES * PAGE_SIZE / 1024,
             kernel_stack);
    arch_run_on_stack((char *)kernel_stack + KERNEL_STACK_PAGES * PAGE_SIZE, fn);
}

void mm_reclaim_bootloader(void)
{
    if (reclaimed)
        panic("bootloader memory reclaimed twice");
    reclaimed = true;
    const struct boot_info *bi = bootinfo();
    size_t freed = pmm_reclaim(&pmm, bi->memmap, bi->memmap_count, MEM_BOOTLOADER_RECLAIMABLE);

#if XENON_DEBUG
    for (size_t i = 0; i < bi->memmap_count; i++) {
        const struct memmap_region *r = &bi->memmap[i];
        if (r->type != MEM_BOOTLOADER_RECLAIMABLE)
            continue;
        for (uint64_t pa = (r->base + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
             pa + PAGE_SIZE <= r->base + r->length; pa += PAGE_SIZE)
            if (!pmm_frame_used(&pmm, pa))
                memset(phys_to_virt(pa), RECLAIM_POISON, PAGE_SIZE);
    }
#endif

    char bytes[32];
    format_bytes(bytes, sizeof(bytes), (uint64_t)freed * PAGE_SIZE);
    log_info("Reclaimed %s of bootloader memory (%zu frames)", bytes, freed);
}

struct mm_stats mm_stats(void)
{
    return (struct mm_stats){
        .frames_managed = pmm.managed_frames,
        .frames_free = pmm.free_frames,
        .frames_reclaimed = pmm.reclaimed_frames,
        .bitmap_bytes = bitmap_words(pmm.frames) * sizeof(uint64_t),
        .bitmap_phys = pmm.bitmap_phys,
        .table_frames = table_frames,
        .kernel_stack = kernel_stack,
    };
}

const struct pmm *mm_pmm(void)
{
    return &pmm;
}
