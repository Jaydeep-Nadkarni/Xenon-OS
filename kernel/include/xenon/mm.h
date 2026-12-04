/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — memory management entry points and the page-level API.
 *
 * Boot sequence (kernel_main):
 *   mm_init()                 frame allocator, kernel page tables, heap
 *   mm_run_on_kernel_stack()  leave the bootloader's stack for a guarded one
 *   mm_reclaim_bootloader()   hand bootloader memory to the frame allocator
 *
 * Page allocations return frames reachable through the direct map. None
 * of these functions may be called from an interrupt handler, and none is
 * SMP-safe yet (V0.4 adds locking).
 */
#ifndef XENON_MM_H
#define XENON_MM_H

#include <stddef.h>
#include <stdint.h>
#include <xenon/compiler.h>
#include <xenon/pmm.h>

#define PAGE_SIZE           4096u
#define KERNEL_STACK_PAGES  16u         /* 64 KiB */

void mm_init(void);

/* Allocate the kernel stack (with a guard page) and continue on it in fn. */
XN_NORETURN void mm_run_on_kernel_stack(void (*fn)(void));

/* Free bootloader-reclaimable memory. Call once nothing references it. */
void mm_reclaim_bootloader(void);

/*
 * Contiguous physical frames. Return 0 when memory is exhausted (frame 0
 * is never handed out, so 0 is not a valid result). Not zeroed.
 */
uint64_t page_alloc_phys(size_t count);
uint64_t page_alloc_phys_aligned(size_t count, size_t align_frames);

/* Panics on a double free or an address the allocator never handed out. */
void page_free_phys(uint64_t phys, size_t count);

/* The same, through the direct map. NULL when memory is exhausted. */
void *page_alloc(size_t count);
void page_free(void *virt, size_t count);

void *phys_to_virt(uint64_t phys);
uint64_t virt_to_phys(const void *direct_mapped);   /* direct-map addresses only */
uint64_t mm_direct_map_offset(void);

/* A zeroed frame for a page table; counted in the VMM statistics. */
uint64_t mm_alloc_table_frame(void);

struct mm_stats {
    size_t frames_managed;      /* frames the allocator may hand out */
    size_t frames_free;
    size_t frames_reclaimed;    /* from bootloader memory */
    size_t bitmap_bytes;
    uint64_t bitmap_phys;
    size_t table_frames;
    void *kernel_stack;         /* lowest address; the guard page is below */
};

struct mm_stats mm_stats(void);

/* Read-only view of the frame allocator, for diagnostics and tests. */
const struct pmm *mm_pmm(void);

#endif /* XENON_MM_H */
