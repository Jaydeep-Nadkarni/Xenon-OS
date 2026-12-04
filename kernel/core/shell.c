/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel shell.
 *
 * Input arrives by interrupt (serial IRQ 4, keyboard IRQ 1) into ring
 * buffers. When none holds unconsumed bytes, the idle loop halts the CPU
 * until the next interrupt (timer tick or input), so an idle shell uses
 * almost no CPU time.
 */
#include <arch/cpu.h>
#include <xenon/bootinfo.h>
#include <xenon/clock.h>
#include <xenon/console.h>
#include <xenon/drivers/fbcon.h>
#include <xenon/drivers/keyboard.h>
#include <xenon/drivers/serial.h>
#include <xenon/irq.h>
#include <xenon/kernel.h>
#include <xenon/line_editor.h>
#include <xenon/memdiag.h>
#include <xenon/panic.h>
#include <xenon/shell.h>
#include <xenon/string.h>
#include <xenon/timer.h>
#include <xenon/units.h>
#include <xenon/version.h>

#define SHELL_MAX_ARGS 16
#define PROMPT_NAME    "xenon"

struct command {
    const char *name;
    const char *usage;
    const char *help;
    void (*run)(int argc, char **argv);
};

static void cmd_help(int argc, char **argv);
static void cmd_clear(int argc, char **argv);
static void cmd_info(int argc, char **argv);
static void cmd_version(int argc, char **argv);
static void cmd_meminfo(int argc, char **argv);
static void cmd_memtest(int argc, char **argv);
static void cmd_membench(int argc, char **argv);
static void cmd_reboot(int argc, char **argv);
static void cmd_panic(int argc, char **argv);
static void cmd_irqinfo(int argc, char **argv);
static void cmd_irqbench(int argc, char **argv);
static void cmd_fault(int argc, char **argv);

static const struct command commands[] = {
    { "help",    "help",            "List available commands",                   cmd_help },
    { "clear",   "clear",           "Clear the screen",                          cmd_clear },
    { "info",    "info",            "Show CPU, firmware, display and boot info", cmd_info },
    { "version", "version",         "Show kernel version and build",             cmd_version },
    { "meminfo", "meminfo",         "Show the memory map, allocators and heap",  cmd_meminfo },
    { "memtest", "memtest",         "Self-test the memory allocators",           cmd_memtest },
    { "membench", "membench",       "Measure allocation and free latency",       cmd_membench },
    { "irqinfo", "irqinfo",         "Show interrupt controllers, timer and counts", cmd_irqinfo },
    { "irqbench", "irqbench",       "Measure interrupt entry/exit and EOI cost", cmd_irqbench },
    { "reboot",  "reboot",          "Reset the machine",                         cmd_reboot },
    { "panic",   "panic [message]", "Trigger a kernel panic (diagnostics)",      cmd_panic },
    { "fault",   "fault <kind>",    "Raise a CPU exception (diagnostics)",       cmd_fault },
};

/* ---- output helpers ---- */

static void heading(const char *title)
{
    console_set_color(THEME_ACCENT);
    console_puts(title);
    console_reset_color();
    console_putc('\n');
}

static void field(const char *name)
{
    console_set_color(THEME_DIM);
    kprintf("  %-15s", name);
    console_reset_color();
}

static void print_bytes(uint64_t bytes)
{
    char buf[32];
    format_bytes(buf, sizeof(buf), bytes);
    console_puts(buf);
}

/* Print microseconds as "N.NNN ms". */
static void print_ms(uint64_t us)
{
    kprintf("%llu.%03llu ms", (unsigned long long)(us / 1000),
            (unsigned long long)(us % 1000));
}

static void prompt(void)
{
    console_set_color(THEME_ACCENT);
    console_puts(PROMPT_NAME);
    console_reset_color();
    console_puts("> ");
}

/* ---- commands ---- */

static void cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    heading("Commands");
    for (size_t i = 0; i < XN_ARRAY_SIZE(commands); i++) {
        console_set_color(THEME_FG);
        kprintf("  %-17s", commands[i].usage);
        console_set_color(THEME_DIM);
        kprintf("%s\n", commands[i].help);
    }
    console_reset_color();
    console_set_color(THEME_DIM);
    console_puts("  Keys: Backspace, Ctrl+U (kill line), Ctrl+C (cancel), Ctrl+L (clear)\n");
    console_reset_color();
}

static void cmd_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    console_clear();
}

static void cmd_version(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    console_set_color(THEME_ACCENT);
    console_puts(XENON_NAME);
    console_reset_color();
    kprintf(" %s  (%s)\n", XENON_VERSION, XENON_MILESTONE);
    field("Build");
    kprintf("%s, %s\n", XENON_BUILD_TYPE, XENON_ARCH);
    field("Compiler");
    kprintf("GCC %s\n", __VERSION__);
    field("Boot protocol");
    kprintf("Limine, base revision %llu\n",
            (unsigned long long)bootinfo()->base_revision);
}

