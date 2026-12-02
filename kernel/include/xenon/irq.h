/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — architecture-neutral interrupt interface.
 *
 * Drivers attach handlers to legacy ISA IRQ numbers; the architecture maps
 * them to its interrupt controller (on x86_64: MADT overrides -> I/O APIC
 * pin -> vector). Handlers run in interrupt context with interrupts
 * disabled: they must be short, must not block, and must not log (the log
 * and console are not interrupt-safe). They hand data to normal context
 * through lock-free single-producer queues (xenon/ringbuf.h).
 */
#ifndef XENON_IRQ_H
#define XENON_IRQ_H

#include <stdbool.h>
#include <stdint.h>
#include <xenon/bootinfo.h>

typedef void (*irq_handler_fn)(void);

/* Descriptor tables and exception handlers. Earliest possible call. */
void arch_cpu_tables_init(void);

/* Interrupt controllers (from ACPI); leaves interrupts disabled. */
void arch_interrupts_init(const struct boot_info *bi);

/* Calibrate and start the periodic timer at TIMER_HZ. */
void arch_timer_init(uint64_t tsc_hz);

/*
 * Route ISA IRQ `irq` to `fn` and unmask it. The caller must drain any
 * device state that predates the call (edge-triggered lines do not
 * re-signal). Returns false, with nothing changed, if it cannot be routed.
 */
bool irq_install_isa(uint8_t irq, irq_handler_fn fn, const char *name);

/* Times ISA IRQ `irq` has been delivered. */
uint64_t irq_isa_count(uint8_t irq);

/* Print controller state and per-vector counts to the console. */
void arch_irq_report(void);

/* Measure interrupt round-trip and EOI cost; prints to the console. */
void arch_irq_benchmark(void);

#endif /* XENON_IRQ_H */
