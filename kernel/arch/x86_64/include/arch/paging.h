/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 page-table manipulation (4- and 5-level).
 *
 * Pure code: tables are reached only through env->table_virt and new ones
 * come from env->alloc_table, so the same code edits live kernel tables
 * (through the HHDM) and simulated ones in host unit tests. TLB
 * invalidation is the caller's job.
 *
 * Leaf flags are always given in 4 KiB PTE format (PAT selector in bit 7);
 * pt_map moves the PAT bit to bit 12 and sets PS for large pages.
 * Intermediate entries are created present + writable and never NX, so
 * the leaf alone decides access rights.
 */
#ifndef XENON_ARCH_PAGING_H
#define XENON_ARCH_PAGING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PTE_PRESENT     (1ull << 0)
#define PTE_WRITABLE    (1ull << 1)
#define PTE_USER        (1ull << 2)
#define PTE_PWT         (1ull << 3)
#define PTE_PCD         (1ull << 4)
#define PTE_ACCESSED    (1ull << 5)
#define PTE_DIRTY       (1ull << 6)
#define PTE_PS          (1ull << 7)     /* in PDE/PDPTE: large page */
#define PTE_PAT_4K      (1ull << 7)     /* in a 4 KiB PTE: PAT selector bit 2 */
#define PTE_GLOBAL      (1ull << 8)
#define PTE_PAT_LARGE   (1ull << 12)    /* in a large-page entry */
#define PTE_NX          (1ull << 63)
#define PTE_ADDR_MASK   0x000ffffffffff000ull

#define PT_PAGE_4K      0x1000ull
#define PT_PAGE_2M      0x200000ull
#define PT_PAGE_1G      0x40000000ull
#define PT_ENTRIES      512u

enum pt_status {
    PT_OK = 0,
    PT_ERR_NOMEM,           /* alloc_table failed */
    PT_ERR_MAPPED,          /* the slot already holds a mapping or a table */
    PT_ERR_ALIGN,           /* va/pa not aligned to the page size, or bad size */
    PT_ERR_NONCANONICAL,    /* va is not canonical for this paging depth */
    PT_ERR_NOT_MAPPED,      /* nothing to unmap */
    PT_ERR_LARGE,           /* a large page already covers va */
};

struct pt_env {
    unsigned levels;                                /* 4 or 5 */
    void *(*table_virt)(uint64_t phys, void *ctx);  /* address of a table frame */
    uint64_t (*alloc_table)(void *ctx);             /* zeroed frame, or 0 */
    void *ctx;
};

struct pt_walk {
    bool present;
    uint64_t phys;          /* translated address (valid if present) */
    uint64_t entry;         /* the leaf entry */
    uint64_t page_size;     /* 4 KiB, 2 MiB or 1 GiB */
};

/* PAT selector (0-7) -> PWT/PCD/PAT bits of a 4 KiB PTE. */
uint64_t pt_cache_bits(unsigned pat_index);

/* PAT selector encoded in a leaf entry of the given page size. */
unsigned pt_entry_pat_index(uint64_t entry, uint64_t page_size);

bool pt_canonical(unsigned levels, uint64_t va);

/* Map one page of `page_size` (4 KiB, 2 MiB or 1 GiB). */
enum pt_status pt_map(const struct pt_env *env, uint64_t root, uint64_t va, uint64_t pa,
                      uint64_t page_size, uint64_t flags);

/* Remove one 4 KiB mapping; *old_pa receives the frame it mapped. */
enum pt_status pt_unmap(const struct pt_env *env, uint64_t root, uint64_t va,
                        uint64_t *old_pa);

/* Walk the tables for va. Returns false (out->present false) if unmapped. */
bool pt_translate(const struct pt_env *env, uint64_t root, uint64_t va, struct pt_walk *out);

const char *pt_status_str(enum pt_status st);

#endif /* XENON_ARCH_PAGING_H */
