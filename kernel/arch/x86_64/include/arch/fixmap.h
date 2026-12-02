/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — set up the fixed physical-mapping window (see fixmap.c).
 */
#ifndef XENON_ARCH_FIXMAP_H
#define XENON_ARCH_FIXMAP_H

#include <xenon/bootinfo.h>

/*
 * Install the window's page tables into the bootloader's paging hierarchy.
 * Panics if the PAT layout is unexpected or the window's address range is
 * already in use. Must run before any physmap_map() call.
 */
void fixmap_init(const struct boot_info *bi, unsigned paging_levels, unsigned phys_addr_bits);

#endif /* XENON_ARCH_FIXMAP_H */
