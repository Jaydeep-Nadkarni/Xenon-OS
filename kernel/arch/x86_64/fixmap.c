/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — fixed physical-mapping window (implements xenon/physmap.h).
 *
 * A 2 MiB window at 0xffffffffc0000000 (PML4[511] -> PDPT[511] -> PD[0] ->
 * one page table) holds up to 512 4 KiB mappings of physical ranges that
 * the HHDM does not cover: LAPIC/IOAPIC registers and ACPI tables.
 *
 * Limine maps the kernel at 0xffffffff80000000, which is PDPT[510] of the
 * same PDPT; PDPT[511] is expected to be empty and is checked, not assumed.
 * The PD and PT come from page-aligned static storage in the kernel image;
 * their physical addresses follow from the kernel's physical load base.
 * Limine's own page tables are in bootloader-reclaimable memory, which the
 * HHDM maps, so they are edited through the HHDM.
 *
 * This is a bring-up mechanism with no locking (one CPU, boot time and
 * interrupt-free callers). The virtual memory manager (V0.3) replaces it.
 *
 * Caching: MMIO uses PCD|PWT (PAT entry 3) and firmware tables use PAT
 * entry 0. Both entries are verified against IA32_PAT at init instead of
 * assuming the power-on PAT layout.
 */
#include <stdint.h>
#include <arch/cpu.h>
#include <arch/fixmap.h>
#include <xenon/compiler.h>
#include <xenon/panic.h>
#include <xenon/physmap.h>
#include <xenon/string.h>

#define PAGE_SIZE        4096u
#define PTE_PRESENT      (1ull << 0)
#define PTE_WRITABLE     (1ull << 1)
#define PTE_PWT          (1ull << 3)
#define PTE_PCD          (1ull << 4)
#define PTE_HUGE         (1ull << 7)
#define PTE_NX           (1ull << 63)
#define PTE_ADDR_MASK    0x000FFFFFFFFFF000ull

#define FIXMAP_BASE      0xffffffffc0000000ull
#define FIXMAP_SLOTS     512u

#define MSR_PAT          0x277u
#define PAT_UC           0x00u
#define PAT_WB           0x06u

static XN_ALIGNED(PAGE_SIZE) uint64_t fixmap_pd[512];
static XN_ALIGNED(PAGE_SIZE) uint64_t fixmap_pt[512];
static uint64_t slot_bitmap[FIXMAP_SLOTS / 64];
static size_t slots_used;
static uint64_t phys_limit;     /* 1 << MAXPHYADDR */
static bool ready;

static uint64_t kernel_virt_to_phys(const void *p, const struct boot_info *bi)
{
    return (uint64_t)(uintptr_t)p - bi->kernel_virt_base + bi->kernel_phys_base;
}

static uint64_t *table_at(uint64_t phys, uint64_t hhdm)
{
    return (uint64_t *)(uintptr_t)(hhdm + phys);
}

void fixmap_init(const struct boot_info *bi, unsigned paging_levels, unsigned phys_addr_bits)
{
    if (!bi->has_kernel_address)
        panic("physical-mapping window needs the kernel's physical base (not reported)");

    uint64_t pat = arch_rdmsr(MSR_PAT);
    if ((pat & 0xff) != PAT_WB || ((pat >> 24) & 0xff) != PAT_UC)
        panic("unexpected PAT layout 0x%016llx (need entry 0 = WB, entry 3 = UC)",
              (unsigned long long)pat);

    /* Walk from the top level down to the PDPT covering FIXMAP_BASE. */
    uint64_t *table = table_at(arch_read_cr3() & PTE_ADDR_MASK, bi->hhdm_offset);
    for (unsigned level = paging_levels; level > 3; level--) {
        unsigned index = (unsigned)((FIXMAP_BASE >> (12 + 9 * (level - 1))) & 511);
        uint64_t e = table[index];
        if (!(e & PTE_PRESENT) || (e & PTE_HUGE))
            panic("no page table for the kernel half at level %u (entry 0x%llx)", level,
                  (unsigned long long)e);
        table = table_at(e & PTE_ADDR_MASK, bi->hhdm_offset);
    }
    unsigned pdpt_index = (unsigned)((FIXMAP_BASE >> 30) & 511);
    if (table[pdpt_index] & PTE_PRESENT)
        panic("physical-mapping window 0x%llx is already mapped",
              (unsigned long long)FIXMAP_BASE);

    memset(fixmap_pd, 0, sizeof(fixmap_pd));
    memset(fixmap_pt, 0, sizeof(fixmap_pt));
    fixmap_pd[0] = kernel_virt_to_phys(fixmap_pt, bi) | PTE_PRESENT | PTE_WRITABLE;
    table[pdpt_index] = kernel_virt_to_phys(fixmap_pd, bi) | PTE_PRESENT | PTE_WRITABLE;

    phys_limit = 1ull << phys_addr_bits;
    ready = true;
}

