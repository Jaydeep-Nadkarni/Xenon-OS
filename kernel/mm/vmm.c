/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel virtual memory (implements xenon/vmm.h and
 * xenon/physmap.h).
 *
 * vmm_init() builds the kernel's own page tables from scratch: the direct
 * map, the framebuffer and the kernel image. Before loading them it checks
 * that every kernel page and the current stack translate to the same
 * physical frames under the bootloader's tables and the new ones, so the
 * CR3 switch cannot pull memory out from under the running code.
 *
 * Kernel virtual area (KVA): one bit per 4 KiB page of a 256 MiB window,
 * first-fit. vmm_alloc areas carry an unmapped guard page below them and
 * are recorded in a small table so faults can name them. physmap mappings
 * map device or firmware memory that the frame allocator does not own.
 */
#include <arch/cpu.h>
#include <arch/mmu.h>
#include <xenon/bitmap.h>
#include <xenon/format.h>
#include <xenon/kernel.h>
#include <xenon/log.h>
#include <xenon/mm.h>
#include <xenon/panic.h>
#include <xenon/physmap.h>
#include <xenon/string.h>
#include <xenon/units.h>
#include <xenon/vmm.h>

#define VMM_MAX_AREAS   32u
#define KVA_END         (VMM_KVA_BASE + (uint64_t)VMM_KVA_PAGES * PAGE_SIZE)
#define FB_MAX_BYTES    (512ull << 20)

struct vm_area {
    uint64_t base;          /* first mapped page; the guard page is below */
    size_t pages;           /* 0: slot unused */
    const char *tag;
};

static struct {
    bool ready;
    bool fb_mapped;
    uint64_t root;
    uint64_t hhdm;
    uint64_t phys_limit;    /* 1 << MAXPHYADDR */
    struct arch_mmu_info mmu;
    struct vmm_stats st;
} vm;

static uint64_t kva_bitmap[VMM_KVA_PAGES / 64];
static struct vm_area areas[VMM_MAX_AREAS];

static uint64_t align_up(uint64_t v, uint64_t a)
{
    return (v + a - 1) & ~(a - 1);
}

/*
 * Map [va, va + size) to [pa, ...). 2 MiB pages are used where both
 * addresses are 2 MiB-aligned and a whole 2 MiB remains; the rest uses
 * 4 KiB pages. With allow_existing, pages that are already mapped are
 * skipped (overlapping memory-map entries); otherwise that is a bug.
 */
static void map_range(uint64_t va, uint64_t pa, uint64_t size, unsigned flags,
                      bool allow_existing, bool direct_map)
{
    uint64_t done = 0;
    while (done < size) {
        uint64_t v = va + done, p = pa + done;
        enum pt_status st;
        if (((v | p) & (PT_PAGE_2M - 1)) == 0 && size - done >= PT_PAGE_2M) {
            st = arch_mmu_map(vm.root, v, p, PT_PAGE_2M, flags);
            if (st == PT_OK) {
                if (direct_map) {
                    vm.st.direct_map_bytes += PT_PAGE_2M;
                    vm.st.direct_map_large_pages++;
                }
                done += PT_PAGE_2M;
                continue;
            }
            if (st != PT_ERR_MAPPED && st != PT_ERR_LARGE)
                panic("VMM: mapping %p -> %p (2 MiB): %s", (void *)(uintptr_t)v,
                      (void *)(uintptr_t)p, pt_status_str(st));
            /* Something is already mapped in this 2 MiB: fall back to 4 KiB. */
        }
        st = arch_mmu_map(vm.root, v, p, PT_PAGE_4K, flags);
        if (st == PT_OK) {
            if (direct_map)
                vm.st.direct_map_bytes += PT_PAGE_4K;
        } else if (!(allow_existing && (st == PT_ERR_MAPPED || st == PT_ERR_LARGE))) {
            panic("VMM: mapping %p -> %p: %s", (void *)(uintptr_t)v, (void *)(uintptr_t)p,
                  pt_status_str(st));
        }
        done += PT_PAGE_4K;
    }
}

