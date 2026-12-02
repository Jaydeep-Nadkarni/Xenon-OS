/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — physical memory map model and validation.
 *
 * Bootloader-independent: boot code converts the bootloader's map into
 * memmap_region entries. memmap_analyze() is pure (host-testable).
 */
#ifndef XENON_MEMMAP_H
#define XENON_MEMMAP_H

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

#endif /* XENON_MEMMAP_H */
