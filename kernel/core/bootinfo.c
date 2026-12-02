/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — Limine boot protocol interface and boot information validation.
 *
 * This is the only file that includes <limine.h>. Every response pointer and
 * value from the bootloader is treated as untrusted input: pointers must lie
 * in the higher half, counts are bounded, sizes are overflow-checked and
 * strings are copied with a length limit.
 *
 * Protocol: Limine base revision 6 (limine-protocol commit 877c2d4c,
 * bootloader v12.11.3). See docs/decisions/0002-limine-boot-protocol.md.
 */
#include <limine.h>
#include <xenon/bootinfo.h>
#include <xenon/compiler.h>
#include <xenon/log.h>
#include <xenon/panic.h>
#include <xenon/string.h>

#define XENON_LIMINE_BASE_REVISION 6
#define KERNEL_STACK_SIZE          (64 * 1024)

/* Lowest canonical higher-half address (48-bit and 57-bit paging). */
#define HIGHER_HALF_START_4LVL     0xffff800000000000ull
#define HIGHER_HALF_START_5LVL     0xff00000000000000ull

/* ---- Limine requests (scanned by the bootloader between the markers) ---- */

XN_USED XN_SECTION(".limine_requests_start")
static volatile uint64_t requests_start[] = LIMINE_REQUESTS_START_MARKER;

