/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — local APIC (xAPIC, memory-mapped) and its timer.
 *
 * Mode: xAPIC through MMIO, the mode every x86_64 CPU starts in. If the
 * firmware has already switched to x2APIC (IA32_APIC_BASE.EXTD), xAPIC
 * MMIO is unavailable and leaving x2APIC requires disabling the APIC, so
 * the kernel stops with an explicit panic instead. x2APIC support is a
 * candidate optimisation (MSR access instead of MMIO), to be measured.
 *
 * Timer: periodic mode at TIMER_HZ, divider 16. Its input clock (bus or
 * core crystal) is not reliably discoverable, so it is measured against
 * the TSC, whose frequency the bootloader reports. Each sample brackets
 * the counter reads between two TSC reads and uses their midpoint, so the
 * cost of a (VM-exiting) MMIO read does not bias the result.
 *
 * Reference: Intel SDM Vol. 3A, chapter 11 (APIC).
 */
#include <stdint.h>
#include <arch/apic.h>
#include <arch/cpu.h>
#include <arch/interrupts.h>
#include <xenon/log.h>
#include <xenon/panic.h>
#include <xenon/physmap.h>
#include <xenon/timer.h>

#define MSR_APIC_BASE       0x1Bu
#define APIC_BASE_BSP       (1ull << 8)
#define APIC_BASE_EXTD      (1ull << 10)
#define APIC_BASE_ENABLE    (1ull << 11)
#define APIC_BASE_ADDR_MASK 0x000FFFFFFFFFF000ull

/* Register offsets (bytes). */
#define REG_ID              0x020
#define REG_VERSION         0x030
#define REG_TPR             0x080
#define REG_EOI             0x0B0
#define REG_SVR             0x0F0
#define REG_ESR             0x280
#define REG_LVT_CMCI        0x2F0
#define REG_LVT_TIMER       0x320
#define REG_LVT_THERMAL     0x330
#define REG_LVT_PERF        0x340
#define REG_LVT_LINT0       0x350
#define REG_LVT_LINT1       0x360
#define REG_LVT_ERROR       0x370
#define REG_TIMER_INITIAL   0x380
#define REG_TIMER_CURRENT   0x390
#define REG_TIMER_DIVIDE    0x3E0

#define SVR_APIC_ENABLE     (1u << 8)
#define LVT_MASKED          (1u << 16)
#define LVT_DELIVERY_NMI    (4u << 8)
#define LVT_ACTIVE_LOW      (1u << 13)
#define LVT_TIMER_PERIODIC  (1u << 17)
#define TIMER_DIVIDE_16     0x3u
#define TIMER_DIVIDER       16u

#define CALIBRATION_SAMPLES 3
#define CALIBRATION_US      2000u

static volatile uint32_t *regs;
static uint32_t last_error;

static uint32_t rd(uint32_t reg)
{
    return regs[reg / 4];
}

static void wr(uint32_t reg, uint32_t value)
{
    regs[reg / 4] = value;
}

void lapic_eoi(void)
{
    wr(REG_EOI, 0);
}

void lapic_eoi_burst(uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        wr(REG_EOI, 0);
}

uint32_t lapic_error_status(void)
{
    return last_error;
}

static void error_interrupt(void)
{
    /* ESR is updated by a write; the read then returns latched errors. */
    wr(REG_ESR, 0);
    last_error |= rd(REG_ESR);
}

static void timer_interrupt(void)
{
    timer_tick();
}

/* LINT1 configuration from the MADT local APIC NMI entries. */
static uint32_t lint1_config(const struct madt_info *madt, uint8_t acpi_id)
{
    for (size_t i = 0; i < madt->nmi_count; i++) {
        const struct madt_nmi *n = &madt->nmis[i];
        if ((n->acpi_id == acpi_id || n->acpi_id == 0xFF) && n->lint == 1) {
            uint32_t v = LVT_DELIVERY_NMI;   /* NMI delivery is always edge */
            if ((n->flags & 3) == 3)
                v |= LVT_ACTIVE_LOW;
            return v;
        }
    }
    return LVT_MASKED;
}