/*
 * Map usable and bootloader-reclaimable RAM. Any page that another entry
 * also claims is left out ("reserved wins", as in the frame allocator): if
 * a malformed map let a usable entry overlap the kernel image, mapping it
 * would create a writable alias of kernel code and break W^X.
 */
static void map_direct(const struct boot_info *bi)
{
    const uint32_t ram = MEMMAP_TYPE_BIT(MEM_USABLE) | MEMMAP_TYPE_BIT(MEM_BOOTLOADER_RECLAIMABLE);
    for (size_t i = 0; i < bi->memmap_count; i++) {
        const struct memmap_region *r = &bi->memmap[i];
        if (r->type != MEM_USABLE && r->type != MEM_BOOTLOADER_RECLAIMABLE)
            continue;
        uint64_t end = r->length > UINT64_MAX - r->base ? UINT64_MAX : r->base + r->length;
        uint64_t cur = align_up(r->base, PAGE_SIZE);
        uint64_t hi = end & ~(uint64_t)(PAGE_SIZE - 1);
        if (hi > vm.phys_limit)
            hi = vm.phys_limit;
        uint64_t stop;
        while (cur < hi && memmap_next_clear(bi->memmap, bi->memmap_count, ~ram, PAGE_SIZE,
                                             &cur, hi, &stop)) {
            map_range(vm.hhdm + cur, cur, stop - cur, VM_WRITE | VM_CACHE_WB, true, true);
            cur = stop;
        }
    }
}

static void map_framebuffer(const struct boot_info *bi)
{
    if (!bi->has_framebuffer)
        return;
    const struct fb_desc *d = &bi->framebuffer;
    uint64_t va = (uint64_t)(uintptr_t)d->address;
    if (va < vm.hhdm || d->pitch == 0 || d->height == 0 || d->pitch > FB_MAX_BYTES / d->height) {
        log_warn("Framebuffer at %p (pitch %llu, height %llu) cannot be mapped", d->address,
                 (unsigned long long)d->pitch, (unsigned long long)d->height);
        return;
    }
    uint64_t pa = va - vm.hhdm;
    uint64_t size = d->pitch * d->height;
    if (pa >= vm.phys_limit || size > vm.phys_limit - pa) {
        log_warn("Framebuffer at physical %p is beyond the physical address width",
                 (void *)(uintptr_t)pa);
        return;
    }
    uint64_t first = pa & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t end = align_up(pa + size, PAGE_SIZE);
    map_range(vm.hhdm + first, first, end - first, VM_WRITE | VM_CACHE_WC, true, true);
    vm.fb_mapped = true;
}

/* The bootloader's translation of `va` must equal `pa`: the switch keeps it. */
static void check_same(uint64_t old_root, uint64_t va, uint64_t pa, const char *what)
{
    struct arch_mmu_lookup l;
    if (!arch_mmu_translate(old_root, va, &l) || l.phys != pa)
        panic("VMM: %s page %p maps to %p under the bootloader's tables, expected %p", what,
              (void *)(uintptr_t)va, (void *)(uintptr_t)(l.present ? l.phys : 0),
              (void *)(uintptr_t)pa);
}

