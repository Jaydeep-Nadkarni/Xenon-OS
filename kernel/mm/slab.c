/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — slab allocator and kmalloc (see xenon/slab.h).
 *
 * Slab page layout:
 *
 *   +--------------+----------+----------+-----+----------+--------+
 *   | struct slab  | object 0 | object 1 | ... | object n | unused |
 *   +--------------+----------+----------+-----+----------+--------+
 *   0              first_offset (header rounded up to the alignment)
 *
 * Large kmalloc layout: struct large_header (16 bytes) at the start of the
 * first page, the caller's memory right after it.
 */
#include <xenon/slab.h>
#include <xenon/string.h>

#define SLAB_MAGIC      0x534c4142u     /* "SLAB" */
#define LARGE_MAGIC     0x4c524745u     /* "LRGE" */
#define LARGE_HEADER    16u
#define POISON_FREE     0x6bu

struct slab {
    uint32_t magic;
    uint16_t in_use;
    uint16_t capacity;
    struct kmem_cache *cache;
    void *free_list;
    struct slab *prev, *next;
};

struct large_header {
    uint32_t magic;
    uint32_t reserved;
    uint64_t pages;
};
_Static_assert(sizeof(struct large_header) == LARGE_HEADER, "large header size");

static struct slab_page_source source;
static struct kmem_cache classes[SLAB_CLASS_COUNT];
static const char *const class_names[SLAB_CLASS_COUNT] = {
    "kmalloc-16", "kmalloc-32", "kmalloc-64", "kmalloc-128",
    "kmalloc-256", "kmalloc-512", "kmalloc-1024",
};
static struct kmem_cache *registry;
static struct kmem_cache **registry_tail = &registry;
static struct kmalloc_stats large;
static bool initialised;

static void heap_fault(const char *what, const void *p)
{
    source.fault(what, p, source.ctx);
}

static void list_push(struct slab **head, struct slab *s)
{
    s->prev = 0;
    s->next = *head;
    if (*head)
        (*head)->prev = s;
    *head = s;
}

static void list_remove(struct slab **head, struct slab *s)
{
    if (s->prev)
        s->prev->next = s->next;
    else
        *head = s->next;
    if (s->next)
        s->next->prev = s->prev;
    s->prev = s->next = 0;
}

static struct slab *slab_of(const void *p)
{
    return (struct slab *)((uintptr_t)p & ~(uintptr_t)(SLAB_PAGE_SIZE - 1));
}

static size_t round_up(size_t v, size_t a)
{
    return (v + a - 1) & ~(a - 1);
}

bool kmem_cache_init(struct kmem_cache *c, const char *name, size_t size, size_t align)
{
    if (align == 0)
        align = SLAB_ALIGN;
    if ((align & (align - 1)) != 0 || align > SLAB_PAGE_SIZE || size > SLAB_PAGE_SIZE)
        return false;
    if (size < sizeof(void *))
        size = sizeof(void *);      /* room for the free-list link */
    size_t obj = round_up(size, align);
    size_t first = round_up(sizeof(struct slab), align);
    if (first >= SLAB_PAGE_SIZE || obj > SLAB_PAGE_SIZE - first)
        return false;
    *c = (struct kmem_cache){
        .name = name,
        .object_size = (uint32_t)obj,
        .align = (uint32_t)align,
        .first_offset = (uint32_t)first,
        .capacity = (uint32_t)((SLAB_PAGE_SIZE - first) / obj),
    };
    *registry_tail = c;
    registry_tail = &c->next;
    return true;
}

static struct slab *slab_new(struct kmem_cache *c)
{
    void *page = source.alloc_pages(1, source.ctx);
    if (!page)
        return 0;
    if ((uintptr_t)page & (SLAB_PAGE_SIZE - 1))
        heap_fault("page source returned an unaligned page", page);
    struct slab *s = page;
    *s = (struct slab){ .magic = SLAB_MAGIC, .capacity = (uint16_t)c->capacity, .cache = c };
    char *obj = (char *)page + c->first_offset;
    s->free_list = obj;
    for (uint32_t i = 0; i < c->capacity; i++, obj += c->object_size) {
        *(void **)obj = i + 1 < c->capacity ? obj + c->object_size : 0;
        if (source.debug)
            memset(obj + sizeof(void *), POISON_FREE, c->object_size - sizeof(void *));
    }
    c->slabs++;
    return s;
}

static bool object_in_slab(const struct kmem_cache *c, const struct slab *s, const void *p)
{
    uintptr_t off = (uintptr_t)p - (uintptr_t)s;
    if (off < c->first_offset)
        return false;
    off -= c->first_offset;
    return off % c->object_size == 0 && off / c->object_size < c->capacity;
}

/* Debug: a free object must still hold the poison and a sane link. */
static void check_free_object(const struct kmem_cache *c, const struct slab *s, const void *obj)
{
    const void *link = *(void *const *)obj;
    if (link && (slab_of(link) != s || !object_in_slab(c, s, link)))
        heap_fault("free-list link corrupted (write after free?)", obj);
    const unsigned char *b = (const unsigned char *)obj + sizeof(void *);
    for (size_t i = 0; i < c->object_size - sizeof(void *); i++)
        if (b[i] != POISON_FREE)
            heap_fault("object modified after free", obj);
}

