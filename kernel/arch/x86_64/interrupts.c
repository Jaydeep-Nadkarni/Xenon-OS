/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 interrupt bring-up (implements xenon/irq.h).
 *
 * Sequence:
 *  1. GDT/TSS and IDT, so CPU exceptions are reported from here on.
 *  2. The physical-mapping window, for MMIO and firmware tables.
 *  3. ACPI: RSDP -> XSDT/RSDT -> MADT.
 *  4. Legacy PIC remapped and masked; local APIC enabled; every I/O APIC
 *     pin masked.
 *  5. LAPIC timer calibrated and started (arch_timer_init).
 *  6. Drivers route their ISA IRQs (irq_install_isa); the caller then
 *     enables interrupts.
 */
#include <stdint.h>
#include <arch/apic.h>
#include <arch/cpu.h>
#include <arch/fixmap.h>
#include <arch/interrupts.h>
#include <xenon/acpi.h>
#include <xenon/clock.h>
#include <xenon/console.h>
#include <xenon/irq.h>
#include <xenon/log.h>
#include <xenon/panic.h>
#include <xenon/physmap.h>
#include <xenon/timer.h>

static struct madt_info madt;
static struct acpi_info acpi;
static struct lapic_info lapic;
static struct lapic_timer_info timer;
static irq_handler_fn isa_handlers[VEC_ISA_COUNT];
static const char *isa_names[VEC_ISA_COUNT];
static struct irq_route isa_routes[VEC_ISA_COUNT];

void arch_cpu_tables_init(void)
{
    gdt_init();
    idt_init();
    log_info("GDT and TSS loaded (IST stacks for #DF, NMI, #MC)");
    log_info("IDT loaded: 256 vectors, exceptions report a register dump");
}

static void selftest_interrupt(void)
{
    /* Empty: the benchmark measures pure entry/exit cost. */
}

void arch_interrupts_init(const struct boot_info *bi)
{
    struct cpu_info cpu;
    arch_cpu_identify(&cpu);
    struct arch_boot_state st;
    arch_check_boot_state(&cpu, &st);
    fixmap_init(bi, st.paging_levels, cpu.phys_addr_bits);

    if (!bi->has_rsdp)
        panic("bootloader provided no ACPI RSDP; interrupt routing needs the MADT");
    enum acpi_status as = acpi_init(bi->rsdp_phys, &acpi);
    if (as != ACPI_OK)
        panic("ACPI tables unusable: %s (RSDP at %p)", acpi_status_str(as),
              (void *)(uintptr_t)bi->rsdp_phys);
    log_info("ACPI: revision %u, %s with %u tables, OEM '%s'", acpi.rsdp_revision,
             acpi.uses_xsdt ? "XSDT" : "RSDT", acpi.table_count, acpi.oem_id);

    const struct acpi_sdt_header *table;
    as = acpi_find_table("APIC", &table);
    if (as != ACPI_OK)
        panic("MADT (APIC table): %s", acpi_status_str(as));
    uint32_t length;
    __builtin_memcpy(&length, &table->length, sizeof(length));
    enum madt_status ms = madt_parse(table, length, &madt);
    acpi_release_table(table);
    if (ms != MADT_OK)
        panic("MADT is malformed (status %d)", (int)ms);
    if (madt.truncated)
        log_warn("MADT has more entries than the kernel tracks; extra entries ignored");
    log_info("MADT: %zu CPUs (%zu enabled), %zu I/O APIC, %zu ISA overrides, %zu NMI",
             madt.cpu_count, madt.cpu_enabled, madt.ioapic_count, madt.override_count,
             madt.nmi_count);

    if (madt.pcat_compat) {
        pic_disable();
        log_info("Legacy 8259 PIC remapped to 0x%x and masked", VEC_PIC_BASE);
    }

    /* Match this CPU to its MADT entry by APIC ID, for NMI routing. */
    uint8_t acpi_id = 0xFF;
    uint8_t apic_id_guess = cpu.initial_apic_id;
    for (size_t i = 0; i < madt.cpu_count; i++)
        if (madt.cpus[i].apic_id == apic_id_guess)
            acpi_id = madt.cpus[i].acpi_id;
    lapic_init(&madt, acpi_id, &lapic);
    if (lapic.id != apic_id_guess)
        log_warn("LAPIC ID %u differs from CPUID initial APIC ID %u", lapic.id, apic_id_guess);
    log_info("Local APIC: id %u, version 0x%x, %u LVT entries, xAPIC at %p", lapic.id,
             lapic.version, lapic.max_lvt + 1u, (void *)(uintptr_t)lapic.base_phys);

    ioapic_init(&madt);
    for (size_t i = 0; i < ioapic_count(); i++) {
        const struct ioapic_desc *d = ioapic_get(i);
        log_info("I/O APIC: id %u, version 0x%x, GSI %u-%u, at %p", d->id, d->version,
                 d->gsi_base, d->gsi_base + d->pins - 1, (void *)(uintptr_t)d->address);
    }

    vector_register(VEC_SELFTEST, selftest_interrupt, "self-test", false);
}

void arch_timer_init(uint64_t tsc_hz)
{
    lapic_timer_start(TIMER_HZ, tsc_hz, &timer);
    log_info("Timer: LAPIC periodic at %u Hz (input %llu kHz after /%u, spread %llu ppm)",
             timer.hz, (unsigned long long)(timer.rate_hz / 1000), timer.divider,
             (unsigned long long)timer.sample_spread_ppm);
}

static void isa_trampoline(uint8_t irq)
{
    isa_handlers[irq]();
}