static void map_kernel(const struct boot_info *bi, uint64_t old_root)
{
    if (!bi->has_kernel_address)
        panic("VMM: the bootloader did not report the kernel's physical address");
    uint64_t vbase = bi->kernel_virt_base, pbase = bi->kernel_phys_base;
    if (vbase != (uint64_t)(uintptr_t)__kernel_start || (pbase & (PAGE_SIZE - 1)))
        panic("VMM: kernel loaded at %p (phys %p), linked at %p", (void *)(uintptr_t)vbase,
              (void *)(uintptr_t)pbase, (void *)__kernel_start);

    /* Section starts are page-aligned by linker.ld; padding takes the earlier section's rights. */
    const struct {
        const char *start, *end;
        unsigned flags;
    } sections[] = {
        { __kernel_start, __text_start, 0 },                /* Limine requests: R */
        { __text_start, __rodata_start, VM_EXEC },          /* R-X */
        { __rodata_start, __data_start, 0 },                /* R-- */
        { __data_start, __kernel_end, VM_WRITE },           /* RW- */
    };
    for (size_t s = 0; s < XN_ARRAY_SIZE(sections); s++) {
        uint64_t start = (uint64_t)(uintptr_t)sections[s].start;
        uint64_t end = align_up((uint64_t)(uintptr_t)sections[s].end, PAGE_SIZE);
        for (uint64_t v = start; v < end; v += PAGE_SIZE) {
            uint64_t p = v - vbase + pbase;
            check_same(old_root, v, p, "kernel");
            enum pt_status st = arch_mmu_map(vm.root, v, p, PT_PAGE_4K,
                                             sections[s].flags | VM_CACHE_WB);
            if (st != PT_OK)
                panic("VMM: mapping kernel page %p: %s", (void *)(uintptr_t)v,
                      pt_status_str(st));
        }
    }
}

/* The stack in use (bootloader memory, via the HHDM) must survive the switch. */
static void check_stack(uint64_t old_root)
{
    uint64_t rsp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(rsp));
    uint64_t page = rsp & ~(uint64_t)(PAGE_SIZE - 1);
    for (uint64_t v = page - PAGE_SIZE; v <= page + PAGE_SIZE; v += PAGE_SIZE) {
        struct arch_mmu_lookup now;
        if (!arch_mmu_translate(old_root, v, &now))
            continue;               /* past the top of the boot stack */
        check_same(vm.root, v, now.phys, "boot stack");
    }
}

void vmm_init(const struct boot_info *bi)
{
    vm.hhdm = bi->hhdm_offset;
    arch_mmu_init(vm.hhdm, mm_alloc_table_frame, &vm.mmu);
    vm.phys_limit = 1ull << vm.mmu.phys_addr_bits;
    vm.st.paging_levels = vm.mmu.levels;
    vm.st.nx = vm.mmu.nx;
    vm.st.pat_reprogrammed = vm.mmu.pat_reprogrammed;
    vm.st.pat_before = vm.mmu.pat_before;

    uint64_t old_root = arch_mmu_current_root();
    vm.root = mm_alloc_table_frame();
    if (vm.root == 0)
        panic("VMM: no memory for the top-level page table");

    map_direct(bi);
    map_framebuffer(bi);
    map_kernel(bi, old_root);
    check_stack(old_root);

    arch_mmu_activate(vm.root);
    vm.ready = true;

    char direct[32];
    format_bytes(direct, sizeof(direct), vm.st.direct_map_bytes);
    log_info("Paging: kernel page tables active (%u-level, direct map %s, %zu x 2 MiB pages)",
             vm.mmu.levels, direct, vm.st.direct_map_large_pages);
    if (vm.mmu.pat_reprogrammed)
        log_info("Kernel image mapped W^X: text R-X, rodata R--, data RW-%s; PAT set (was %p)",
                 vm.mmu.nx ? ", NX" : " (no NX: CPU lacks it)",
                 (void *)(uintptr_t)vm.mmu.pat_before);
    else
        log_info("Kernel image mapped W^X: text R-X, rodata R--, data RW-%s; PAT unchanged",
                 vm.mmu.nx ? ", NX" : " (no NX: CPU lacks it)");
}

/* ---- kernel virtual area ---- */

static bool kva_reserve(size_t pages, uint64_t *va)
{
    size_t i = bitmap_find_clear_run(kva_bitmap, VMM_KVA_PAGES, 0, pages, 1);
    if (i >= VMM_KVA_PAGES)
        return false;
    bitmap_set_range(kva_bitmap, i, pages);
    vm.st.kva_pages_reserved += pages;
    *va = VMM_KVA_BASE + (uint64_t)i * PAGE_SIZE;
    return true;
}

