/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — physical memory map model and validation.
 *
 * Bootloader-independent: boot code converts the bootloader's map into
 * memmap_region entries. memmap_analyze() is pure (host-testable).
 */
#ifndef XENON_MEMMAP_H
#define XENON_MEMMAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum memmap_type {
    MEM_USABLE = 0,
    MEM_RESERVED,
    MEM_ACPI_RECLAIMABLE,
    MEM_ACPI_NVS,
    MEM_BAD,
    MEM_BOOTLOADER_RECLAIMABLE,
    MEM_KERNEL_AND_MODULES,
    MEM_FRAMEBUFFER,
    MEM_RESERVED_MAPPED,
    MEM_UNKNOWN,
    MEM_TYPE_COUNT
};

struct memmap_region {
    uint64_t base;
    uint64_t length;
    uint32_t type;      /* enum memmap_type */
};

struct memmap_summary {
    size_t count;
    uint64_t bytes_by_type[MEM_TYPE_COUNT];
    uint64_t highest_end;       /* highest (base + length) of any region */
    uint32_t zero_length;       /* regions with length 0 */
    uint32_t unsorted;          /* regions whose base is below the previous base */
    uint32_t overlaps;          /* regions overlapping the previous one */
    uint32_t misaligned;        /* usable/reclaimable regions not 4 KiB aligned */
};

enum memmap_status {
    MEMMAP_OK = 0,
    MEMMAP_ERR_EMPTY,           /* no regions at all */
    MEMMAP_ERR_OVERFLOW,        /* base + length wraps past 2^64 */
};

/*
 * Validate and summarise `n` regions. Fatal problems return an error and set
 * *bad_index; recoverable anomalies are counted in the summary.
 */
enum memmap_status memmap_analyze(const struct memmap_region *regions, size_t n,
                                  struct memmap_summary *out, size_t *bad_index);

const char *memmap_type_name(uint32_t type);

/* Type masks for the queries below: bit t selects regions of type t. */
#define MEMMAP_TYPE_BIT(t) (1u << (t))

/*
 * Memory backed by RAM, which a device (MMIO) mapping must never alias: a
 * writable uncached alias of RAM would bypass W^X and mix memory types,
 * which the SDM leaves undefined.
 */
#define MEMMAP_RAM_TYPES                                                        \
    (MEMMAP_TYPE_BIT(MEM_USABLE) | MEMMAP_TYPE_BIT(MEM_ACPI_RECLAIMABLE) |      \
     MEMMAP_TYPE_BIT(MEM_ACPI_NVS) | MEMMAP_TYPE_BIT(MEM_BOOTLOADER_RECLAIMABLE) | \
     MEMMAP_TYPE_BIT(MEM_KERNEL_AND_MODULES) | MEMMAP_TYPE_BIT(MEM_FRAMEBUFFER))

/*
 * True if [base, base + size) shares at least one byte with a region whose
 * type is in `type_mask`. size 0 never overlaps; a range running past 2^64
 * is clipped there. Regions of type >= 32 never match.
 */
bool memmap_overlaps(const struct memmap_region *regions, size_t n, uint64_t base,
                     uint64_t size, uint32_t type_mask);

/*
 * Find the first stretch of [*start, end) that no region of a type in
 * `block_mask` touches. Blocking regions are widened outward to `align` (a
 * power of two), so with an aligned *start the stretch is aligned too. On
 * success *start is the stretch's first byte and *stop its end (<= end).
 * Returns false when nothing of [*start, end) is clear.
 *
 * Callers walk a range with: while (memmap_next_clear(.., &cur, end, &stop))
 * { use [cur, stop); cur = stop; }
 */
bool memmap_next_clear(const struct memmap_region *regions, size_t n, uint32_t block_mask,
                       uint64_t align, uint64_t *start, uint64_t end, uint64_t *stop);

#endif /* XENON_MEMMAP_H */
