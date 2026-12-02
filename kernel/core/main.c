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
#include <xenon/format.h>
#include <xenon/kernel.h>
#include <xenon/log.h>
#include <xenon/panic.h>
#include <xenon/shell.h>
#include <xenon/splash.h>
#include <xenon/units.h>
#include <xenon/version.h>

static struct framebuffer primary_fb;

/*
 * Boot phase timestamps (TSC), reported once at the end of initialisation so
 * measuring costs nothing on the critical path.
 */
enum boot_phase {
    PHASE_EARLY_LOG,    /* serial init + first log lines */
    PHASE_BOOTINFO,     /* bootloader response validation */
    PHASE_CPU,          /* CPU checks, clock, memory summary */
    PHASE_FB_DRAW,      /* splash + console clear (pixel fill) */
    PHASE_DISPLAY,      /* early-log replay onto the screen */
    PHASE_INPUT,        /* keyboard detection */
    PHASE_COUNT
};
static const char *const phase_names[PHASE_COUNT] = {
    "early-log", "bootinfo", "cpu", "fb-draw", "log-replay", "input",
};
static uint64_t phase_end[PHASE_COUNT];

static void phase_done(enum boot_phase p)
{
    phase_end[p] = arch_read_timestamp();
}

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
        fb_fill_rect(&primary_fb, 0, header, primary_fb.width, primary_fb.height - header,
                     fb_pack_rgb(&primary_fb, 0, 0, 0));
        log_warn("Framebuffer too small for a console; continuing with serial only");
        return;
    }
    phase_done(PHASE_FB_DRAW);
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
    if (!clock_ticks_to_us(init_ticks, &init_us)) {
        log_info("Kernel initialization complete in %llu TSC ticks.",
                 (unsigned long long)init_ticks);
        return;
    }
    log_info("Kernel initialization complete in %llu us.", (unsigned long long)init_us);

    /* Per-phase breakdown; phases that did not run (e.g. no framebuffer)
     * inherit the previous timestamp and report 0. */
    char line[160];
    size_t pos = ksnprintf(line, sizeof(line), "Init phases (us):");
    uint64_t prev = clock_entry_ticks();
    for (int p = 0; p < PHASE_COUNT; p++) {
        uint64_t end = phase_end[p] ? phase_end[p] : prev;
        uint64_t us = 0;
        clock_ticks_to_us(end - prev, &us);
        if (pos < sizeof(line))
            pos += ksnprintf(line + pos, sizeof(line) - pos, " %s %llu", phase_names[p],
                             (unsigned long long)us);
        prev = end;
    }
    log_info("%s", line);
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
    phase_done(PHASE_EARLY_LOG);

    bootinfo_init();
    phase_done(PHASE_BOOTINFO);
    const struct boot_info *bi = bootinfo();
    log_info("Bootloader: %s %s, Limine base revision %llu, firmware %s",
             bi->bootloader_name[0] ? bi->bootloader_name : "unknown",
             bi->bootloader_version, (unsigned long long)bi->base_revision,
             firmware_type_name(bi->firmware));

    log_info("Initializing kernel...");
    init_cpu();
    init_clock(entry_ticks);
    report_memory();
    phase_done(PHASE_CPU);
    init_display();
    phase_done(PHASE_DISPLAY);
    if (!serial_ok)
        log_warn("Serial port COM1 not detected; logging to screen only");
    init_input();
    phase_done(PHASE_INPUT);

    report_timing();
    log_ok("XENON OS successfully booted.");

    shell_run();
}