static void kva_release(uint64_t va, size_t pages)
{
    size_t i = (size_t)((va - VMM_KVA_BASE) / PAGE_SIZE);
    if (va < VMM_KVA_BASE || i > VMM_KVA_PAGES || pages > VMM_KVA_PAGES - i ||
        bitmap_count_set(kva_bitmap, i, pages) != pages)
        panic("VMM: releasing kernel virtual range %p (+%zu pages) that is not reserved",
              (void *)(uintptr_t)va, pages);
    bitmap_clear_range(kva_bitmap, i, pages);
    vm.st.kva_pages_reserved -= pages;
}

/* Unmap `pages` pages at va; free their frames if `owned`. */
static void unmap_pages(uint64_t va, size_t pages, bool owned)
{
    for (size_t i = 0; i < pages; i++) {
        uint64_t pa;
        enum pt_status st = arch_mmu_unmap(vm.root, va + i * PAGE_SIZE, &pa);
        if (st != PT_OK)
            panic("VMM: unmapping %p: %s", (void *)(uintptr_t)(va + i * PAGE_SIZE),
                  pt_status_str(st));
        if (owned)
            page_free_phys(pa, 1);
    }
}

void *vmm_alloc(size_t pages, unsigned vm_flags, const char *tag)
{
    if (!vm.ready)
        panic("vmm_alloc before vmm_init");
    if (pages == 0 || pages >= VMM_KVA_PAGES)
        return 0;
    struct vm_area *slot = 0;
    for (size_t i = 0; i < VMM_MAX_AREAS && !slot; i++)
        if (areas[i].pages == 0)
            slot = &areas[i];
    uint64_t base;
    if (!slot || !kva_reserve(pages + 1, &base))
        return 0;

    uint64_t va = base + PAGE_SIZE;     /* base itself stays unmapped: the guard page */
    for (size_t i = 0; i < pages; i++) {
        uint64_t phys = page_alloc_phys(1);
        enum pt_status st = phys ? arch_mmu_map(vm.root, va + i * PAGE_SIZE, phys, PT_PAGE_4K,
                                                vm_flags)
                                 : PT_ERR_NOMEM;
        if (st != PT_OK) {
            if (phys)
                page_free_phys(phys, 1);
            if (st != PT_ERR_NOMEM)
                panic("vmm_alloc: mapping %p: %s", (void *)(uintptr_t)(va + i * PAGE_SIZE),
                      pt_status_str(st));
            unmap_pages(va, i, true);
            kva_release(base, pages + 1);
            return 0;
        }
    }
    memset((void *)(uintptr_t)va, 0, pages * PAGE_SIZE);
    *slot = (struct vm_area){ va, pages, tag };
    vm.st.kva_pages_mapped += pages;
    vm.st.areas++;
    return (void *)(uintptr_t)va;
}

void vmm_free(void *p, size_t pages)
{
    uint64_t va = (uint64_t)(uintptr_t)p;
    struct vm_area *a = 0;
    for (size_t i = 0; i < VMM_MAX_AREAS && !a; i++)
        if (areas[i].pages && areas[i].base == va)
            a = &areas[i];
    if (!a || a->pages != pages)
        panic("vmm_free(%p, %zu): not an area from vmm_alloc", p, pages);
    unmap_pages(va, pages, true);
    kva_release(va - PAGE_SIZE, pages + 1);
    vm.st.kva_pages_mapped -= pages;
    vm.st.areas--;
    *a = (struct vm_area){ 0 };
}

/* ---- physmap (xenon/physmap.h) ---- */