/* First run of `count` free slots, or FIXMAP_SLOTS if none. */
static size_t find_free(size_t count)
{
    size_t run = 0;
    for (size_t i = 0; i < FIXMAP_SLOTS; i++) {
        bool used = slot_bitmap[i / 64] & (1ull << (i % 64));
        run = used ? 0 : run + 1;
        if (run == count)
            return i + 1 - count;
    }
    return FIXMAP_SLOTS;
}

static void set_slot(size_t i, bool used)
{
    if (used)
        slot_bitmap[i / 64] |= 1ull << (i % 64);
    else
        slot_bitmap[i / 64] &= ~(1ull << (i % 64));
}

void *physmap_map(uint64_t phys, size_t size, enum physmap_kind kind)
{
    if (!ready)
        panic("physmap_map called before fixmap_init");
    if (size == 0 || size > FIXMAP_SLOTS * PAGE_SIZE || phys >= phys_limit ||
        size > phys_limit - phys)
        return 0;
    uint64_t first = phys & ~(uint64_t)(PAGE_SIZE - 1);
    size_t pages = (size_t)(((phys - first) + size + PAGE_SIZE - 1) / PAGE_SIZE);
    size_t slot = find_free(pages);
    if (slot == FIXMAP_SLOTS)
        return 0;

    uint64_t flags = PTE_PRESENT | PTE_NX;
    if (kind == PHYSMAP_MMIO)
        flags |= PTE_WRITABLE | PTE_PCD | PTE_PWT;
    for (size_t i = 0; i < pages; i++) {
        fixmap_pt[slot + i] = (first + i * PAGE_SIZE) | flags;
        set_slot(slot + i, true);
        arch_invlpg((void *)(uintptr_t)(FIXMAP_BASE + (slot + i) * PAGE_SIZE));
    }
    slots_used += pages;
    return (void *)(uintptr_t)(FIXMAP_BASE + slot * PAGE_SIZE + (phys - first));
}

void physmap_unmap(void *virt, size_t size)
{
    uint64_t v = (uint64_t)(uintptr_t)virt;
    if (v < FIXMAP_BASE || v >= FIXMAP_BASE + FIXMAP_SLOTS * PAGE_SIZE || size == 0)
        panic("physmap_unmap of %p is outside the window", virt);
    uint64_t offset = v & (PAGE_SIZE - 1);
    size_t slot = (size_t)((v - FIXMAP_BASE) / PAGE_SIZE);
    size_t pages = (size_t)((offset + size + PAGE_SIZE - 1) / PAGE_SIZE);
    if (pages > FIXMAP_SLOTS - slot)
        panic("physmap_unmap size %zu overruns the window", size);
    for (size_t i = 0; i < pages; i++) {
        if (!(fixmap_pt[slot + i] & PTE_PRESENT))
            panic("physmap_unmap of an unmapped slot %zu", slot + i);
        fixmap_pt[slot + i] = 0;
        set_slot(slot + i, false);
        arch_invlpg((void *)(uintptr_t)(FIXMAP_BASE + (slot + i) * PAGE_SIZE));
    }
    slots_used -= pages;
}

size_t physmap_slots_used(void)
{
    return slots_used;
}

size_t physmap_slots_total(void)
{
    return FIXMAP_SLOTS;
}