static void print_cpu(void)
{
    struct cpu_info cpu;
    arch_cpu_identify(&cpu);
    field("CPU");
    kprintf("%s\n", cpu.brand[0] ? cpu.brand : "(no brand string)");
    field("CPU vendor");
    kprintf("%s, family 0x%x model 0x%x stepping %u\n", cpu.vendor,
            cpu.family, cpu.model, cpu.stepping);
    field("CPU features");
    kprintf("TSC %s (invariant %s), NX %s, hypervisor %s\n",
            cpu.has_tsc ? "yes" : "no", cpu.has_invariant_tsc ? "yes" : "no",
            cpu.has_nx ? "yes" : "no", cpu.hypervisor ? "yes" : "no");
    struct arch_boot_state st;
    arch_check_boot_state(&cpu, &st);
    field("Paging");
    kprintf("%u-level, WP %s, NX %s\n", st.paging_levels,
            st.write_protect ? "on" : "off", st.nx_enabled ? "on" : "off");
}

static void cmd_info(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const struct boot_info *bi = bootinfo();

    heading("System information");
    field("OS");
    kprintf("%s %s (%s)\n", XENON_NAME, XENON_VERSION, XENON_BUILD_TYPE);
    field("Architecture");
    kprintf("%s\n", XENON_ARCH);
    print_cpu();

    field("Firmware");
    kprintf("%s\n", firmware_type_name(bi->firmware));
    field("Bootloader");
    if (bi->bootloader_name[0])
        kprintf("%s %s, base revision %llu\n", bi->bootloader_name,
                bi->bootloader_version, (unsigned long long)bi->base_revision);
    else
        kprintf("unknown, base revision %llu\n", (unsigned long long)bi->base_revision);

    field("Framebuffer");
    if (fbcon_active())
        kprintf("%llux%llu, %u bpp, pitch %llu (console %ux%u cells)\n",
                (unsigned long long)bi->framebuffer.width,
                (unsigned long long)bi->framebuffer.height, bi->framebuffer.bpp,
                (unsigned long long)bi->framebuffer.pitch, fbcon_cols(), fbcon_rows());
    else
        console_puts("not available\n");
    field("Serial");
    console_puts(serial_present() ? "COM1, 115200 8N1\n" : "not detected\n");
    field("Keyboard");
    console_puts(ps2kbd_present() ? "PS/2 (i8042, IRQ 1)\n" : "not detected\n");

    field("HHDM offset");
    kprintf("%p\n", (void *)(uintptr_t)bi->hhdm_offset);
    field("Kernel base");
    if (bi->has_kernel_address)
        kprintf("phys %p, virt %p\n", (void *)(uintptr_t)bi->kernel_phys_base,
                (void *)(uintptr_t)bi->kernel_virt_base);
    else
        console_puts("not reported\n");

    field("Boot date");
    if (bi->has_boot_time) {
        struct utc_time t;
        unix_to_utc(bi->boot_unix_time, &t);
        kprintf("%04lld-%02u-%02u %02u:%02u:%02u UTC (RTC)\n", (long long)t.year,
                t.month, t.day, t.hour, t.minute, t.second);
    } else {
        console_puts("not reported\n");
    }

    field("TSC frequency");
    if (clock_calibrated()) {
        uint64_t hz = clock_frequency_hz();
        kprintf("%llu.%03llu MHz\n", (unsigned long long)(hz / 1000000),
                (unsigned long long)(hz % 1000000 / 1000));
    } else {
        console_puts("unknown (bootloader did not report it)\n");
    }

    field("Uptime");
    uint64_t us;
    if (clock_ticks_to_us(clock_ticks() - clock_entry_ticks(), &us))
        kprintf("%llu.%03llu s since kernel entry\n", (unsigned long long)(us / 1000000),
                (unsigned long long)(us % 1000000 / 1000));
    else
        kprintf("%llu TSC ticks since kernel entry\n",
                (unsigned long long)(clock_ticks() - clock_entry_ticks()));

    field("Loader time");
    if (bi->has_loader_timing) {
        print_ms(bi->loader_exec_us - bi->loader_init_us);
        console_puts(" (Limine init -> kernel entry)\n");
    } else {
        console_puts("not reported\n");
    }
}

static void cmd_meminfo(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const struct boot_info *bi = bootinfo();
    const struct memmap_summary *s = &bi->memmap_summary;

    heading("Physical memory map");
    console_set_color(THEME_DIM);
    console_puts("  Base                Length              Size        Type\n");
    console_reset_color();
    for (size_t i = 0; i < bi->memmap_count; i++) {
        const struct memmap_region *r = &bi->memmap[i];
        char size[32];
        format_bytes(size, sizeof(size), r->length);
        kprintf("  %p  %p  %-10s  %s\n", (void *)(uintptr_t)r->base,
                (void *)(uintptr_t)r->length, size, memmap_type_name(r->type));
    }
    if (bi->memmap_count < bi->memmap_reported)
        kprintf("  (%zu more entries not tracked)\n",
                bi->memmap_reported - bi->memmap_count);

    heading("Totals by type");
    for (uint32_t t = 0; t < MEM_TYPE_COUNT; t++) {
        if (s->bytes_by_type[t] == 0)
            continue;
        console_set_color(THEME_DIM);
        kprintf("  %-24s", memmap_type_name(t));
        console_reset_color();
        print_bytes(s->bytes_by_type[t]);
        console_putc('\n');
    }

    struct kernel_layout k = kernel_layout();
    heading("Kernel image (loaded)");
    field("Total");
    print_bytes(k.total);
    console_puts("  (text ");
    print_bytes(k.text);
    console_puts(", rodata ");
    print_bytes(k.rodata);
    console_puts(", data ");
    print_bytes(k.data);
    console_puts(", bss ");
    print_bytes(k.bss);
    console_puts(")\n");

    heading("Memory manager");
    memdiag_report();
}

