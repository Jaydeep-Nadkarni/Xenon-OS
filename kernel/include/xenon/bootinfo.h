/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — validated boot information.
 *
 * bootinfo.c is the only part of the kernel that knows the Limine protocol.
 * It checks every response before exposing it here; the rest of the kernel
 * consumes this bootloader-independent view.
 */
#ifndef XENON_BOOTINFO_H
#define XENON_BOOTINFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xenon/drivers/framebuffer.h>
#include <xenon/memmap.h>

#define BOOTINFO_MAX_MEMMAP 512

enum firmware_type {
    FIRMWARE_UNKNOWN = 0,
    FIRMWARE_BIOS,
    FIRMWARE_UEFI32,
    FIRMWARE_UEFI64,
};

struct boot_info {
    uint64_t base_revision;         /* revision the bootloader actually used */

    char bootloader_name[32];       /* "" if not provided */
    char bootloader_version[32];

    enum firmware_type firmware;

    uint64_t hhdm_offset;

    bool has_framebuffer;
    uint64_t framebuffer_count;
    struct fb_desc framebuffer;     /* first framebuffer, unvalidated geometry */

    size_t memmap_count;            /* entries stored in memmap[] */
    size_t memmap_reported;         /* entries the bootloader reported */
    struct memmap_region memmap[BOOTINFO_MAX_MEMMAP];
    struct memmap_summary memmap_summary;

    bool has_kernel_address;
    uint64_t kernel_phys_base;
    uint64_t kernel_virt_base;

    bool has_rsdp;
    uint64_t rsdp_phys;             /* physical address of the ACPI RSDP */

    bool has_tsc_frequency;
    uint64_t tsc_frequency_hz;

    bool has_boot_time;
    int64_t boot_unix_time;         /* seconds, from the RTC */

    bool has_loader_timing;         /* microseconds, arbitrary common origin */
    uint64_t loader_reset_us;
    uint64_t loader_init_us;
    uint64_t loader_exec_us;
};

/*
 * Read and validate all bootloader responses. Panics on violations of
 * requirements the kernel cannot run without (base revision, HHDM, memory
 * map); logs warnings for missing optional information.
 */
void bootinfo_init(void);

const struct boot_info *bootinfo(void);

const char *firmware_type_name(enum firmware_type fw);

#endif /* XENON_BOOTINFO_H */
