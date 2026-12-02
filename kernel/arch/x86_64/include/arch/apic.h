/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86 interrupt controllers: legacy 8259 PIC (disabled), local
 * APIC (xAPIC MMIO mode) and I/O APIC.
 */
#ifndef XENON_ARCH_APIC_H
#define XENON_ARCH_APIC_H

#include <stdbool.h>
#include <stdint.h>
#include <xenon/acpi.h>

/* Remap the 8259 pair to VEC_PIC_BASE and mask every line. */
void pic_disable(void);

struct lapic_info {
    uint64_t base_phys;
    uint8_t id;
    uint8_t version;
    uint8_t max_lvt;
    bool bsp;
};

/*
 * Enable this CPU's local APIC in xAPIC mode: map its registers, set the
 * spurious vector, mask LINT0, program LINT1 from the MADT NMI entries,
 * enable the error interrupt and accept all priorities. Panics if the APIC
 * is absent or the firmware left it in x2APIC mode (not supported yet).
 */
void lapic_init(const struct madt_info *madt, uint8_t acpi_processor_id,
                struct lapic_info *out);

/* Signal end-of-interrupt for the interrupt being serviced. */
void lapic_eoi(void);

/* ---- LAPIC timer ---- */

struct lapic_timer_info {
    uint64_t rate_hz;           /* timer input clock after the divider */
    uint32_t divider;
    uint32_t period_count;      /* initial count for one tick */
    uint32_t hz;                /* tick frequency */
    uint64_t sample_spread_ppm; /* (max - min) / median of the samples */
};

/*
 * Measure the timer rate against the TSC (median of several short
 * windows), then start periodic interrupts at `hz` on VEC_LAPIC_TIMER.
 * Panics if the TSC frequency is unknown or the rate is unusable.
 */
void lapic_timer_start(uint32_t hz, uint64_t tsc_hz, struct lapic_timer_info *out);

/* Errors latched in the LAPIC error status register, by the error vector. */
uint32_t lapic_error_status(void);

/* Cost of one EOI register write, for benchmarking: perform `n` writes. */
void lapic_eoi_burst(uint32_t n);

/* ---- I/O APIC ---- */

struct ioapic_desc {
    uint8_t id;
    uint8_t version;
    uint32_t gsi_base;
    uint32_t pins;
    uint64_t address;
};

/* Map every I/O APIC listed in the MADT and mask all redirection entries. */
void ioapic_init(const struct madt_info *madt);

size_t ioapic_count(void);
const struct ioapic_desc *ioapic_get(size_t index);

/*
 * Route `gsi` to `vector` on the CPU with APIC ID `dest` (fixed delivery,
 * physical destination) and unmask it. Returns false if no I/O APIC
 * serves `gsi`.
 */
bool ioapic_route(uint32_t gsi, uint8_t vector, bool active_low, bool level, uint8_t dest);

#endif /* XENON_ARCH_APIC_H */
