/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — physical frame allocator core (see xenon/pmm.h).
 *
 * Region arithmetic: a region [base, base + length) covers whole frames
 * "inward" (base rounded up, end rounded down) and touches frames
 * "outward" (base rounded down, end rounded up). Free memory uses the
 * inward set, so a partial frame is never handed out. Reserved memory uses
 * the outward set, so a partial frame is never handed out either.
 */
#include <xenon/bitmap.h>
#include <xenon/pmm.h>

#define FRAMES_PER_MIB (1024u * 1024u / PMM_FRAME_SIZE)

static uint64_t region_end(const struct memmap_region *r)
{
    return r->length > UINT64_MAX - r->base ? UINT64_MAX : r->base + r->length;
}

/* Whole frames inside the region, clipped to [0, limit). False if none. */
static bool frames_inward(const struct memmap_region *r, size_t limit, size_t *first,
                          size_t *end)
{
    uint64_t lo = r->base / PMM_FRAME_SIZE + (r->base % PMM_FRAME_SIZE != 0);
    uint64_t hi = region_end(r) / PMM_FRAME_SIZE;
    if (hi > limit)
        hi = limit;
    if (lo >= hi)
        return false;
    *first = (size_t)lo;
    *end = (size_t)hi;
    return true;
}

/* Every frame the region touches, clipped to [0, limit). False if none. */
static bool frames_outward(const struct memmap_region *r, size_t limit, size_t *first,
                           size_t *end)
{
    if (r->length == 0)
        return false;
    uint64_t e = region_end(r);
    uint64_t lo = r->base / PMM_FRAME_SIZE;
    uint64_t hi = e / PMM_FRAME_SIZE + (e % PMM_FRAME_SIZE != 0);
    if (hi > limit)
        hi = limit;
    if (lo >= hi)
        return false;
    *first = (size_t)lo;
    *end = (size_t)hi;
    return true;
}

static bool allocatable_type(uint32_t type)
{
    return type == MEM_USABLE || type == MEM_BOOTLOADER_RECLAIMABLE;
}

enum pmm_status pmm_plan(const struct memmap_region *regions, size_t n, uint64_t phys_limit,
                         struct pmm_layout *out)
{
    uint64_t limit_frames = phys_limit / PMM_FRAME_SIZE;
    if (limit_frames > SIZE_MAX / 2)
        limit_frames = SIZE_MAX / 2;

    size_t frames = 0;
    for (size_t i = 0; i < n; i++) {
        size_t first, end;
        if (allocatable_type(regions[i].type) &&
            frames_inward(&regions[i], (size_t)limit_frames, &first, &end) && end > frames)
            frames = end;
    }
    if (frames <= 1)
        return PMM_ERR_NO_USABLE;

    size_t bytes = bitmap_words(frames) * sizeof(uint64_t);
    size_t need = bytes / PMM_FRAME_SIZE + (bytes % PMM_FRAME_SIZE != 0);

    /*
     * Pass 0 prefers memory above 1 MiB; pass 1 takes anything but frame 0.
     * The bitmap is filled before any region is marked, so it must not
     * touch a frame that another entry also claims: in a malformed map that
     * could be the kernel image or bootloader memory still in use.
     */
    const uint32_t blocking = ~MEMMAP_TYPE_BIT(MEM_USABLE);
    for (int pass = 0; pass < 2; pass++) {
        size_t floor = pass == 0 ? FRAMES_PER_MIB : 1;
        for (size_t i = 0; i < n; i++) {
            size_t first, end;
            if (regions[i].type != MEM_USABLE || !frames_inward(&regions[i], frames, &first, &end))
                continue;
            if (first < floor)
                first = floor;
            uint64_t cur = (uint64_t)first * PMM_FRAME_SIZE, stop;
            const uint64_t lim = (uint64_t)end * PMM_FRAME_SIZE;
            while (cur < lim &&
                   memmap_next_clear(regions, n, blocking, PMM_FRAME_SIZE, &cur, lim, &stop)) {
                if ((stop - cur) / PMM_FRAME_SIZE >= need) {
                    out->frames = frames;
                    out->bitmap_bytes = bytes;
                    out->bitmap_phys = cur;
                    return PMM_OK;
                }
                cur = stop;
            }
        }
    }
    return PMM_ERR_NO_ROOM;
}

