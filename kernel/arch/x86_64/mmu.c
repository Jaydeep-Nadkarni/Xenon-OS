/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 MMU hardware layer (implements arch/mmu.h).
 *
 * PAT layout. The kernel programs IA32_PAT itself instead of trusting what
 * the firmware or bootloader left:
 *
 *   entry  0   1   2    3   4   5   6    7
 *   type   WB  WT  UC-  UC  WB  WC  UC-  UC
 *
 * Entries 0-3 match the power-on default, so a PTE with PAT=0 means the
 * same thing under either layout. WC sits at entry 5, where Limine also
 * puts it, so the bootloader's framebuffer mapping keeps its type until
 * the switch. Writing the PAT is skipped if it already has this value.
 *
 * Mappings are never global yet: there is one address space, so global
 * pages would save nothing. arch_mmu_activate() still flushes global
 * entries, because the bootloader may have created some.
 */
#include <arch/cpu.h>
#include <arch/mmu.h>
#include <xenon/panic.h>
#include <xenon/vmm.h>

#define MSR_PAT     0x277u
#define KERNEL_PAT  0x0007010600070406ull
#define PAT_WB      0u
#define PAT_UC      3u
#define PAT_WC      5u
#define CR4_PGE     (1ull << 7)

static struct pt_env env;
static uint64_t direct_map;
static uint64_t (*table_allocator)(void);
static struct arch_mmu_info info;
static bool ready;

static void *table_virt(uint64_t phys, void *ctx)
{
    (void)ctx;
    return (void *)(uintptr_t)(direct_map + phys);
}

static uint64_t alloc_table(void *ctx)
{
    (void)ctx;
    return table_allocator();
}

static void write_cr3(uint64_t v)
{
    __asm__ volatile("mov %0, %%cr3" : : "r"(v) : "memory");
}

static void write_cr4(uint64_t v)
{
    __asm__ volatile("mov %0, %%cr4" : : "r"(v) : "memory");
}

static void wbinvd(void)
{
    __asm__ volatile("wbinvd" ::: "memory");
}

void arch_mmu_init(uint64_t direct_map_offset, uint64_t (*alloc)(void),
                   struct arch_mmu_info *out)
{
    struct cpu_info cpu;
    arch_cpu_identify(&cpu);
    struct arch_boot_state st;
    if (!arch_check_boot_state(&cpu, &st))
        panic("MMU: CPU paging state changed since entry");

    direct_map = direct_map_offset;
    table_allocator = alloc;
    info.levels = st.paging_levels;
    info.phys_addr_bits = cpu.phys_addr_bits;
    info.nx = st.nx_enabled;
    env = (struct pt_env){ info.levels, table_virt, alloc_table, 0 };

    /* Changing the PAT under live mappings needs the caches written back first. */
    info.pat_before = arch_rdmsr(MSR_PAT);
    if (info.pat_before != KERNEL_PAT) {
        wbinvd();
        arch_wrmsr(MSR_PAT, KERNEL_PAT);
        wbinvd();
        info.pat_reprogrammed = true;
    }
    info.pat = arch_rdmsr(MSR_PAT);
    if (info.pat != KERNEL_PAT)
        panic("MMU: IA32_PAT reads back 0x%016llx after writing 0x%016llx",
              (unsigned long long)info.pat, (unsigned long long)KERNEL_PAT);
    ready = true;
    *out = info;
}

uint64_t arch_mmu_current_root(void)
{
    return arch_read_cr3() & PTE_ADDR_MASK;
}

static uint64_t leaf_flags(unsigned vm_flags)
{
    uint64_t f = 0;
    if (vm_flags & VM_WRITE)
        f |= PTE_WRITABLE;
    if (!(vm_flags & VM_EXEC) && info.nx)
        f |= PTE_NX;
    switch (vm_flags & VM_CACHE_MASK) {
    case VM_CACHE_WC: f |= pt_cache_bits(PAT_WC); break;
    case VM_CACHE_UC: f |= pt_cache_bits(PAT_UC); break;
    default:          f |= pt_cache_bits(PAT_WB); break;
    }
    return f;
}

enum pt_status arch_mmu_map(uint64_t root, uint64_t va, uint64_t pa, uint64_t page_size,
                            unsigned vm_flags)
{
    if (!ready)
        panic("arch_mmu_map before arch_mmu_init");
    return pt_map(&env, root, va, pa, page_size, leaf_flags(vm_flags));
}

enum pt_status arch_mmu_unmap(uint64_t root, uint64_t va, uint64_t *old_pa)
{
    if (!ready)
        panic("arch_mmu_unmap before arch_mmu_init");
    enum pt_status st = pt_unmap(&env, root, va, old_pa);
    if (st == PT_OK)
        arch_invlpg((const volatile void *)(uintptr_t)va);
    return st;
}

bool arch_mmu_translate(uint64_t root, uint64_t va, struct arch_mmu_lookup *out)
{
    *out = (struct arch_mmu_lookup){ 0 };
    if (!ready)
        return false;
    struct pt_walk w;
    if (!pt_translate(&env, root, va, &w))
        return false;
    out->present = true;
    out->phys = w.phys;
    out->page_size = w.page_size;
    unsigned flags = 0;
    if (w.entry & PTE_WRITABLE)
        flags |= VM_WRITE;
    if (!(w.entry & PTE_NX))
        flags |= VM_EXEC;
    switch (pt_entry_pat_index(w.entry, w.page_size)) {
    case PAT_WB: flags |= VM_CACHE_WB; break;
    case PAT_WC: flags |= VM_CACHE_WC; break;
    case PAT_UC: flags |= VM_CACHE_UC; break;
    default:     flags |= VM_CACHE_OTHER; break;
    }
    out->vm_flags = flags;
    return true;
}

void arch_mmu_activate(uint64_t root)
{
    write_cr3(root);
    uint64_t cr4 = arch_read_cr4();
    if (cr4 & CR4_PGE) {
        /* Toggling PGE flushes global entries, which a CR3 load keeps. */
        write_cr4(cr4 & ~CR4_PGE);
        write_cr4(cr4);
    }
}
