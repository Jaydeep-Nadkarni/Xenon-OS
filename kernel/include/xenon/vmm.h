/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel virtual memory.
 *
 * The kernel owns one set of page tables, built at boot by vmm_init():
 *
 *   direct map (HHDM)   hhdm + phys for every usable and bootloader-
 *                       reclaimable frame (RW, NX, write-back), plus the
 *                       framebuffer (RW, NX, write-combining)
 *   kernel image        0xffffffff80000000: text R-X, rodata R--,
 *                       data/bss RW- (W^X)
 *   kernel virtual area 0xffffffffc0000000, 256 MiB: page-granular
 *                       allocations (vmm_alloc, with a guard page) and
 *                       device/firmware mappings (physmap_map)
 *
 * Nothing is mapped in the lower half. None of this is interrupt-safe or
 * SMP-safe yet: callers run in normal context on the boot CPU.
 */
#ifndef XENON_VMM_H
#define XENON_VMM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xenon/bootinfo.h>

/* Mapping attributes. Readable is implied. */
#define VM_WRITE        (1u << 0)
#define VM_EXEC         (1u << 1)
#define VM_CACHE_SHIFT  4
#define VM_CACHE_MASK   (3u << VM_CACHE_SHIFT)
#define VM_CACHE_WB     (0u << VM_CACHE_SHIFT)  /* normal memory */
#define VM_CACHE_WC     (1u << VM_CACHE_SHIFT)  /* framebuffers */
#define VM_CACHE_UC     (2u << VM_CACHE_SHIFT)  /* device registers */
#define VM_CACHE_OTHER  (3u << VM_CACHE_SHIFT)  /* reported only: a type the kernel never sets */

#define VMM_KVA_BASE    0xffffffffc0000000ull
#define VMM_KVA_PAGES   65536u                  /* 256 MiB */

struct vmm_stats {
    unsigned paging_levels;
    uint64_t direct_map_bytes;      /* RAM + framebuffer mapped in the HHDM */
    size_t direct_map_large_pages;  /* 2 MiB pages among them */
    size_t page_table_frames;       /* frames used by the kernel's page tables */
    size_t kva_pages_reserved;      /* includes guard pages */
    size_t kva_pages_mapped;
    size_t physmap_pages;
    size_t areas;                   /* live vmm_alloc areas */
    bool pat_reprogrammed;
    uint64_t pat_before;            /* IA32_PAT as the bootloader left it */
    bool nx;
};

/*
 * Build the kernel page tables and switch CR3 to them. Panics if the
 * kernel image or the current stack would not map to the same physical
 * memory afterwards.
 */
void vmm_init(const struct boot_info *bi);

/*
 * Allocate `pages` zeroed pages of kernel virtual memory backed by
 * (not necessarily contiguous) frames, with one unmapped guard page below
 * them. `tag` names the area in fault reports and must be a string
 * literal. Returns NULL if virtual space, area slots or frames run out.
 */
void *vmm_alloc(size_t pages, unsigned vm_flags, const char *tag);

/* Release an area from vmm_alloc; panics if (va, pages) is not one. */
void vmm_free(void *va, size_t pages);

/*
 * Describe what the kernel knows about `addr`: which region it is in and,
 * if mapped, the page size, frame and attributes. Safe to call from an
 * exception handler. Returns the length written (always NUL-terminated).
 */
size_t vmm_describe(uint64_t addr, char *buf, size_t size);

/* Current translation of `va`; false if it is not mapped. */
bool vmm_translate(uint64_t va, uint64_t *phys, unsigned *vm_flags);

/* True if the framebuffer is mapped (vmm_init found sane geometry). */
bool vmm_framebuffer_mapped(void);

struct vmm_stats vmm_stats(void);

#endif /* XENON_VMM_H */