XN_USED XN_SECTION(".limine_requests")
static volatile uint64_t base_revision[] = LIMINE_BASE_REVISION(XENON_LIMINE_BASE_REVISION);

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_stack_size_request stack_size_request = {
    .id = LIMINE_STACK_SIZE_REQUEST_ID, .revision = 0, .stack_size = KERNEL_STACK_SIZE,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_bootloader_info_request bootloader_info_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_firmware_type_request firmware_type_request = {
    .id = LIMINE_FIRMWARE_TYPE_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_executable_address_request executable_address_request = {
    .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_date_at_boot_request date_at_boot_request = {
    .id = LIMINE_DATE_AT_BOOT_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_bootloader_performance_request performance_request = {
    .id = LIMINE_BOOTLOADER_PERFORMANCE_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_tsc_frequency_request tsc_frequency_request = {
    .id = LIMINE_TSC_FREQUENCY_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests")
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID, .revision = 0,
};

XN_USED XN_SECTION(".limine_requests_end")
static volatile uint64_t requests_end[] = LIMINE_REQUESTS_END_MARKER;

/* ---- Validation helpers ---- */

static struct boot_info info;

const struct boot_info *bootinfo(void)
{
    return &info;
}

const char *firmware_type_name(enum firmware_type fw)
{
    switch (fw) {
    case FIRMWARE_BIOS:   return "BIOS";
    case FIRMWARE_UEFI32: return "UEFI (32-bit)";
    case FIRMWARE_UEFI64: return "UEFI (64-bit)";
    default:              return "unknown";
    }
}

/*
 * A bootloader-provided pointer is acceptable if it is non-NULL, in the
 * higher half (HHDM or kernel image), and the object does not wrap the
 * address space. This catches garbage and physical (non-HHDM) addresses.
 */
static bool ptr_ok(const volatile void *p, uint64_t size)
{
    uint64_t a = (uint64_t)(uintptr_t)p;
    if (a == 0 || a < HIGHER_HALF_START_5LVL)
        return false;
    if (info.hhdm_offset != 0 && a < info.hhdm_offset)
        return false;
    return size <= UINT64_MAX - a;
}

/* Bounded copy of a bootloader string; returns false if it is invalid. */
static bool copy_string(char *dst, size_t cap, const char *src)
{
    if (!ptr_ok(src, 1))
        return false;
    size_t n = strnlen(src, cap - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
    for (size_t i = 0; i < n; i++) {
        if (dst[i] < 0x20 || dst[i] > 0x7E)
            dst[i] = '?';   /* keep output printable */
    }
    return true;
}

static uint32_t convert_memmap_type(uint64_t limine_type)
{
    switch (limine_type) {
    case LIMINE_MEMMAP_USABLE:                 return MEM_USABLE;
    case LIMINE_MEMMAP_RESERVED:               return MEM_RESERVED;
    case LIMINE_MEMMAP_ACPI_RECLAIMABLE:       return MEM_ACPI_RECLAIMABLE;
    case LIMINE_MEMMAP_ACPI_NVS:               return MEM_ACPI_NVS;
    case LIMINE_MEMMAP_BAD_MEMORY:             return MEM_BAD;
    case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE: return MEM_BOOTLOADER_RECLAIMABLE;
    case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES: return MEM_KERNEL_AND_MODULES;
    case LIMINE_MEMMAP_FRAMEBUFFER:            return MEM_FRAMEBUFFER;
    case LIMINE_MEMMAP_RESERVED_MAPPED:        return MEM_RESERVED_MAPPED;
    default:                                   return MEM_UNKNOWN;
    }
}

/* ---- Individual responses ---- */

static void check_base_revision(void)
{
    if (!LIMINE_BASE_REVISION_SUPPORTED(base_revision))
        panic("bootloader does not support Limine base revision %d",
              XENON_LIMINE_BASE_REVISION);
    if (!LIMINE_LOADED_BASE_REVISION_VALID(base_revision))
        panic("bootloader did not report the loaded base revision");
    info.base_revision = LIMINE_LOADED_BASE_REVISION(base_revision);
    if (info.base_revision != XENON_LIMINE_BASE_REVISION)
        panic("kernel loaded with base revision %llu, expected %d",
              (unsigned long long)info.base_revision, XENON_LIMINE_BASE_REVISION);
}

static void read_hhdm(void)
{
    struct limine_hhdm_response *r = hhdm_request.response;
    /* The HHDM response itself is validated against the generic bound only. */
    if (!ptr_ok(r, sizeof(*r)))
        panic("bootloader provided no valid HHDM response");
    uint64_t off = r->offset;
    if (off < HIGHER_HALF_START_5LVL || (off & 0xFFF))
        panic("invalid HHDM offset %p", (void *)(uintptr_t)off);
    info.hhdm_offset = off;
}

static void read_memmap(void)
{
    struct limine_memmap_response *r = memmap_request.response;
    if (!ptr_ok(r, sizeof(*r)))
        panic("bootloader provided no valid memory map");
    uint64_t count = r->entry_count;
    if (count == 0)
        panic("bootloader memory map is empty");
    if (count > UINT64_MAX / sizeof(void *) ||
        !ptr_ok(r->entries, count * sizeof(void *)))
        panic("memory map entry array is invalid");

    info.memmap_reported = (size_t)count;
    size_t keep = count < BOOTINFO_MAX_MEMMAP ? (size_t)count : BOOTINFO_MAX_MEMMAP;
    for (size_t i = 0; i < keep; i++) {
        struct limine_memmap_entry *e = r->entries[i];
        if (!ptr_ok(e, sizeof(*e)))
            panic("memory map entry %zu has an invalid pointer", i);
        info.memmap[i] = (struct memmap_region){
            .base = e->base, .length = e->length, .type = convert_memmap_type(e->type),
        };
    }
    info.memmap_count = keep;

    size_t bad = 0;
    enum memmap_status st = memmap_analyze(info.memmap, keep, &info.memmap_summary, &bad);
    if (st == MEMMAP_ERR_OVERFLOW)
        panic("memory map entry %zu overflows the address space", bad);
    if (st != MEMMAP_OK)
        panic("memory map validation failed (status %d)", (int)st);

    const struct memmap_summary *s = &info.memmap_summary;
    if (keep < count)
        log_warn("memory map has %llu entries; only the first %zu are tracked",
                 (unsigned long long)count, keep);
    if (s->unsorted || s->overlaps)
        log_warn("memory map anomalies: %u unsorted, %u overlapping entries",
                 s->unsorted, s->overlaps);
    if (s->misaligned)
        log_warn("memory map has %u usable/reclaimable entries not 4 KiB aligned",
                 s->misaligned);
    if (s->zero_length)
        log_warn("memory map has %u zero-length entries", s->zero_length);
}

static void read_framebuffer(void)
{
    struct limine_framebuffer_response *r = framebuffer_request.response;
    if (r == 0)
        return;     /* headless: legitimate, reported by the caller */
    if (!ptr_ok(r, sizeof(*r)) || r->framebuffer_count == 0 ||
        r->framebuffer_count > 64 ||
        !ptr_ok(r->framebuffers, r->framebuffer_count * sizeof(void *))) {
        log_warn("framebuffer response is malformed; ignoring it");
        return;
    }
    struct limine_framebuffer *fb = r->framebuffers[0];
    if (!ptr_ok(fb, sizeof(*fb))) {
        log_warn("framebuffer descriptor pointer is invalid; ignoring it");
        return;
    }
    info.framebuffer_count = r->framebuffer_count;
    info.framebuffer = (struct fb_desc){
        .address = fb->address,
        .width = fb->width,
        .height = fb->height,
        .pitch = fb->pitch,
        .bpp = fb->bpp,
        .rgb_model = fb->memory_model == LIMINE_FRAMEBUFFER_RGB,
        .red_size = fb->red_mask_size,     .red_shift = fb->red_mask_shift,
        .green_size = fb->green_mask_size, .green_shift = fb->green_mask_shift,
        .blue_size = fb->blue_mask_size,   .blue_shift = fb->blue_mask_shift,
    };
    /* The pixel memory must lie inside the HHDM and not wrap. */
    if (fb->height != 0 && fb->pitch > UINT64_MAX / fb->height) {
        log_warn("framebuffer size overflows; ignoring it");
        return;
    }
    if (!ptr_ok(fb->address, fb->pitch * fb->height)) {
        log_warn("framebuffer address %p is outside the higher half; ignoring it",
                 fb->address);
        return;
    }
    info.has_framebuffer = true;
}

static void read_optional(void)
{
    struct limine_bootloader_info_response *bl = bootloader_info_request.response;
    if (ptr_ok(bl, sizeof(*bl))) {
        if (!copy_string(info.bootloader_name, sizeof(info.bootloader_name), bl->name) ||
            !copy_string(info.bootloader_version, sizeof(info.bootloader_version),
                         bl->version)) {
            info.bootloader_name[0] = info.bootloader_version[0] = '\0';
            log_warn("bootloader info strings are invalid");
        }
    }

    struct limine_firmware_type_response *fw = firmware_type_request.response;
    if (ptr_ok(fw, sizeof(*fw))) {
        switch (fw->firmware_type) {
        case LIMINE_FIRMWARE_TYPE_X86BIOS: info.firmware = FIRMWARE_BIOS; break;
        case LIMINE_FIRMWARE_TYPE_EFI32:   info.firmware = FIRMWARE_UEFI32; break;
        case LIMINE_FIRMWARE_TYPE_EFI64:   info.firmware = FIRMWARE_UEFI64; break;
        default:                           info.firmware = FIRMWARE_UNKNOWN; break;
        }
    }

    struct limine_executable_address_response *ea = executable_address_request.response;
    if (ptr_ok(ea, sizeof(*ea))) {
        info.has_kernel_address = true;
        info.kernel_phys_base = ea->physical_base;
        info.kernel_virt_base = ea->virtual_base;
    }

    struct limine_date_at_boot_response *date = date_at_boot_request.response;
    if (ptr_ok(date, sizeof(*date))) {
        info.has_boot_time = true;
        info.boot_unix_time = date->timestamp;
    }

    /*
     * Base revisions >= 3 report the RSDP as a physical address (the HHDM
     * no longer covers the firmware areas that hold it). An HHDM address is
     * converted rather than rejected, so either encoding is handled. The
     * ACPI code validates the table itself.
     */
    struct limine_rsdp_response *rsdp = rsdp_request.response;
    if (ptr_ok(rsdp, sizeof(*rsdp))) {
        uint64_t a = (uint64_t)(uintptr_t)rsdp->address;
        if (a >= info.hhdm_offset)
            a -= info.hhdm_offset;
        if (a != 0 && a < (1ull << 52)) {
            info.has_rsdp = true;
            info.rsdp_phys = a;
        } else {
            log_warn("ignoring invalid RSDP address %p", rsdp->address);
        }
    }

    struct limine_tsc_frequency_response *tsc = tsc_frequency_request.response;
    if (ptr_ok(tsc, sizeof(*tsc))) {
        uint64_t hz = tsc->frequency;
        /* Accept 1 MHz .. ~1.1 THz; outside that the value is nonsense
         * (and the clock's overflow-free conversion relies on hz < 2^40). */
        if (hz >= 1000000u && hz < (1ull << 40)) {
            info.has_tsc_frequency = true;
            info.tsc_frequency_hz = hz;
        } else {
            log_warn("ignoring implausible TSC frequency %llu Hz", (unsigned long long)hz);
        }
    }

    struct limine_bootloader_performance_response *perf = performance_request.response;
    if (ptr_ok(perf, sizeof(*perf))) {
        if (perf->init_usec >= perf->reset_usec && perf->exec_usec >= perf->init_usec) {
            info.has_loader_timing = true;
            info.loader_reset_us = perf->reset_usec;
            info.loader_init_us = perf->init_usec;
            info.loader_exec_us = perf->exec_usec;
        } else {
            log_warn("bootloader performance timestamps are not monotonic; ignoring them");
        }
    }
}

void bootinfo_init(void)
{
    check_base_revision();
    read_hhdm();        /* first: ptr_ok() uses the HHDM offset */
    read_memmap();
    read_framebuffer();
    read_optional();
    if (stack_size_request.response == 0)
        log_warn("bootloader did not acknowledge the %u KiB stack request",
                 (unsigned)(KERNEL_STACK_SIZE / 1024));
}
