/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/arch/x86_64/paging.c over simulated physical memory.
 *
 * "Physical memory" is an array of 4 KiB frames; table frames are handed
 * out from it by a bump allocator, so every table the code creates can be
 * inspected directly.
 */
#include <stdint.h>
#include <stdlib.h>
#include "test.h"
#include <arch/paging.h>

#define FRAMES 64
#define PHYS_BASE 0x100000ull   /* simulated frames start at 1 MiB */

struct sim {
    uint64_t mem[FRAMES][512];
    size_t next;
    size_t limit;               /* allocation fails once next reaches this */
};

static void *sim_virt(uint64_t phys, void *ctx)
{
    struct sim *s = ctx;
    uint64_t i = (phys - PHYS_BASE) / 4096;
    if (phys < PHYS_BASE || i >= FRAMES) {
        fprintf(stderr, "table access outside simulated memory: 0x%llx\n",
                (unsigned long long)phys);
        abort();
    }
    return s->mem[i];
}

static uint64_t sim_alloc(void *ctx)
{
    struct sim *s = ctx;
    if (s->next >= s->limit)
        return 0;
    memset(s->mem[s->next], 0, 4096);
    return PHYS_BASE + 4096 * s->next++;
}

static struct sim *sim_new(struct pt_env *env, unsigned levels, uint64_t *root)
{
    struct sim *s = calloc(1, sizeof(*s));
    s->limit = FRAMES;
    *env = (struct pt_env){ levels, sim_virt, sim_alloc, s };
    *root = sim_alloc(s);
    return s;
}

#define KVA 0xffffffffc0000000ull

TEST(test_canonical)
{
    CHECK(pt_canonical(4, 0));
    CHECK(pt_canonical(4, 0x00007fffffffffffull));
    CHECK(!pt_canonical(4, 0x0000800000000000ull));
    CHECK(pt_canonical(4, 0xffff800000000000ull));
    CHECK(!pt_canonical(4, 0xff00000000000000ull));
    CHECK(pt_canonical(5, 0xff00000000000000ull));
    CHECK(!pt_canonical(5, 0x8000000000000000ull));
    CHECK(pt_canonical(5, 0x00ffffffffffffffull));
}

TEST(test_cache_bits)
{
    CHECK_U64(pt_cache_bits(0), 0);
    CHECK_U64(pt_cache_bits(3), PTE_PWT | PTE_PCD);
    CHECK_U64(pt_cache_bits(5), PTE_PWT | PTE_PAT_4K);
    for (unsigned i = 0; i < 8; i++)
        CHECK_U64(pt_entry_pat_index(pt_cache_bits(i), PT_PAGE_4K), i);
}

TEST(test_map_translate_4k)
{
    struct pt_env env;
    uint64_t root;
    struct sim *s = sim_new(&env, 4, &root);
    CHECK(pt_map(&env, root, KVA + 0x5000, 0x12345000, PT_PAGE_4K,
                 PTE_WRITABLE | PTE_NX) == PT_OK);
    CHECK_U64(s->next, 4);                      /* root + PDPT + PD + PT */
    struct pt_walk w;
    CHECK(pt_translate(&env, root, KVA + 0x5abc, &w));
    CHECK_U64(w.phys, 0x12345abc);
    CHECK_U64(w.page_size, PT_PAGE_4K);
    CHECK((w.entry & (PTE_PRESENT | PTE_WRITABLE | PTE_NX)) ==
          (PTE_PRESENT | PTE_WRITABLE | PTE_NX));
    CHECK(!pt_translate(&env, root, KVA + 0x6000, &w));
    CHECK(!w.present);
    CHECK(!pt_translate(&env, root, 0x0000800000000000ull, &w));    /* non-canonical */

    /* A neighbour shares every table. */
    CHECK(pt_map(&env, root, KVA + 0x6000, 0x7000, PT_PAGE_4K, 0) == PT_OK);
    CHECK_U64(s->next, 4);
    CHECK(pt_map(&env, root, KVA + 0x6000, 0x8000, PT_PAGE_4K, 0) == PT_ERR_MAPPED);

    /* Intermediate entries are writable and executable; only the leaf restricts. */
    uint64_t pml4e = s->mem[0][511];
    CHECK((pml4e & (PTE_PRESENT | PTE_WRITABLE)) == (PTE_PRESENT | PTE_WRITABLE));
    CHECK(!(pml4e & PTE_NX));

    uint64_t pa = 0;
    CHECK(pt_unmap(&env, root, KVA + 0x5000, &pa) == PT_OK);
    CHECK_U64(pa, 0x12345000);
    CHECK(!pt_translate(&env, root, KVA + 0x5000, &w));
    CHECK(pt_unmap(&env, root, KVA + 0x5000, &pa) == PT_ERR_NOT_MAPPED);
    CHECK(pt_unmap(&env, root, 0x1000, &pa) == PT_ERR_NOT_MAPPED);
    CHECK(pt_unmap(&env, root, KVA + 0x6001, &pa) == PT_ERR_ALIGN);
    free(s);
}