static void cmd_memtest(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    heading("Memory self-test");
    memdiag_selftest();
}

static void cmd_membench(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    heading("Memory benchmark");
    memdiag_benchmark();
}

static void cmd_reboot(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    console_puts("Rebooting...\n");
    arch_reboot();
}

static void cmd_panic(int argc, char **argv)
{
    if (argc > 1) {
        /* Re-join the arguments (the tokenizer split them in place). */
        for (int i = 1; i + 1 < argc; i++)
            argv[i][strlen(argv[i])] = ' ';
        panic("%s", argv[1]);
    }
    panic("test panic requested from the shell");
}

static void cmd_irqinfo(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    heading("Interrupts");
    arch_irq_report();
    uint64_t ticks = timer_ticks();
    uint32_t hz = timer_hz();
    field("Timer uptime");
    if (hz)
        kprintf("%llu ticks = %llu.%03llu s\n", (unsigned long long)ticks,
                (unsigned long long)(ticks / hz),
                (unsigned long long)(ticks % hz * 1000 / hz));
    else
        console_puts("timer not running\n");
    field("TSC uptime");
    uint64_t us;
    if (clock_ticks_to_us(clock_ticks() - clock_entry_ticks(), &us))
        kprintf("%llu.%03llu s\n", (unsigned long long)(us / 1000000),
                (unsigned long long)(us % 1000000 / 1000));
    else
        console_puts("unknown\n");
    field("Input dropped");
    kprintf("serial %u, keyboard %u bytes\n", serial_rx_dropped(), ps2kbd_dropped());
}

static void cmd_irqbench(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    heading("Interrupt micro-benchmark");
    arch_irq_benchmark();
}

static void cmd_fault(int argc, char **argv)
{
    if (argc == 2 && arch_trigger_fault(argv[1])) {
        console_puts("Resumed after the exception.\n");
        return;
    }
    console_set_color(THEME_WARN);
    console_puts("usage: fault <kind>, kind is one of:");
    for (size_t i = 0; arch_fault_kinds(i); i++)
        kprintf(" %s", arch_fault_kinds(i));
    console_reset_color();
    console_putc('\n');
}

/* ---- main loop ---- */

static void execute(char *line)
{
    char *argv[SHELL_MAX_ARGS];
    bool truncated;
    int argc = le_tokenize(line, argv, SHELL_MAX_ARGS, &truncated);
    if (argc == 0)
        return;
    if (truncated) {
        console_set_color(THEME_WARN);
        kprintf("too many arguments (max %d)\n", SHELL_MAX_ARGS);
        console_reset_color();
        return;
    }
    for (size_t i = 0; i < XN_ARRAY_SIZE(commands); i++) {
        if (strcmp(argv[0], commands[i].name) == 0) {
            commands[i].run(argc, argv);
            return;
        }
    }
    console_set_color(THEME_ERROR);
    kprintf("unknown command: %s", argv[0]);
    console_reset_color();
    console_puts(" (type 'help' for a list)\n");
}

void shell_run(void)
{
    static struct line_editor le;   /* static: keeps the 128-byte buffer off the stack */
    le_reset(&le);

    console_set_color(THEME_DIM);
    console_puts("Type 'help' for a list of commands.\n");
    console_reset_color();
    prompt();
    console_set_cursor_visible(true);

    for (;;) {
        int ch = console_poll_char();
        if (ch < 0) {
            /*
             * Check for pending input with interrupts masked, then STI;HLT:
             * an interrupt arriving after the check is held until the HLT,
             * so it wakes the CPU instead of being missed.
             */
            arch_irq_disable();
            if (console_input_pending())
                arch_irq_enable();
            else
                arch_irq_enable_and_wait();
            continue;
        }
        size_t count = 0;
        switch (le_feed(&le, ch, &count)) {
        case LE_INSERT:
            console_putc(le.buf[le.len - 1]);
            break;
        case LE_ERASE:
            console_puts("\b \b");
            break;
        case LE_KILL_LINE:
            while (count--)
                console_puts("\b \b");
            break;
        case LE_SUBMIT:
            console_putc('\n');
            execute(le.buf);
            le_reset(&le);
            prompt();
            break;
        case LE_CANCEL:
            console_puts("^C\n");
            le_reset(&le);
            prompt();
            break;
        case LE_REDRAW:
            console_clear();
            prompt();
            console_write(le.buf, le.len);
            break;
        case LE_FULL:
        case LE_NONE:
            break;
        }
    }
}