void pmm_init(struct pmm *p, const struct pmm_layout *layout, uint64_t *storage,
              const struct memmap_region *regions, size_t n)
{
    *p = (struct pmm){
        .bitmap = storage,
        .frames = layout->frames,
        .bitmap_phys = layout->bitmap_phys,
        .bitmap_frames = layout->bitmap_bytes / PMM_FRAME_SIZE +
                         (layout->bitmap_bytes % PMM_FRAME_SIZE != 0),
        .regions = regions,
        .region_count = n,
        .allowed_types = 1u << MEM_USABLE,
    };
    bitmap_fill(storage, p->frames, true);

    size_t free_frames = 0;
    for (size_t i = 0; i < n; i++) {
        size_t first, end;
        if (regions[i].type == MEM_USABLE && frames_inward(&regions[i], p->frames, &first, &end))
            free_frames += bitmap_clear_range(storage, first, end - first);
    }
    /* Reserved wins over usable where the map overlaps itself. */
    for (size_t i = 0; i < n; i++) {
        size_t first, end;
        if (regions[i].type != MEM_USABLE &&
            frames_outward(&regions[i], p->frames, &first, &end))
            free_frames -= bitmap_set_range(storage, first, end - first);
    }
    free_frames -= bitmap_set_range(storage, 0, 1);
    p->managed_frames = free_frames;

    size_t bitmap_first = (size_t)(p->bitmap_phys / PMM_FRAME_SIZE);
    free_frames -= bitmap_set_range(storage, bitmap_first, p->bitmap_frames);
    p->free_frames = free_frames;
}

bool pmm_alloc(struct pmm *p, size_t count, size_t align_frames, uint64_t *phys_out)
{
    if (count == 0 || align_frames == 0 || (align_frames & (align_frames - 1)) != 0 ||
        count > p->free_frames)
        return false;

    size_t first;
    if (count == 1 && align_frames == 1) {
        first = bitmap_find_clear(p->bitmap, p->frames, p->hint);
        if (first >= p->frames) {
            p->hint = p->frames;
            return false;
        }
        p->bitmap[first / 64] |= 1ull << (first % 64);
        p->hint = first + 1;
    } else {
        first = bitmap_find_clear_run(p->bitmap, p->frames, p->hint, count, align_frames);
        if (first >= p->frames)
            return false;
        bitmap_set_range(p->bitmap, first, count);
    }
    p->free_frames -= count;
    *phys_out = (uint64_t)first * PMM_FRAME_SIZE;
    return true;
}

/* Frame 0 and the bitmap's own frames are never free, in any build. */
static bool range_is_pinned(const struct pmm *p, size_t first, size_t end)
{
    size_t bitmap_first = (size_t)(p->bitmap_phys / PMM_FRAME_SIZE);
    return first == 0 || (first < bitmap_first + p->bitmap_frames && end > bitmap_first);
}

/* Strict mode: is every frame of [first, end) inside a region of an allowed type? */
static bool range_is_ram(const struct pmm *p, size_t first, size_t end)
{
    size_t cur = first;
    while (cur < end) {
        size_t next = cur;
        for (size_t i = 0; i < p->region_count; i++) {
            size_t lo, hi;
            if (p->regions[i].type < 32 && (p->allowed_types >> p->regions[i].type & 1u) &&
                frames_inward(&p->regions[i], p->frames, &lo, &hi) && lo <= cur && cur < hi) {
                next = hi;
                break;
            }
        }
        if (next == cur)
            return false;
        cur = next;
    }
    return true;
}