TEST(test_large_pages)
{
    struct pt_env env;
    uint64_t root;
    struct sim *s = sim_new(&env, 4, &root);
    uint64_t hhdm = 0xffff800000000000ull;
    /* A 2 MiB WC page: PAT selector 5 = PWT + PAT, PAT moves to bit 12. */
    CHECK(pt_map(&env, root, hhdm + 0x200000, 0x200000, PT_PAGE_2M,
                 PTE_WRITABLE | PTE_NX | pt_cache_bits(5)) == PT_OK);
    struct pt_walk w;
    CHECK(pt_translate(&env, root, hhdm + 0x3fffff, &w));
    CHECK_U64(w.phys, 0x3fffff);
    CHECK_U64(w.page_size, PT_PAGE_2M);
    CHECK(w.entry & PTE_PS);
    CHECK(w.entry & PTE_PAT_LARGE);
    CHECK_U64(pt_entry_pat_index(w.entry, w.page_size), 5);

    /* 4 KiB inside the large page, or unmapping part of it, is refused. */
    CHECK(pt_map(&env, root, hhdm + 0x201000, 0x1000, PT_PAGE_4K, 0) == PT_ERR_LARGE);
    uint64_t pa;
    CHECK(pt_unmap(&env, root, hhdm + 0x200000, &pa) == PT_ERR_LARGE);
    /* A large page where a page table already exists is refused too. */
    CHECK(pt_map(&env, root, hhdm + 0x400000, 0x400000, PT_PAGE_4K, 0) == PT_OK);
    CHECK(pt_map(&env, root, hhdm + 0x400000, 0x400000, PT_PAGE_2M, 0) == PT_ERR_MAPPED);

    CHECK(pt_map(&env, root, hhdm + 0x40000000, 0x40000000, PT_PAGE_1G, 0) == PT_OK);
    CHECK(pt_translate(&env, root, hhdm + 0x7fffffff, &w));
    CHECK_U64(w.phys, 0x7fffffff);
    CHECK_U64(w.page_size, PT_PAGE_1G);
    free(s);
}

TEST(test_map_errors)
{
    struct pt_env env;
    uint64_t root;
    struct sim *s = sim_new(&env, 4, &root);
    CHECK(pt_map(&env, root, KVA + 1, 0, PT_PAGE_4K, 0) == PT_ERR_ALIGN);
    CHECK(pt_map(&env, root, KVA, 0x800, PT_PAGE_4K, 0) == PT_ERR_ALIGN);
    CHECK(pt_map(&env, root, KVA, 0x1000, PT_PAGE_2M, 0) == PT_ERR_ALIGN);
    CHECK(pt_map(&env, root, KVA, 0, 0x8000, 0) == PT_ERR_ALIGN);
    CHECK(pt_map(&env, root, KVA, 1ull << 52, PT_PAGE_4K, 0) == PT_ERR_ALIGN);
    CHECK(pt_map(&env, root, 0x0000800000000000ull, 0, PT_PAGE_4K, 0) == PT_ERR_NONCANONICAL);
    /* Table allocation failure leaves earlier levels in place and reports it. */
    s->limit = s->next + 1;
    CHECK(pt_map(&env, root, 0x1000, 0x1000, PT_PAGE_4K, 0) == PT_ERR_NOMEM);
    s->limit = FRAMES;
    CHECK(pt_map(&env, root, 0x1000, 0x1000, PT_PAGE_4K, 0) == PT_OK);
    free(s);
}

TEST(test_five_level)
{
    struct pt_env env;
    uint64_t root;
    struct sim *s = sim_new(&env, 5, &root);
    uint64_t va = 0xff00000000001000ull;            /* LA57 HHDM base + 4 KiB */
    CHECK(pt_map(&env, root, va, 0x9000, PT_PAGE_4K, 0) == PT_OK);
    CHECK_U64(s->next, 5);
    struct pt_walk w;
    CHECK(pt_translate(&env, root, va + 0x10, &w));
    CHECK_U64(w.phys, 0x9010);
    /* The same address under 4-level rules is non-canonical. */
    env.levels = 4;
    CHECK(pt_map(&env, root, va, 0x9000, PT_PAGE_4K, 0) == PT_ERR_NONCANONICAL);
    free(s);
}

int main(void)
{
    RUN(test_canonical);
    RUN(test_cache_bits);
    RUN(test_map_translate_4k);
    RUN(test_large_pages);
    RUN(test_map_errors);
    RUN(test_five_level);
    return test_summary("paging");
}
