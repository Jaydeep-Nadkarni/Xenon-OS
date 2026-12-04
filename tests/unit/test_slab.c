/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/mm/slab.c (slab caches and kmalloc).
 *
 * Pages come from aligned_alloc and are tracked, so tests can check how
 * many pages the allocator holds and free everything at the end (the
 * leak sanitizer would otherwise report them). Heap faults longjmp back
 * into the test that provoked them.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdlib.h>
#include "test.h"
#include <xenon/slab.h>

#define MAX_LIVE_RUNS 4096

static struct { void *p; size_t n; } runs[MAX_LIVE_RUNS];
static size_t pages_out;
static int fail_alloc;          /* make the next page allocation fail */
static jmp_buf fault_jmp;
static const char *fault_what;
static const void *fault_ptr;

static void *src_alloc(size_t count, void *ctx)
{
    (void)ctx;
    if (fail_alloc) {
        fail_alloc = 0;
        return NULL;
    }
    void *p = aligned_alloc(4096, count * 4096);
    memset(p, 0xee, count * 4096);              /* page contents are not zeroed */
    for (size_t i = 0; i < MAX_LIVE_RUNS; i++)
        if (!runs[i].p) {
            runs[i].p = p;
            runs[i].n = count;
            pages_out += count;
            return p;
        }
    abort();
}

static void src_free(void *p, size_t count, void *ctx)
{
    (void)ctx;
    for (size_t i = 0; i < MAX_LIVE_RUNS; i++)
        if (runs[i].p == p) {
            if (runs[i].n != count) {
                fprintf(stderr, "free_pages size mismatch\n");
                abort();
            }
            runs[i].p = NULL;
            pages_out -= count;
            free(p);
            return;
        }
    fprintf(stderr, "free_pages of unknown run %p\n", p);
    abort();
}

static void src_fault(const char *what, const void *ptr, void *ctx)
{
    (void)ctx;
    fault_what = what;
    fault_ptr = ptr;
    longjmp(fault_jmp, 1);
}

/* Fresh allocator; drops every page from earlier tests. */
static void reset(bool debug)
{
    for (size_t i = 0; i < MAX_LIVE_RUNS; i++)
        if (runs[i].p) {
            free(runs[i].p);
            runs[i].p = NULL;
        }
    pages_out = 0;
    struct slab_page_source src = { src_alloc, src_free, src_fault, NULL, debug };
    slab_init(&src);
}

/* Run `stmt`, which must raise a heap fault reporting `msg`. */
#define EXPECT_FAULT(stmt, msg)                 \
    do {                                        \
        fault_what = NULL;                      \
        if (setjmp(fault_jmp) == 0) {           \
            stmt;                               \
        }                                       \
        CHECK(fault_what != NULL);              \
        if (fault_what)                         \
            CHECK_STR(fault_what, msg);         \
    } while (0)

TEST(test_size_classes)
{
    reset(true);
    size_t sizes[] = { 0, 1, 15, 16, 17, 32, 33, 100, 512, 513, 1000, 1024 };
    size_t expect[] = { 16, 16, 16, 16, 32, 32, 64, 128, 512, 1024, 1024, 1024 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        void *p = kmalloc(sizes[i]);
        CHECK(p != NULL);
        CHECK_U64((uintptr_t)p % 16, 0);
        CHECK_U64(ksize(p), expect[i]);
        kfree(p);
    }
    const struct kmem_cache *c = kmem_cache_list();
    CHECK_STR(c->name, "kmalloc-16");
    CHECK_U64(c->first_offset, 48);
    CHECK_U64(c->capacity, (4096 - 48) / 16);
    size_t n = 0;
    for (; c; c = c->next)
        n++;
    CHECK_U64(n, SLAB_CLASS_COUNT);
    kfree(NULL);
}

TEST(test_large)
{
    reset(true);
    void *p = kmalloc(1025);
    CHECK(p != NULL);
    CHECK_U64((uintptr_t)p % 4096, 16);
    CHECK_U64(ksize(p), 4096 - 16);
    CHECK_U64(kmalloc_stats().large_pages, 1);
    void *q = kmalloc(4096 * 3);                /* + header -> 4 pages */
    CHECK_U64(ksize(q), 4 * 4096 - 16);
    memset(q, 0x5a, 4096 * 3);
    CHECK_U64(kmalloc_stats().large_allocations, 2);
    CHECK_U64(pages_out, 5);
    kfree(p);
    kfree(q);
    CHECK_U64(pages_out, 0);
    CHECK_U64(kmalloc_stats().large_frees, 2);
    CHECK(kmalloc(KMALLOC_MAX + 1) == NULL);
    fail_alloc = 1;
    CHECK(kmalloc(8192) == NULL);
    fail_alloc = 1;
    CHECK(kmalloc(64) == NULL);                 /* first object of a class needs a page */
    CHECK(kmalloc(64) != NULL);
}

