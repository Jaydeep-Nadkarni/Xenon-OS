/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — mapping physical ranges into the kernel's address space.
 *
 * Under Limine base revision 6 the HHDM covers only memory-map regions, not
 * device MMIO (local APIC, I/O APIC) or firmware tables that sit in
 * reserved memory. Until the virtual memory manager exists (V0.3), the
 * architecture provides a small fixed window of 4 KiB slots for these.
 *
 * Mappings are never executable. They are intended for boot-time discovery
 * and a handful of long-lived device registers, not for general use.
 */
#ifndef XENON_PHYSMAP_H
#define XENON_PHYSMAP_H

#include <stddef.h>
#include <stdint.h>

enum physmap_kind {
    PHYSMAP_MMIO,       /* device registers: uncached, read/write */
    PHYSMAP_READONLY,   /* firmware tables: cached, read-only */
};

/*
 * Map [phys, phys + size). Returns the virtual address corresponding to
 * `phys` (the offset within the page is preserved), or NULL if the window
 * is full, size is 0, or the range overflows / exceeds the physical
 * address width.
 */
void *physmap_map(uint64_t phys, size_t size, enum physmap_kind kind);

/* Release a mapping made by physmap_map with the same size. */
void physmap_unmap(void *virt, size_t size);

/* Slots (4 KiB pages) in use and in total, for diagnostics. */
size_t physmap_slots_used(void);
size_t physmap_slots_total(void);

#endif /* XENON_PHYSMAP_H */
