/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 CPU primitives exposed to generic kernel code.
 *
 * Generic code uses only the arch_* names so a future port can provide the
 * same interface.
 */
#ifndef XENON_ARCH_CPU_H
#define XENON_ARCH_CPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xenon/compiler.h>

static inline void arch_irq_disable(void)
{
    __asm__ volatile("cli" ::: "memory");
}

static inline void arch_irq_enable(void)
{
    __asm__ volatile("sti" ::: "memory");
}

static inline bool arch_irq_enabled(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0" : "=r"(flags) : : "memory");
    return flags & (1u << 9);
}

/*
 * Enable interrupts and halt until the next one, atomically: STI delays
 * interrupt recognition until after the following instruction, so an
 * interrupt that became pending while IF was 0 wakes the HLT instead of
 * being taken before it (the classic lost-wakeup race). Returns with
 * interrupts enabled.
 */
static inline void arch_irq_enable_and_wait(void)
{
    __asm__ volatile("sti; hlt" ::: "memory");
}

/* Spin-loop hint: lowers power and avoids memory-order mis-speculation. */
static inline void arch_cpu_relax(void)
{
    __asm__ volatile("pause" ::: "memory");
}

/*
 * Read the time-stamp counter. RDTSC is not serialising; for the coarse
 * boot/init timings measured in V0.1 that is acceptable (error is tens of
 * cycles).
 */
static inline uint64_t arch_read_timestamp(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static inline uint64_t arch_read_cr0(void)
{
    uint64_t v;
    __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    return v;
}

static inline uint64_t arch_read_cr4(void)
{
    uint64_t v;
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    return v;
}

static inline uint64_t arch_read_cr2(void)
{
    uint64_t v;
    __asm__ volatile("mov %%cr2, %0" : "=r"(v));
    return v;
}

static inline uint64_t arch_read_cr3(void)
{
    uint64_t v;
    __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline void arch_invlpg(const volatile void *addr)
{
    __asm__ volatile("invlpg (%0)" : : "r"(addr) : "memory");
}

static inline void arch_wrmsr(uint32_t msr, uint64_t value)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)value), "d"((uint32_t)(value >> 32))
                     : "memory");
}

static inline uint64_t arch_rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

struct cpu_info {
    char vendor[13];            /* CPUID leaf 0 vendor string */
    char brand[49];             /* CPUID 0x80000002-4 brand string, or "" */
    uint32_t max_leaf;
    uint32_t max_ext_leaf;
    uint32_t family, model, stepping;
    bool has_tsc;
    bool has_invariant_tsc;     /* CPUID 0x80000007 EDX[8] */
    bool has_nx;                /* CPUID 0x80000001 EDX[20] */
    bool hypervisor;            /* CPUID 1 ECX[31] */
    bool has_apic;              /* CPUID 1 EDX[9] */
    bool has_x2apic;            /* CPUID 1 ECX[21] */
    uint8_t initial_apic_id;    /* CPUID 1 EBX[31:24] */
    uint8_t phys_addr_bits;     /* CPUID 0x80000008 EAX[7:0] (MAXPHYADDR) */
};

/* Fill `info` from CPUID. Safe to call at any time after entry. */
void arch_cpu_identify(struct cpu_info *info);

/* Control-register state observed at entry (see arch_check_boot_state). */
struct arch_boot_state {
    bool long_mode;         /* EFER.LMA */
    bool paging;            /* CR0.PG */
    bool write_protect;     /* CR0.WP */
    bool pae;               /* CR4.PAE */
    bool nx_enabled;        /* EFER.NXE */
    unsigned paging_levels; /* 4 or 5 (CR4.LA57) */
};

/*
 * Read the CPU state the bootloader handed over and check it against the
 * Limine x86-64 entry contract. Returns false (with `state` filled) if a
 * guarantee the kernel relies on does not hold.
 */
bool arch_check_boot_state(const struct cpu_info *cpu, struct arch_boot_state *state);

/* Mask interrupts and halt this CPU forever. */
XN_NORETURN void arch_halt_forever(void);

/*
 * Reset the machine. Tries, in order: the i8042 reset line, the 0xCF9 reset
 * control register, and finally a deliberate triple fault. Never returns.
 */
XN_NORETURN void arch_reboot(void);

/*
 * Diagnostics: deliberately raise the CPU exception named by `kind` (see
 * arch_fault_kinds). "bp" returns normally after the breakpoint handler
 * resumes; all others end in a panic. Returns false for an unknown kind.
 */
bool arch_trigger_fault(const char *kind);

/* The index-th supported fault kind, or NULL past the end. */
const char *arch_fault_kinds(size_t index);

#endif /* XENON_ARCH_CPU_H */
