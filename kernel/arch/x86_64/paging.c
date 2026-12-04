/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 page-table manipulation (see arch/paging.h).
 *
 * Level numbering: 1 = page table (4 KiB leaves), 2 = page directory
 * (2 MiB), 3 = PDPT (1 GiB), 4 = PML4, 5 = PML5. Level L indexes virtual
 * address bits [12 + 9(L-1), 12 + 9L).
 */
#include <arch/paging.h>

static unsigned index_at(uint64_t va, unsigned level)
{
    return (unsigned)((va >> (12 + 9 * (level - 1))) & (PT_ENTRIES - 1));
}

static uint64_t *table(const struct pt_env *env, uint64_t phys)
{
    return (uint64_t *)env->table_virt(phys & PTE_ADDR_MASK, env->ctx);
}

uint64_t pt_cache_bits(unsigned pat_index)
{
    return ((pat_index & 1u) ? PTE_PWT : 0) | ((pat_index & 2u) ? PTE_PCD : 0) |
           ((pat_index & 4u) ? PTE_PAT_4K : 0);
}

unsigned pt_entry_pat_index(uint64_t entry, uint64_t page_size)
{
    uint64_t pat_bit = page_size == PT_PAGE_4K ? PTE_PAT_4K : PTE_PAT_LARGE;
    return ((entry & PTE_PWT) ? 1u : 0u) | ((entry & PTE_PCD) ? 2u : 0u) |
           ((entry & pat_bit) ? 4u : 0u);
}

bool pt_canonical(unsigned levels, uint64_t va)
{
    unsigned bits = 12 + 9 * levels;            /* 48 or 57 */
    int64_t shifted = (int64_t)(va << (64 - bits)) >> (64 - bits);
    return (uint64_t)shifted == va;
}

static unsigned leaf_level(uint64_t page_size)
{
    switch (page_size) {
    case PT_PAGE_4K: return 1;
    case PT_PAGE_2M: return 2;
    case PT_PAGE_1G: return 3;
    default:         return 0;
    }
}

enum pt_status pt_map(const struct pt_env *env, uint64_t root, uint64_t va, uint64_t pa,
                      uint64_t page_size, uint64_t flags)
{
    unsigned leaf = leaf_level(page_size);
    if (leaf == 0 || (va & (page_size - 1)) || (pa & (page_size - 1)) || (pa & ~PTE_ADDR_MASK))
        return PT_ERR_ALIGN;
    if (!pt_canonical(env->levels, va))
        return PT_ERR_NONCANONICAL;

    uint64_t *t = table(env, root);
    for (unsigned level = env->levels; level > leaf; level--) {
        uint64_t *e = &t[index_at(va, level)];
        if (!(*e & PTE_PRESENT)) {
            uint64_t frame = env->alloc_table(env->ctx);
            if (frame == 0)
                return PT_ERR_NOMEM;
            *e = frame | PTE_PRESENT | PTE_WRITABLE;
        } else if (*e & PTE_PS) {
            return PT_ERR_LARGE;
        }
        t = table(env, *e);
    }

    uint64_t *e = &t[index_at(va, leaf)];
    if (*e & PTE_PRESENT)
        return PT_ERR_MAPPED;
    uint64_t entry = pa | (flags & ~PTE_ADDR_MASK) | PTE_PRESENT;
    if (leaf > 1) {
        /* Large page: the PAT selector moves from bit 7 to bit 12; bit 7 is PS. */
        bool pat = entry & PTE_PAT_4K;
        entry = (entry & ~PTE_PAT_4K) | PTE_PS | (pat ? PTE_PAT_LARGE : 0);
    }
    *e = entry;
    return PT_OK;
}

enum pt_status pt_unmap(const struct pt_env *env, uint64_t root, uint64_t va,
                        uint64_t *old_pa)
{
    if (va & (PT_PAGE_4K - 1))
        return PT_ERR_ALIGN;
    if (!pt_canonical(env->levels, va))
        return PT_ERR_NONCANONICAL;
    uint64_t *t = table(env, root);
    for (unsigned level = env->levels; level > 1; level--) {
        uint64_t e = t[index_at(va, level)];
        if (!(e & PTE_PRESENT))
            return PT_ERR_NOT_MAPPED;
        if (e & PTE_PS)
            return PT_ERR_LARGE;
        t = table(env, e);
    }
    uint64_t *e = &t[index_at(va, 1)];
    if (!(*e & PTE_PRESENT))
        return PT_ERR_NOT_MAPPED;
    *old_pa = *e & PTE_ADDR_MASK;
    *e = 0;
    return PT_OK;
}

bool pt_translate(const struct pt_env *env, uint64_t root, uint64_t va, struct pt_walk *out)
{
    *out = (struct pt_walk){ 0 };
    if (!pt_canonical(env->levels, va))
        return false;
    uint64_t *t = table(env, root);
    for (unsigned level = env->levels; level >= 1; level--) {
        uint64_t e = t[index_at(va, level)];
        if (!(e & PTE_PRESENT))
            return false;
        if (level == 1 || (e & PTE_PS)) {
            if (level > 3)
                return false;       /* PS is reserved at PML4/PML5: treat as unmapped */
            uint64_t size = level == 1 ? PT_PAGE_4K : level == 2 ? PT_PAGE_2M : PT_PAGE_1G;
            out->present = true;
            out->entry = e;
            out->page_size = size;
            out->phys = (e & PTE_ADDR_MASK & ~(size - 1)) | (va & (size - 1));
            return true;
        }
        t = table(env, e);
    }
    return false;
}

const char *pt_status_str(enum pt_status st)
{
    switch (st) {
    case PT_OK:               return "ok";
    case PT_ERR_NOMEM:        return "out of memory for page tables";
    case PT_ERR_MAPPED:       return "already mapped";
    case PT_ERR_ALIGN:        return "misaligned address or bad page size";
    case PT_ERR_NONCANONICAL: return "non-canonical address";
    case PT_ERR_NOT_MAPPED:   return "not mapped";
    case PT_ERR_LARGE:        return "covered by a large page";
    }
    return "unknown";
}