void lapic_init(const struct madt_info *madt, uint8_t acpi_id, struct lapic_info *out)
{
    struct cpu_info cpu;
    arch_cpu_identify(&cpu);
    if (!cpu.has_apic)
        panic("CPU has no local APIC (CPUID.1:EDX[9] clear)");

    uint64_t base = arch_rdmsr(MSR_APIC_BASE);
    if (base & APIC_BASE_EXTD)
        panic("firmware left the local APIC in x2APIC mode, which V0.2 does not support");
    if (!(base & APIC_BASE_ENABLE)) {
        arch_wrmsr(MSR_APIC_BASE, base | APIC_BASE_ENABLE);
        base = arch_rdmsr(MSR_APIC_BASE);
        if (!(base & APIC_BASE_ENABLE))
            panic("local APIC is globally disabled and cannot be re-enabled");
    }
    uint64_t phys = base & APIC_BASE_ADDR_MASK;
    if (phys != madt->lapic_address)
        log_warn("MADT local APIC address %p differs from IA32_APIC_BASE %p; using the MSR",
                 (void *)(uintptr_t)madt->lapic_address, (void *)(uintptr_t)phys);

    regs = physmap_map(phys, 4096, PHYSMAP_MMIO);
    if (!regs)
        panic("cannot map local APIC registers at %p", (void *)(uintptr_t)phys);

    uint32_t version = rd(REG_VERSION);
    out->base_phys = phys;
    out->id = (uint8_t)(rd(REG_ID) >> 24);
    out->version = (uint8_t)version;
    out->max_lvt = (uint8_t)(version >> 16);
    out->bsp = base & APIC_BASE_BSP;

    /* Quiesce every local interrupt source before enabling the APIC. */
    wr(REG_LVT_TIMER, LVT_MASKED | VEC_LAPIC_TIMER);
    wr(REG_LVT_LINT0, LVT_MASKED);
    if (out->max_lvt >= 4)
        wr(REG_LVT_PERF, LVT_MASKED);
    if (out->max_lvt >= 5)
        wr(REG_LVT_THERMAL, LVT_MASKED);
    if (out->max_lvt >= 6)
        wr(REG_LVT_CMCI, LVT_MASKED);
    wr(REG_LVT_LINT1, lint1_config(madt, acpi_id));

    vector_register(VEC_LAPIC_ERROR, error_interrupt, "lapic-error", true);
    wr(REG_ESR, 0);                 /* two writes clear stale errors */
    wr(REG_ESR, 0);
    wr(REG_LVT_ERROR, VEC_LAPIC_ERROR);

    wr(REG_TPR, 0);                 /* accept every priority class */
    wr(REG_SVR, SVR_APIC_ENABLE | VEC_LAPIC_SPURIOUS);
    lapic_eoi();                    /* clear any in-service state left behind */
}

/* One calibration sample: timer counts and TSC ticks over ~window_ticks. */
static void sample(uint64_t window_ticks, uint64_t *counts, uint64_t *tsc)
{
    wr(REG_TIMER_INITIAL, UINT32_MAX);
    uint64_t a0 = arch_read_timestamp();
    uint32_t c0 = rd(REG_TIMER_CURRENT);
    uint64_t a1 = arch_read_timestamp();
    while (arch_read_timestamp() - a0 < window_ticks)
        arch_cpu_relax();
    uint64_t b0 = arch_read_timestamp();
    uint32_t c1 = rd(REG_TIMER_CURRENT);
    uint64_t b1 = arch_read_timestamp();
    wr(REG_TIMER_INITIAL, 0);       /* stop */
    if (c1 == 0 || c1 > c0)
        panic("LAPIC timer did not count down during calibration (%u -> %u)", c0, c1);
    *counts = c0 - c1;
    *tsc = (b0 + (b1 - b0) / 2) - (a0 + (a1 - a0) / 2);
}

void lapic_timer_start(uint32_t hz, uint64_t tsc_hz, struct lapic_timer_info *out)
{
    if (tsc_hz == 0)
        panic("cannot calibrate the LAPIC timer: TSC frequency unknown");

    wr(REG_LVT_TIMER, LVT_MASKED | VEC_LAPIC_TIMER);   /* one-shot, masked */
    wr(REG_TIMER_DIVIDE, TIMER_DIVIDE_16);

    uint64_t window = tsc_hz / 1000000u * CALIBRATION_US;
    uint64_t rates[CALIBRATION_SAMPLES];
    for (int i = 0; i < CALIBRATION_SAMPLES; i++) {
        uint64_t counts, tsc;
        sample(window, &counts, &tsc);
        if (!timer_rate_from_sample(counts, tsc, tsc_hz, &rates[i]))
            panic("LAPIC timer calibration overflow (%llu counts / %llu TSC ticks)",
                  (unsigned long long)counts, (unsigned long long)tsc);
    }
    uint64_t rate = timer_median(rates, CALIBRATION_SAMPLES);   /* sorts rates[] */
    uint32_t period;
    if (rate == 0 || !timer_period_count(rate, hz, &period))
        panic("LAPIC timer rate %llu Hz cannot produce %u Hz", (unsigned long long)rate, hz);

    out->rate_hz = rate;
    out->divider = TIMER_DIVIDER;
    out->period_count = period;
    out->hz = hz;
    out->sample_spread_ppm = (rates[CALIBRATION_SAMPLES - 1] - rates[0]) * 1000000u / rate;

    timer_set_hz(hz);
    vector_register(VEC_LAPIC_TIMER, timer_interrupt, "timer", true);
    wr(REG_LVT_TIMER, LVT_TIMER_PERIODIC | VEC_LAPIC_TIMER);
    wr(REG_TIMER_INITIAL, period);  /* writing the initial count starts it */
}