void *physmap_map(uint64_t phys, size_t size, enum physmap_kind kind)
{
    if (!vm.ready)
        panic("physmap_map before vmm_init");
    if (size == 0 || phys >= vm.phys_limit || size > vm.phys_limit - phys)
        return 0;
    uint64_t first = phys & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t span = (phys - first) + size;
    uint64_t pages = span / PAGE_SIZE + (span % PAGE_SIZE != 0);
    if (pages > VMM_KVA_PAGES / 4)
        return 0;
    /*
     * Device addresses come from firmware tables (the MADT) and are
     * untrusted. A writable uncached mapping of RAM would alias kernel
     * memory (bypassing W^X) with a conflicting memory type, so refuse it.
     * Read-only firmware-table mappings may cover RAM: they are WB, like
     * the direct map, and cannot write.
     */
    if (kind == PHYSMAP_MMIO) {
        const struct boot_info *bi = bootinfo();
        if (memmap_overlaps(bi->memmap, bi->memmap_count, first, pages * PAGE_SIZE,
                            MEMMAP_RAM_TYPES)) {
            log_warn("Refusing device mapping of %p-%p: it overlaps RAM in the memory map",
                     (void *)(uintptr_t)first, (void *)(uintptr_t)(first + pages * PAGE_SIZE));
            return 0;
        }
    }
    uint64_t va;
    if (!kva_reserve((size_t)pages, &va))
        return 0;
    unsigned flags = kind == PHYSMAP_MMIO ? (VM_WRITE | VM_CACHE_UC) : VM_CACHE_WB;
    for (size_t i = 0; i < pages; i++) {
        enum pt_status st = arch_mmu_map(vm.root, va + i * PAGE_SIZE, first + i * PAGE_SIZE,
                                         PT_PAGE_4K, flags);
        if (st != PT_OK) {
            if (st != PT_ERR_NOMEM)
                panic("physmap_map: mapping %p: %s", (void *)(uintptr_t)(va + i * PAGE_SIZE),
                      pt_status_str(st));
            unmap_pages(va, i, false);
            kva_release(va, (size_t)pages);
            return 0;
        }
    }
    vm.st.physmap_pages += pages;
    vm.st.kva_pages_mapped += pages;
    return (void *)(uintptr_t)(va + (phys - first));
}

void physmap_unmap(void *virt, size_t size)
{
    uint64_t v = (uint64_t)(uintptr_t)virt;
    if (v < VMM_KVA_BASE || v >= KVA_END || size == 0)
        panic("physmap_unmap of %p (size %zu) is outside the kernel virtual area", virt, size);
    uint64_t first = v & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t span = (v - first) + size;
    uint64_t pages = span / PAGE_SIZE + (span % PAGE_SIZE != 0);
    if (pages > (KVA_END - first) / PAGE_SIZE)
        panic("physmap_unmap size %zu overruns the kernel virtual area", size);
    for (size_t i = 0; i < VMM_MAX_AREAS; i++)
        if (areas[i].pages && first < areas[i].base + areas[i].pages * PAGE_SIZE &&
            first + pages * PAGE_SIZE > areas[i].base - PAGE_SIZE)
            panic("physmap_unmap of %p overlaps the vmm_alloc area '%s'", virt, areas[i].tag);
    unmap_pages(first, (size_t)pages, false);
    kva_release(first, (size_t)pages);
    vm.st.physmap_pages -= pages;
    vm.st.kva_pages_mapped -= pages;
}

/* ---- diagnostics ---- */

static const char *cache_name(unsigned flags)
{
    switch (flags & VM_CACHE_MASK) {
    case VM_CACHE_WB: return "write-back";
    case VM_CACHE_WC: return "write-combining";
    case VM_CACHE_UC: return "uncached";
    default:          return "other cache type";
    }
}

