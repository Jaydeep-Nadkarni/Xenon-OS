/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — mapping physical ranges into the kernel's address space.
 *
 * The direct map covers RAM only, not device MMIO (local APIC, I/O APIC)
 * or firmware tables in reserved memory. The VMM maps those on request in
 * the kernel virtual area (mm/vmm.c), page by page.
 *
 * Mappings are never executable. Each one costs kernel virtual pages
 * until it is unmapped, so map what is needed and release it.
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
 * `phys` (the offset within the page is preserved), or NULL if virtual
 * space or page-table memory runs out, size is 0, or the range overflows
 * or exceeds the physical address width. Panics if called before the VMM
 * is up.
 */
void *physmap_map(uint64_t phys, size_t size, enum physmap_kind kind);

/* Release a mapping made by physmap_map with the same size. */
void physmap_unmap(void *virt, size_t size);

#endif /* XENON_PHYSMAP_H */
