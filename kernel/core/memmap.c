/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — memory map validation and summary (pure logic).
 */
#include <stdbool.h>
#include <xenon/memmap.h>
#include <xenon/string.h>

#define PAGE_MASK 0xFFFull

const char *memmap_type_name(uint32_t type)
{
    switch (type) {
    case MEM_USABLE:                 return "Usable";
    case MEM_RESERVED:               return "Reserved";
    case MEM_ACPI_RECLAIMABLE:       return "ACPI reclaimable";
    case MEM_ACPI_NVS:               return "ACPI NVS";
    case MEM_BAD:                    return "Bad memory";
    case MEM_BOOTLOADER_RECLAIMABLE: return "Bootloader reclaimable";
    case MEM_KERNEL_AND_MODULES:     return "Kernel and modules";
    case MEM_FRAMEBUFFER:            return "Framebuffer";
    case MEM_RESERVED_MAPPED:        return "Reserved (mapped)";
    default:                         return "Unknown";
    }
}

enum memmap_status memmap_analyze(const struct memmap_region *regions, size_t n,
                                  struct memmap_summary *out, size_t *bad_index)
{
    memset(out, 0, sizeof(*out));
    out->count = n;
    if (n == 0)
        return MEMMAP_ERR_EMPTY;

    uint64_t prev_base = 0, prev_end = 0;
    for (size_t i = 0; i < n; i++) {
        const struct memmap_region *r = &regions[i];
        if (r->length > UINT64_MAX - r->base) {
            if (bad_index)
                *bad_index = i;
            return MEMMAP_ERR_OVERFLOW;
        }
        uint64_t end = r->base + r->length;
        uint32_t type = r->type < MEM_UNKNOWN ? r->type : MEM_UNKNOWN;

        /* Per-type totals cannot overflow: regions are disjoint in a sane
         * map, but guard against a hostile one anyway (saturate). */
        uint64_t *total = &out->bytes_by_type[type];
        *total = r->length > UINT64_MAX - *total ? UINT64_MAX : *total + r->length;

        if (end > out->highest_end)
            out->highest_end = end;
        if (r->length == 0)
            out->zero_length++;
        if ((type == MEM_USABLE || type == MEM_BOOTLOADER_RECLAIMABLE) &&
            ((r->base & PAGE_MASK) || (r->length & PAGE_MASK)))
            out->misaligned++;
        if (i > 0) {
            if (r->base < prev_base)
                out->unsorted++;
            else if (r->base < prev_end)
                out->overlaps++;
        }
        prev_base = r->base;
        prev_end = end;
    }
    return MEMMAP_OK;
}
