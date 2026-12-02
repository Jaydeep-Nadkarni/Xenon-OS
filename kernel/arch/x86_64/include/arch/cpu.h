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
#include <stdint.h>
#include <xenon/compiler.h>

static inline void arch_irq_disable(void)
{
    __asm__ volatile("cli" ::: "memory");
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

#endif /* XENON_ARCH_CPU_H */