enum pmm_status pmm_free(struct pmm *p, uint64_t phys, size_t count)
{
    if (phys % PMM_FRAME_SIZE != 0 || count == 0)
        return PMM_ERR_ALIGN;
    uint64_t f = phys / PMM_FRAME_SIZE;
    if (f >= p->frames || count > p->frames - f)
        return PMM_ERR_RANGE;
    size_t first = (size_t)f;
    /*
     * Their bits are set, so without this check a stray free would succeed
     * and hand out frame 0 (the "no frame" value) or the bitmap itself.
     * The check is O(1); the memory-map walk below stays debug-only.
     */
    if (range_is_pinned(p, first, first + count))
        return PMM_ERR_NOT_RAM;
    if (p->strict && !range_is_ram(p, first, first + count))
        return PMM_ERR_NOT_RAM;
    if (bitmap_count_set(p->bitmap, first, count) != count)
        return PMM_ERR_NOT_ALLOCATED;
    bitmap_clear_range(p->bitmap, first, count);
    p->free_frames += count;
    if (first < p->hint)
        p->hint = first;
    return PMM_OK;
}

/*
 * Free [first, end) minus every frame some blocking range covers: any
 * region of another type (outward), frame 0 and the bitmap. Walks the
 * range left to right; each step either skips a blocked stretch or frees
 * up to the next blocking start. O(n) per step, at most 2n + 1 steps.
 */
static size_t reclaim_range(struct pmm *p, size_t first, size_t end,
                            const struct memmap_region *regions, size_t n, uint32_t type)
{
    size_t bitmap_first = (size_t)(p->bitmap_phys / PMM_FRAME_SIZE);
    size_t freed = 0;
    size_t cur = first;
    while (cur < end) {
        size_t skip_to = cur, next = end;
        for (size_t i = 0; i <= n + 1; i++) {
            size_t lo, hi;
            if (i == n) {
                lo = 0;
                hi = 1;
            } else if (i == n + 1) {
                lo = bitmap_first;
                hi = bitmap_first + p->bitmap_frames;
            } else if (regions[i].type == type ||
                       !frames_outward(&regions[i], p->frames, &lo, &hi)) {
                continue;
            }
            if (lo <= cur && hi > cur) {
                if (hi > skip_to)
                    skip_to = hi;
            } else if (lo > cur && lo < next) {
                next = lo;
            }
        }
        if (skip_to > cur) {
            cur = skip_to;
            continue;
        }
        freed += bitmap_clear_range(p->bitmap, cur, next - cur);
        if (cur < p->hint)
            p->hint = cur;
        cur = next;
    }
    return freed;
}

size_t pmm_reclaim(struct pmm *p, const struct memmap_region *regions, size_t n,
                   uint32_t type)
{
    if (type == MEM_USABLE || type >= 32)
        return 0;
    size_t freed = 0;
    for (size_t i = 0; i < n; i++) {
        size_t first, end;
        if (regions[i].type == type && frames_inward(&regions[i], p->frames, &first, &end))
            freed += reclaim_range(p, first, end, regions, n, type);
    }
    p->free_frames += freed;
    p->managed_frames += freed;
    p->reclaimed_frames += freed;
    p->allowed_types |= 1u << type;
    return freed;
}

bool pmm_frame_used(const struct pmm *p, uint64_t phys)
{
    uint64_t f = phys / PMM_FRAME_SIZE;
    return f < p->frames && bitmap_test(p->bitmap, (size_t)f);
}

const char *pmm_status_str(enum pmm_status st)
{
    switch (st) {
    case PMM_OK:                return "ok";
    case PMM_ERR_NO_USABLE:     return "no usable memory";
    case PMM_ERR_NO_ROOM:       return "no usable region can hold the frame bitmap";
    case PMM_ERR_RANGE:         return "address outside tracked memory";
    case PMM_ERR_ALIGN:         return "address not frame-aligned or count is 0";
    case PMM_ERR_NOT_ALLOCATED: return "frame is not allocated (double free?)";
    case PMM_ERR_NOT_RAM:       return "frame is not allocatable RAM";
    }
    return "unknown";
}
