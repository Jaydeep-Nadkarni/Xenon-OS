/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 MMU interface used by the generic VMM.
 *
 * Wraps the pure page-table code (arch/paging.h) with the hardware side:
 * the PAT, CR3, TLB invalidation and the NX capability. Tables are reached
 * through the direct map and new ones come from the callback given to
 * arch_mmu_init().
 */
#ifndef XENON_ARCH_MMU_H
#define XENON_ARCH_MMU_H

#include <stdbool.h>
#include <stdint.h>
#include <arch/paging.h>
#include <xenon/compiler.h>

struct arch_mmu_info {
    unsigned levels;            /* 4 or 5 */
    unsigned phys_addr_bits;    /* MAXPHYADDR */
    bool nx;                    /* EFER.NXE: the NX bit may be used */
    bool pat_reprogrammed;      /* the PAT differed from the kernel's layout */
    uint64_t pat_before;        /* IA32_PAT as the bootloader left it */
    uint64_t pat;               /* IA32_PAT after init */
};

/*
 * Program the PAT to the kernel's layout (entry 0 WB, 3 UC, 5 WC; see
 * mmu.c), record the paging depth and remember how to reach and allocate
 * table frames. Must run before any other arch_mmu_* call.
 */
void arch_mmu_init(uint64_t direct_map_offset, uint64_t (*alloc_table)(void),
                   struct arch_mmu_info *out);

uint64_t arch_mmu_current_root(void);

/* Map one page (4 KiB or 2 MiB) with generic VM_* attributes. */
enum pt_status arch_mmu_map(uint64_t root, uint64_t va, uint64_t pa, uint64_t page_size,
                            unsigned vm_flags);

/* Unmap one 4 KiB page and invalidate its TLB entry. */
enum pt_status arch_mmu_unmap(uint64_t root, uint64_t va, uint64_t *old_pa);

struct arch_mmu_lookup {
    bool present;
    uint64_t phys;
    uint64_t page_size;
    unsigned vm_flags;          /* VM_WRITE, VM_EXEC, VM_CACHE_* */
};

bool arch_mmu_translate(uint64_t root, uint64_t va, struct arch_mmu_lookup *out);

/* Load `root` into CR3 and flush every TLB entry, global ones included. */
void arch_mmu_activate(uint64_t root);

/*
 * Switch RSP to `stack_top` (16-byte aligned) and call fn(), which must
 * not return. Nothing on the old stack is used afterwards. (stack.S)
 */
XN_NORETURN void arch_run_on_stack(void *stack_top, void (*fn)(void));

#endif /* XENON_ARCH_MMU_H */