void *kmem_cache_alloc(struct kmem_cache *c)
{
    struct slab *s = c->partial;
    if (!s) {
        s = c->empty;
        if (s)
            c->empty = 0;
        else if (!(s = slab_new(c)))
            return 0;
        list_push(&c->partial, s);
    }
    void *obj = s->free_list;
    if (source.debug)
        check_free_object(c, s, obj);
    s->free_list = *(void **)obj;
    s->in_use++;
    c->in_use++;
    c->allocs++;
    if (s->in_use == s->capacity) {
        list_remove(&c->partial, s);
        list_push(&c->full, s);
    }
    return obj;
}

void kmem_cache_free(struct kmem_cache *c, void *obj)
{
    if (!obj)
        return;
    struct slab *s = slab_of(obj);
    if (s->magic != SLAB_MAGIC || s->cache != c)
        heap_fault("free of a pointer that is not from this cache", obj);
    if (!object_in_slab(c, s, obj))
        heap_fault("free of a pointer into the middle of an object", obj);
    if (s->in_use == 0)
        heap_fault("double free (slab already empty)", obj);
    if (source.debug) {
        for (void *f = s->free_list; f; f = *(void **)f)
            if (f == obj)
                heap_fault("double free", obj);
        memset((char *)obj + sizeof(void *), POISON_FREE, c->object_size - sizeof(void *));
    }
    bool was_full = s->in_use == s->capacity;
    *(void **)obj = s->free_list;
    s->free_list = obj;
    s->in_use--;
    c->in_use--;
    c->frees++;
    if (was_full) {
        list_remove(&c->full, s);
        list_push(&c->partial, s);
    }
    if (s->in_use == 0) {
        list_remove(&c->partial, s);
        if (!c->empty) {
            c->empty = s;
        } else {
            s->magic = 0;
            source.free_pages(s, 1, source.ctx);
            c->slabs--;
        }
    }
}

void slab_init(const struct slab_page_source *src)
{
    source = *src;
    registry = 0;
    registry_tail = &registry;
    large = (struct kmalloc_stats){ 0 };
    for (unsigned i = 0; i < SLAB_CLASS_COUNT; i++)
        kmem_cache_init(&classes[i], class_names[i], (size_t)SLAB_MIN_SIZE << i, SLAB_ALIGN);
    initialised = true;
}

static unsigned class_index(size_t size)
{
    if (size <= SLAB_MIN_SIZE)
        return 0;
    return (unsigned)(64 - __builtin_clzll((unsigned long long)(size - 1)) - 4);
}

void *kmalloc(size_t size)
{
    if (!initialised)
        heap_fault("kmalloc before slab_init", 0);
    if (size <= SLAB_MAX_SIZE)
        return kmem_cache_alloc(&classes[class_index(size)]);
    if (size > KMALLOC_MAX)
        return 0;
    size_t total = size + LARGE_HEADER;
    size_t pages = total / SLAB_PAGE_SIZE + (total % SLAB_PAGE_SIZE != 0);
    struct large_header *h = source.alloc_pages(pages, source.ctx);
    if (!h)
        return 0;
    if ((uintptr_t)h & (SLAB_PAGE_SIZE - 1))
        heap_fault("page source returned an unaligned page", h);
    *h = (struct large_header){ .magic = LARGE_MAGIC, .pages = pages };
    large.large_allocations++;
    large.large_pages += pages;
    large.large_allocs++;
    return (char *)h + LARGE_HEADER;
}

void *kzalloc(size_t size)
{
    void *p = kmalloc(size);
    if (p)
        memset(p, 0, size);
    return p;
}

static bool is_kmalloc_class(const struct kmem_cache *c)
{
    return c >= &classes[0] && c < &classes[SLAB_CLASS_COUNT];
}

void kfree(void *p)
{
    if (!p)
        return;
    struct slab *s = slab_of(p);
    if (s->magic == SLAB_MAGIC) {
        if (!is_kmalloc_class(s->cache))
            heap_fault("kfree of an object from a dedicated cache", p);
        kmem_cache_free(s->cache, p);
        return;
    }
    struct large_header *h = (struct large_header *)s;
    if (h->magic != LARGE_MAGIC || (char *)p != (char *)h + LARGE_HEADER)
        heap_fault("kfree of a pointer that is not from kmalloc", p);
    size_t pages = (size_t)h->pages;
    h->magic = 0;
    large.large_allocations--;
    large.large_pages -= pages;
    large.large_frees++;
    source.free_pages(h, pages, source.ctx);
}

size_t ksize(const void *p)
{
    const struct slab *s = slab_of(p);
    if (s->magic == SLAB_MAGIC && object_in_slab(s->cache, s, p))
        return s->cache->object_size;
    const struct large_header *h = (const struct large_header *)s;
    if (h->magic == LARGE_MAGIC && (const char *)p == (const char *)h + LARGE_HEADER)
        return (size_t)h->pages * SLAB_PAGE_SIZE - LARGE_HEADER;
    heap_fault("ksize of a pointer that is not from kmalloc", p);
    return 0;
}

struct kmalloc_stats kmalloc_stats(void)
{
    return large;
}

const struct kmem_cache *kmem_cache_list(void)
{
    return registry;
}
