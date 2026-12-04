/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — slab allocator and kmalloc.
 *
 * Caches of fixed-size objects. Each slab is one 4 KiB page: a header at
 * the start of the page, then the objects, which link through their first
 * word while free. The header holds a magic number and the owning cache,
 * so kfree() finds it by rounding the pointer down to its page.
 *
 * kmalloc() uses power-of-two caches from 16 to 1024 bytes. Larger sizes
 * take whole contiguous pages from the page allocator, with a 16-byte
 * header at the start of the first page. Every result is 16-byte aligned.
 *
 * Each cache keeps its slabs on three lists (partial, full, and at most
 * one empty slab kept back to absorb alloc/free churn); further empty
 * slabs return to the page allocator at once.
 *
 * Debug mode (kernel debug builds; selected through the page source):
 * freed objects are poisoned and checked on reuse, and a double free is
 * detected by scanning the slab's free list. Release builds detect a
 * foreign or misaligned pointer only.
 *
 * Pure code: memory comes from the page source, so it is host-tested.
 * Not interrupt-safe or SMP-safe yet (V0.4).
 */
#ifndef XENON_SLAB_H
#define XENON_SLAB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SLAB_PAGE_SIZE      4096u
#define SLAB_MIN_SIZE       16u
#define SLAB_MAX_SIZE       1024u
#define SLAB_CLASS_COUNT    7u      /* 16, 32, ..., 1024 */
#define SLAB_ALIGN          16u
#define KMALLOC_MAX         (1ull << 30)

struct slab_page_source {
    /* `count` contiguous pages, aligned to 4 KiB, or NULL. */
    void *(*alloc_pages)(size_t count, void *ctx);
    void (*free_pages)(void *p, size_t count, void *ctx);
    /* A heap invariant was violated (bad pointer, double free...). Must not return. */
    void (*fault)(const char *what, const void *ptr, void *ctx);
    void *ctx;
    bool debug;
};

struct slab;

struct kmem_cache {
    const char *name;
    uint32_t object_size;       /* rounded up to the alignment */
    uint32_t align;
    uint32_t first_offset;      /* offset of object 0 within the page */
    uint32_t capacity;          /* objects per slab */
    struct slab *partial, *full, *empty;
    size_t slabs;
    size_t in_use;
    uint64_t allocs, frees;
    struct kmem_cache *next;    /* registry, for statistics */
};

/* Install the page source and set up the kmalloc caches. */
void slab_init(const struct slab_page_source *src);

/*
 * Set up a cache in caller-provided storage (no allocation needed).
 * `align` is a power of two up to 4096 (0 means SLAB_ALIGN). Returns false
 * if not even one object fits in a page.
 */
bool kmem_cache_init(struct kmem_cache *c, const char *name, size_t size, size_t align);

void *kmem_cache_alloc(struct kmem_cache *c);
void kmem_cache_free(struct kmem_cache *c, void *obj);

/* NULL only when memory runs out or size > KMALLOC_MAX; kmalloc(0) is a 16-byte object. */
void *kmalloc(size_t size);
void *kzalloc(size_t size);
void kfree(void *p);            /* kfree(NULL) does nothing */
size_t ksize(const void *p);    /* usable size of an allocation */

struct kmalloc_stats {
    size_t large_allocations;   /* live page-backed allocations */
    size_t large_pages;
    uint64_t large_allocs, large_frees;
};

struct kmalloc_stats kmalloc_stats(void);

/* Registered caches, kmalloc classes first; iterate with ->next. */
const struct kmem_cache *kmem_cache_list(void);

#endif /* XENON_SLAB_H */