size_t vmm_describe(uint64_t addr, char *buf, size_t size)
{
    size_t n = 0;
#define PUT(...) \
    do { if (n < size) n += ksnprintf(buf + n, size - n, __VA_ARGS__); } while (0)
    if (size)
        buf[0] = '\0';
    if (!vm.ready) {
        PUT("memory manager not initialised");
        return n;
    }
    if (!pt_canonical(vm.mmu.levels, addr)) {
        PUT("non-canonical address");
        return n;
    }

    uint64_t kstart = (uint64_t)(uintptr_t)__kernel_start;
    uint64_t kend = align_up((uint64_t)(uintptr_t)__kernel_end, PAGE_SIZE);
    if (addr < PAGE_SIZE) {
        PUT("NULL page (never mapped)");
    } else if (!(addr >> 63)) {
        PUT("lower half (user space; nothing is mapped there)");
    } else if (addr >= kstart && addr < kend) {
        const char *sec = addr < (uint64_t)(uintptr_t)__text_start     ? "bootloader requests (read-only)"
                        : addr < (uint64_t)(uintptr_t)__rodata_start   ? "kernel .text (read/execute)"
                        : addr < (uint64_t)(uintptr_t)__data_start     ? "kernel .rodata (read-only)"
                        : addr < (uint64_t)(uintptr_t)__bss_start      ? "kernel .data (read/write)"
                                                                       : "kernel .bss (read/write)";
        PUT("%s", sec);
    } else if (addr >= VMM_KVA_BASE && addr < KVA_END) {
        const struct vm_area *hit = 0;
        bool guard = false;
        for (size_t i = 0; i < VMM_MAX_AREAS && !hit; i++) {
            const struct vm_area *a = &areas[i];
            if (!a->pages)
                continue;
            if (addr >= a->base - PAGE_SIZE && addr < a->base) {
                hit = a;
                guard = true;
            } else if (addr >= a->base && addr < a->base + a->pages * PAGE_SIZE) {
                hit = a;
            }
        }
        size_t page = (size_t)((addr - VMM_KVA_BASE) / PAGE_SIZE);
        if (hit && guard)
            PUT("guard page below '%s' (%p-%p): overflow of that area", hit->tag,
                (void *)(uintptr_t)hit->base,
                (void *)(uintptr_t)(hit->base + hit->pages * PAGE_SIZE));
        else if (hit)
            PUT("kernel virtual area '%s'", hit->tag);
        else if (bitmap_test(kva_bitmap, page))
            PUT("kernel virtual area: device or firmware mapping");
        else
            PUT("kernel virtual area, unallocated");
    } else if (addr >= vm.hhdm && addr - vm.hhdm < vm.phys_limit) {
        uint64_t pa = addr - vm.hhdm;
        const struct boot_info *bi = bootinfo();
        const char *type = "no memory-map entry";
        for (size_t i = 0; i < bi->memmap_count; i++) {
            const struct memmap_region *r = &bi->memmap[i];
            if (pa >= r->base && pa - r->base < r->length)
                type = memmap_type_name(r->type);
        }
        PUT("direct map of physical %p (%s)", (void *)(uintptr_t)pa, type);
    } else {
        PUT("unused kernel address space");
    }

    struct arch_mmu_lookup l;
    if (arch_mmu_translate(arch_mmu_current_root(), addr, &l))
        PUT("; mapped: %s page -> %p, %s%s, %s",
            l.page_size == PT_PAGE_4K ? "4 KiB" : l.page_size == PT_PAGE_2M ? "2 MiB" : "1 GiB",
            (void *)(uintptr_t)l.phys, (l.vm_flags & VM_WRITE) ? "RW" : "R-",
            (l.vm_flags & VM_EXEC) ? "X" : " NX", cache_name(l.vm_flags));
    else
        PUT("; not mapped");
#undef PUT
    return n < size ? n : (size ? size - 1 : 0);
}

bool vmm_translate(uint64_t va, uint64_t *phys, unsigned *vm_flags)
{
    struct arch_mmu_lookup l;
    if (!vm.ready || !arch_mmu_translate(arch_mmu_current_root(), va, &l))
        return false;
    if (phys)
        *phys = l.phys;
    if (vm_flags)
        *vm_flags = l.vm_flags;
    return true;
}

bool vmm_framebuffer_mapped(void)
{
    return vm.fb_mapped;
}

struct vmm_stats vmm_stats(void)
{
    struct vmm_stats s = vm.st;
    s.page_table_frames = mm_stats().table_frames;
    return s;
}
