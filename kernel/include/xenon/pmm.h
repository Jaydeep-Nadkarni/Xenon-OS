/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — physical frame allocator core.
 *
 * One bit per 4 KiB frame, from physical address 0 up to the end of the
 * highest allocatable region (usable or bootloader-reclaimable). A set bit
 * means "not free": allocated, reserved, or not RAM.
 *
 * Why a bitmap: it costs 1 bit per frame (32 KiB per GiB), finds
 * contiguous and aligned runs, and makes a double free detectable. A
 * "next free" hint keeps single-frame allocation close to O(1) in the
 * common case. See docs/decisions/0005-memory-management.md.
 *
 * This file is pure: it never touches hardware or physical memory except
 * through the bitmap storage the caller provides, so it is host-tested.
 * The kernel wrapper (mm.c) adds locking policy, panics and the HHDM.
 */
#ifndef XENON_PMM_H
#define XENON_PMM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xenon/memmap.h>

#define PMM_FRAME_SIZE 4096u
#define PMM_FRAME_SHIFT 12u

enum pmm_status {
    PMM_OK = 0,
    PMM_ERR_NO_USABLE,      /* the map has no usable frame at all */
    PMM_ERR_NO_ROOM,        /* no usable region can hold the bitmap */
    PMM_ERR_RANGE,          /* address outside the tracked frames */
    PMM_ERR_ALIGN,          /* address not frame-aligned, or count 0 */
    PMM_ERR_NOT_ALLOCATED,  /* double free, or freeing a free frame */
    PMM_ERR_NOT_RAM,        /* strict mode: frame is not allocatable RAM */
};

/* Where the bitmap goes and how big it is; computed by pmm_plan(). */
struct pmm_layout {
    size_t frames;          /* frames tracked: [0, frames) */
    size_t bitmap_bytes;    /* storage needed, a multiple of 8 */
    uint64_t bitmap_phys;   /* frame-aligned, inside a usable region */
};

struct pmm {
    uint64_t *bitmap;
    size_t frames;
    size_t free_frames;
    size_t managed_frames;  /* frames the allocator may ever hand out */
    size_t reclaimed_frames;
    size_t hint;            /* invariant: no free frame below this index */
    uint64_t bitmap_phys;
    size_t bitmap_frames;
    /*
     * Strict mode re-checks each freed range against the memory map. It
     * costs a scan of the map per free, so the kernel enables it in debug
     * builds only.
     */
    bool strict;
    const struct memmap_region *regions;
    size_t region_count;
    uint32_t allowed_types; /* bit mask of memmap types that may be freed */
};

/*
 * Plan the allocator for `n` regions. Frames at or above `phys_limit`
 * (1 << MAXPHYADDR) are ignored. Picks the first usable region at or above
 * 1 MiB that can hold the bitmap, falling back to any usable region.
 */
enum pmm_status pmm_plan(const struct memmap_region *regions, size_t n, uint64_t phys_limit,
                         struct pmm_layout *out);

/*
 * Initialise from the plan. `storage` is where the caller can write the
 * bitmap (the kernel passes the HHDM address of layout->bitmap_phys).
 * Usable frames become free, except frame 0 (so physical address 0 can
 * mean "no frame") and the bitmap's own frames. Any frame touched by a
 * non-usable region stays reserved, even if a usable region overlaps it.
 * Bootloader-reclaimable memory stays reserved until pmm_reclaim().
 */
void pmm_init(struct pmm *p, const struct pmm_layout *layout, uint64_t *storage,
              const struct memmap_region *regions, size_t n);

/*
 * Allocate `count` contiguous frames whose first frame number is a
 * multiple of `align_frames` (a power of two). Returns false when no such
 * run exists. Frames are not zeroed.
 */
bool pmm_alloc(struct pmm *p, size_t count, size_t align_frames, uint64_t *phys_out);

/* Free frames from pmm_alloc. Nothing is changed unless PMM_OK is returned. */
enum pmm_status pmm_free(struct pmm *p, uint64_t phys, size_t count);

/*
 * Release every frame of regions of `type` (normally
 * MEM_BOOTLOADER_RECLAIMABLE) that no other region, frame 0 or the bitmap
 * also covers. Returns the number of frames that became free. Call it once,
 * after nothing references that memory any more.
 */
size_t pmm_reclaim(struct pmm *p, const struct memmap_region *regions, size_t n,
                   uint32_t type);

/* True if the frame containing `phys` is tracked and not free. */
bool pmm_frame_used(const struct pmm *p, uint64_t phys);

const char *pmm_status_str(enum pmm_status st);

#endif /* XENON_PMM_H */