TEST(test_slab_reuse_and_release)
{
    reset(true);
    const struct kmem_cache *c64 = kmem_cache_list()->next->next;
    CHECK_STR(c64->name, "kmalloc-64");
    size_t cap = c64->capacity;                 /* (4096 - 48) / 64 = 63 */
    CHECK_U64(cap, 63);
    void *objs[3 * 63];
    for (size_t i = 0; i < 3 * cap; i++)
        objs[i] = kmalloc(64);
    CHECK_U64(c64->slabs, 3);
    CHECK_U64(pages_out, 3);
    CHECK(c64->full != NULL && c64->partial == NULL);
    /* Freed objects are reused before any new page is taken (LIFO). */
    kfree(objs[5]);
    CHECK(kmalloc(64) == objs[5]);
    CHECK_U64(pages_out, 3);
    /* Emptying all slabs keeps exactly one page back. */
    for (size_t i = 0; i < 3 * cap; i++)
        kfree(objs[i]);
    CHECK_U64(c64->in_use, 0);
    CHECK_U64(c64->slabs, 1);
    CHECK_U64(pages_out, 1);
    CHECK(c64->empty != NULL && c64->partial == NULL && c64->full == NULL);
    CHECK_U64(c64->allocs, c64->frees);
}

TEST(test_custom_cache)
{
    reset(true);
    struct kmem_cache c;
    CHECK(kmem_cache_init(&c, "thing", 100, 64));
    CHECK_U64(c.object_size, 128);
    CHECK_U64(c.first_offset, 64);
    CHECK_U64(c.capacity, (4096 - 64) / 128);
    void *a = kmem_cache_alloc(&c);
    void *b = kmem_cache_alloc(&c);
    CHECK_U64((uintptr_t)a % 64, 0);
    CHECK_U64((uintptr_t)b - (uintptr_t)a, 128);
    kmem_cache_free(&c, a);
    kmem_cache_free(&c, b);
    struct kmem_cache bad;
    CHECK(!kmem_cache_init(&bad, "too-big", 4096, 16));
    CHECK(!kmem_cache_init(&bad, "odd-align", 64, 24));
    CHECK(kmem_cache_init(&bad, "max", 4096 - 48, 16));
    CHECK_U64(bad.capacity, 1);
}

TEST(test_fault_detection)
{
    reset(true);
    void *p = kmalloc(32);
    void *keep = kmalloc(32);       /* keeps the slab non-empty */
    kfree(p);
    EXPECT_FAULT(kfree(p), "double free");

    reset(true);
    p = kmalloc(32);
    keep = kmalloc(32);
    EXPECT_FAULT(kfree((char *)p + 8), "free of a pointer into the middle of an object");

    reset(true);
    p = kmalloc(48);
    kfree(p);
    ((char *)p)[20] = 1;            /* write after free */
    EXPECT_FAULT(kmalloc(48), "object modified after free");

    reset(true);
    void *foreign = aligned_alloc(4096, 4096);
    memset(foreign, 0, 4096);
    EXPECT_FAULT(kfree((char *)foreign + 64), "kfree of a pointer that is not from kmalloc");
    free(foreign);

    reset(true);
    struct kmem_cache c;
    CHECK(kmem_cache_init(&c, "obj", 40, 0));
    void *o = kmem_cache_alloc(&c);
    EXPECT_FAULT(kfree(o), "kfree of an object from a dedicated cache");
    void *k = kmalloc(40);
    EXPECT_FAULT(kmem_cache_free(&c, k), "free of a pointer that is not from this cache");

    /* Release mode: a double free into an otherwise empty slab is still caught. */
    reset(false);
    p = kmalloc(32);
    kfree(p);
    EXPECT_FAULT(kfree(p), "double free (slab already empty)");
    (void)keep;
}

TEST(test_random_integrity)
{
    reset(true);
    enum { SLOTS = 2000 };
    static unsigned char *ptr[SLOTS];
    static size_t len[SLOTS];
    memset(ptr, 0, sizeof(ptr));
    srand(4242);
    size_t errors = 0;
    for (int iter = 0; iter < 200000; iter++) {
        int k = rand() % SLOTS;
        if (ptr[k]) {
            for (size_t i = 0; i < len[k]; i++)
                errors += ptr[k][i] != (unsigned char)(k + i);
            kfree(ptr[k]);
            ptr[k] = NULL;
        } else {
            size_t sz = (rand() % 8 == 0) ? (size_t)(rand() % 9000) : (size_t)(rand() % 1100);
            ptr[k] = kmalloc(sz);
            if (!ptr[k] || (uintptr_t)ptr[k] % 16 || ksize(ptr[k]) < sz) {
                errors++;
                ptr[k] = NULL;
                continue;
            }
            len[k] = sz;
            for (size_t i = 0; i < sz; i++)
                ptr[k][i] = (unsigned char)(k + i);
        }
    }
    for (int k = 0; k < SLOTS; k++)
        if (ptr[k]) {
            for (size_t i = 0; i < len[k]; i++)
                errors += ptr[k][i] != (unsigned char)(k + i);
            kfree(ptr[k]);
        }
    CHECK_U64(errors, 0);
    /* Everything freed: at most one empty slab per class remains. */
    size_t in_use = 0;
    for (const struct kmem_cache *c = kmem_cache_list(); c; c = c->next)
        in_use += c->in_use;
    CHECK_U64(in_use, 0);
    CHECK(pages_out <= SLAB_CLASS_COUNT);
    CHECK_U64(kmalloc_stats().large_allocations, 0);
}

int main(void)
{
    RUN(test_size_classes);
    RUN(test_large);
    RUN(test_slab_reuse_and_release);
    RUN(test_custom_cache);
    RUN(test_fault_detection);
    RUN(test_random_integrity);
    reset(true);
    return test_summary("slab");
}