/* One small entry per ISA IRQ: the vector table holds argument-less handlers. */
#define ISA_ENTRY(n) static void isa_irq_##n(void) { isa_trampoline(n); }
ISA_ENTRY(0) ISA_ENTRY(1) ISA_ENTRY(2) ISA_ENTRY(3) ISA_ENTRY(4) ISA_ENTRY(5)
ISA_ENTRY(6) ISA_ENTRY(7) ISA_ENTRY(8) ISA_ENTRY(9) ISA_ENTRY(10) ISA_ENTRY(11)
ISA_ENTRY(12) ISA_ENTRY(13) ISA_ENTRY(14) ISA_ENTRY(15)
#undef ISA_ENTRY

static const vector_handler_fn isa_entries[VEC_ISA_COUNT] = {
    isa_irq_0, isa_irq_1, isa_irq_2, isa_irq_3, isa_irq_4, isa_irq_5, isa_irq_6, isa_irq_7,
    isa_irq_8, isa_irq_9, isa_irq_10, isa_irq_11, isa_irq_12, isa_irq_13, isa_irq_14,
    isa_irq_15,
};

bool irq_install_isa(uint8_t irq, irq_handler_fn fn, const char *name)
{
    struct irq_route route;
    if (irq >= VEC_ISA_COUNT || isa_handlers[irq] || !madt_isa_route(&madt, irq, &route))
        return false;
    uint8_t vector = (uint8_t)(VEC_ISA_BASE + irq);
    isa_handlers[irq] = fn;
    isa_names[irq] = name;
    isa_routes[irq] = route;
    vector_register(vector, isa_entries[irq], name, true);
    if (!ioapic_route(route.gsi, vector, route.active_low, route.level_triggered, lapic.id))
        panic("no I/O APIC serves GSI %u (ISA IRQ %u)", route.gsi, irq);
    log_info("IRQ %u (%s) -> GSI %u, %s %s, vector 0x%x", irq, name, route.gsi,
             route.level_triggered ? "level" : "edge",
             route.active_low ? "active-low" : "active-high", vector);
    return true;
}

uint64_t irq_isa_count(uint8_t irq)
{
    return irq < VEC_ISA_COUNT ? vector_count((uint8_t)(VEC_ISA_BASE + irq)) : 0;
}

void arch_irq_report(void)
{
    kprintf("  Local APIC       id %u, version 0x%x, xAPIC at %p\n", lapic.id, lapic.version,
            (void *)(uintptr_t)lapic.base_phys);
    for (size_t i = 0; i < ioapic_count(); i++) {
        const struct ioapic_desc *d = ioapic_get(i);
        kprintf("  I/O APIC         id %u, GSI %u-%u, at %p\n", d->id, d->gsi_base,
                d->gsi_base + d->pins - 1, (void *)(uintptr_t)d->address);
    }
    kprintf("  Timer            LAPIC periodic, %u Hz, input %llu Hz, count %u\n", timer.hz,
            (unsigned long long)timer.rate_hz, timer.period_count);
    kprintf("  Physmap window   %zu of %zu slots in use\n", physmap_slots_used(),
            physmap_slots_total());
    kprintf("  Vector  Source             Count\n");
    kprintf("  0x%02x    timer              %llu\n", VEC_LAPIC_TIMER,
            (unsigned long long)vector_count(VEC_LAPIC_TIMER));
    for (uint8_t irq = 0; irq < VEC_ISA_COUNT; irq++) {
        if (!isa_handlers[irq])
            continue;
        kprintf("  0x%02x    IRQ %-2u %-11s %llu\n", VEC_ISA_BASE + irq, irq, isa_names[irq],
                (unsigned long long)irq_isa_count(irq));
    }
    kprintf("  0x%02x    LAPIC error        %llu (ESR 0x%x)\n", VEC_LAPIC_ERROR,
            (unsigned long long)vector_count(VEC_LAPIC_ERROR), lapic_error_status());
    kprintf("  0x%02x    spurious           %llu\n", VEC_LAPIC_SPURIOUS,
            (unsigned long long)vector_count(VEC_LAPIC_SPURIOUS));
}

/* ---- micro-benchmarks ---- */

#define BENCH_ROUNDS 7
#define BENCH_OPS    1000

static void print_cost(const char *what, uint64_t ticks_per_op)
{
    uint64_t hz = clock_frequency_hz();
    uint64_t ns = hz ? ticks_per_op * 1000000000u / hz : 0;
    kprintf("  %-26s %llu TSC ticks (%llu ns)\n", what, (unsigned long long)ticks_per_op,
            (unsigned long long)ns);
}

void arch_irq_benchmark(void)
{
    uint64_t round_trip[BENCH_ROUNDS], eoi[BENCH_ROUNDS];
    bool was_enabled = arch_irq_enabled();
    arch_irq_disable();     /* keep timer interrupts out of the samples */
    for (int r = 0; r < BENCH_ROUNDS; r++) {
        uint64_t t0 = arch_read_timestamp();
        for (int i = 0; i < BENCH_OPS; i++)
            __asm__ volatile("int %0" : : "i"(VEC_SELFTEST) : "memory");
        uint64_t t1 = arch_read_timestamp();
        lapic_eoi_burst(BENCH_OPS);
        uint64_t t2 = arch_read_timestamp();
        round_trip[r] = (t1 - t0) / BENCH_OPS;
        eoi[r] = (t2 - t1) / BENCH_OPS;
    }
    if (was_enabled)
        arch_irq_enable();
    kprintf("  Median of %d rounds x %d operations, interrupts masked:\n", BENCH_ROUNDS,
            BENCH_OPS);
    print_cost("INT round trip (dispatch)", timer_median(round_trip, BENCH_ROUNDS));
    print_cost("LAPIC EOI write", timer_median(eoi, BENCH_ROUNDS));
}
