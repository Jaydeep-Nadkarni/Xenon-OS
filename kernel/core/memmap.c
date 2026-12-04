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

static bool type_in(uint32_t type, uint32_t mask)
{
    return type < 32 && ((mask >> type) & 1u);
}

/* base + length, clipped at 2^64 - 1 (the map may not be validated yet). */
static uint64_t region_end(const struct memmap_region *r)
{
    return r->length > UINT64_MAX - r->base ? UINT64_MAX : r->base + r->length;
}

bool memmap_overlaps(const struct memmap_region *regions, size_t n, uint64_t base,
                     uint64_t size, uint32_t type_mask)
{
    if (size == 0)
        return false;
    uint64_t end = size > UINT64_MAX - base ? UINT64_MAX : base + size;
    for (size_t i = 0; i < n; i++) {
        const struct memmap_region *r = &regions[i];
        if (r->length != 0 && type_in(r->type, type_mask) && base < region_end(r) &&
            r->base < end)
            return true;
    }
    return false;
}

bool memmap_next_clear(const struct memmap_region *regions, size_t n, uint32_t block_mask,
                       uint64_t align, uint64_t *start, uint64_t end, uint64_t *stop)
{
    if (align == 0 || (align & (align - 1)) != 0)
        return false;
    uint64_t cur = *start;
    /* Each pass either finds a clear stretch or moves cur strictly forward. */
    while (cur < end) {
        uint64_t skip_to = cur, next = end;
        for (size_t i = 0; i < n; i++) {
            const struct memmap_region *r = &regions[i];
            if (r->length == 0 || !type_in(r->type, block_mask))
                continue;
            uint64_t lo = r->base & ~(align - 1);
            uint64_t e = region_end(r);
            uint64_t hi = e > UINT64_MAX - (align - 1) ? UINT64_MAX
                                                       : (e + align - 1) & ~(align - 1);
            if (lo <= cur && cur < hi) {
                if (hi > skip_to)
                    skip_to = hi;
            } else if (lo > cur && lo < next) {
                next = lo;
            }
        }
        if (skip_to > cur) {
            cur = skip_to;
            continue;
        }
        *start = cur;
        *stop = next;
        return true;
    }
    return false;
}
