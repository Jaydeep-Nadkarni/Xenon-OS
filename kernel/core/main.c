/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel initialisation sequence.
 *
 * Order rationale:
 *  1. Serial first: the earliest and most robust diagnostic channel.
 *  2. Boot info validation: everything else depends on bootloader data.
 *  3. CPU state check: confirm the entry contract before relying on it.
 *  4. Framebuffer + console: the screen replays the early log on attach.
 *  5. Input devices, then the shell.
 *
 * Nothing here allocates memory; all state is static.
 */
#include <arch/cpu.h>
#include <xenon/bootinfo.h>
#include <xenon/clock.h>
#include <xenon/console.h>
#include <xenon/drivers/fbcon.h>
#include <xenon/drivers/framebuffer.h>
#include <xenon/drivers/keyboard.h>
#include <xenon/drivers/serial.h>
#include <xenon/kernel.h>
#include <xenon/log.h>
#include <xenon/panic.h>
#include <xenon/shell.h>
#include <xenon/splash.h>
#include <xenon/units.h>
#include <xenon/version.h>

static struct framebuffer primary_fb;

static void init_cpu(void)
{
    struct cpu_info cpu;
    arch_cpu_identify(&cpu);
    struct arch_boot_state st;
    if (!arch_check_boot_state(&cpu, &st))
        panic("unexpected CPU state at entry: LMA=%d PG=%d WP=%d PAE=%d NXE=%d",
              st.long_mode, st.paging, st.write_protect, st.pae, st.nx_enabled);
    log_info("CPU: %s", cpu.brand[0] ? cpu.brand : cpu.vendor);
    log_info("CPU state verified: long mode, %u-level paging, WP%s",
             st.paging_levels, st.nx_enabled ? ", NX" : "");
    if (!cpu.has_tsc)
        panic("CPU has no time-stamp counter");
    if (!cpu.has_invariant_tsc)
        log_warn("TSC is not invariant; timings may drift with frequency scaling");
}

static void init_clock(uint64_t entry_ticks)
{
    const struct boot_info *bi = bootinfo();
    clock_init(entry_ticks, bi->has_tsc_frequency ? bi->tsc_frequency_hz : 0);
    if (clock_calibrated())
        log_info("TSC frequency: %llu kHz (from bootloader)",
                 (unsigned long long)(clock_frequency_hz() / 1000));
    else
        log_warn("TSC frequency unknown; timings reported in raw ticks");
}

static void report_memory(void)
{
    const struct boot_info *bi = bootinfo();
    char usable[32];
    format_bytes(usable, sizeof(usable), bi->memmap_summary.bytes_by_type[MEM_USABLE]);
    log_info("Memory map: %zu entries, %s usable", bi->memmap_count, usable);
}

static void init_display(void)
{
    const struct boot_info *bi = bootinfo();
    if (!bi->has_framebuffer) {
        log_warn("No framebuffer provided; continuing with serial console only");
        return;
    }
    enum fb_status st = fb_init(&primary_fb, &bi->framebuffer);
    if (st != FB_OK) {
        log_warn("Framebuffer rejected (%s); continuing with serial console only",
                 fb_status_str(st));
        return;
    }
    uint32_t header = splash_draw(&primary_fb);
    if (!fbcon_init(&primary_fb, header)) {
        log_warn("Framebuffer too small for a console; continuing with serial only");
        return;
    }
    log_attach_screen();
    log_info("Framebuffer initialized: %ux%u, 32 bpp, %ux%u text console",
             primary_fb.width, primary_fb.height, fbcon_cols(), fbcon_rows());
}

static void init_input(void)
{
    if (ps2kbd_init())
        log_info("Keyboard: PS/2 controller detected (polled)");
    else
        log_warn("No PS/2 controller detected; keyboard input unavailable");
}

static void report_timing(void)
{
    const struct boot_info *bi = bootinfo();
    uint64_t init_ticks = clock_ticks() - clock_entry_ticks();
    uint64_t init_us;
    if (clock_ticks_to_us(init_ticks, &init_us))
        log_info("Kernel initialization complete in %llu us.", (unsigned long long)init_us);
    else
        log_info("Kernel initialization complete in %llu TSC ticks.",
                 (unsigned long long)init_ticks);
    if (bi->has_loader_timing)
        log_info("Bootloader: %llu us (init -> kernel entry)",
                 (unsigned long long)(bi->loader_exec_us - bi->loader_init_us));
}

void kernel_main(uint64_t entry_ticks)
{
    bool serial_ok = serial_init();
    if (serial_ok)
        serial_write(XENON_NAME "\n" XENON_TAGLINE "\n\n",
                     sizeof(XENON_NAME "\n" XENON_TAGLINE "\n\n") - 1);

    log_info("Booting kernel...");
    log_info("Architecture: %s", XENON_ARCH);
    log_info("Version: %s (%s build)", XENON_VERSION, XENON_BUILD_TYPE);

    bootinfo_init();
    const struct boot_info *bi = bootinfo();
    log_info("Bootloader: %s %s, Limine base revision %llu, firmware %s",
             bi->bootloader_name[0] ? bi->bootloader_name : "unknown",
             bi->bootloader_version, (unsigned long long)bi->base_revision,
             firmware_type_name(bi->firmware));

    log_info("Initializing kernel...");
    init_cpu();
    init_clock(entry_ticks);
    report_memory();
    init_display();
    if (!serial_ok)
        log_warn("Serial port COM1 not detected; logging to screen only");
    init_input();

    report_timing();
    log_ok("XENON OS successfully booted.");

    shell_run();
}
