/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 descriptor tables, interrupt vectors and the saved
 * register frame.
 *
 * Vector map (one CPU, V0.2):
 *   0x00-0x1F  CPU exceptions
 *   0x20-0x2F  legacy 8259 PIC (remapped here, then fully masked; never
 *              expected — LINT0 is masked too)
 *   0x30-0x3F  ISA IRQ n via the I/O APIC (vector = 0x30 + n)
 *   0xE0       LAPIC timer
 *   0xF0       interrupt self-test (software INT, used by `irqbench`)
 *   0xFE       LAPIC error
 *   0xFF       LAPIC spurious
 * A higher vector number means a higher priority class (vector >> 4).
 */
#ifndef XENON_ARCH_INTERRUPTS_H
#define XENON_ARCH_INTERRUPTS_H

#include <stdbool.h>
#include <stdint.h>
#include <xenon/compiler.h>

#define VEC_EXCEPTION_COUNT 32
#define VEC_PIC_BASE        0x20
#define VEC_ISA_BASE        0x30
#define VEC_ISA_COUNT       16
#define VEC_LAPIC_TIMER     0xE0
#define VEC_SELFTEST        0xF0
#define VEC_LAPIC_ERROR     0xFE
#define VEC_LAPIC_SPURIOUS  0xFF

/* GDT selectors (kernel/arch/x86_64/gdt.c). */
#define GDT_KERNEL_CODE     0x08
#define GDT_KERNEL_DATA     0x10
#define GDT_TSS             0x18

/* Interrupt Stack Table slots (1-based, as encoded in an IDT gate). */
#define IST_DOUBLE_FAULT    1
#define IST_NMI             2
#define IST_MACHINE_CHECK   3

/*
 * Register state saved by isr.S, lowest address first. The layout must
 * match the push order in isr_common exactly.
 */
struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector;
    uint64_t error_code;    /* pushed by the CPU, or 0 by the stub */
    /* Pushed by the CPU on every interrupt in 64-bit mode. */
    uint64_t rip, cs, rflags, rsp, ss;
};
XN_STATIC_ASSERT(sizeof(struct interrupt_frame) == 22 * 8, "frame layout mismatch");

/* Load the kernel GDT and TSS (with IST stacks) and reload all segments. */
void gdt_init(void);

/* Build and load the IDT: all 256 vectors route to interrupt_dispatch(). */
void idt_init(void);

/* Called from isr.S with interrupts disabled. */
void interrupt_dispatch(struct interrupt_frame *frame);

/*
 * CPU exception handling (exceptions.c). Breakpoints are reported and
 * resumed; every other exception panics with a register dump.
 */
void exception_handle(struct interrupt_frame *frame);
const char *exception_name(uint64_t vector);

/* Handler for an interrupt vector >= 0x20. Runs with interrupts disabled. */
typedef void (*vector_handler_fn)(void);

/*
 * Attach `fn` to `vector`. `needs_eoi` is true for LAPIC-delivered
 * interrupts. Panics if the vector is already taken or reserved.
 */
void vector_register(uint8_t vector, vector_handler_fn fn, const char *name, bool needs_eoi);

/* Number of times `vector` has been delivered since boot. */
uint64_t vector_count(uint8_t vector);

#endif /* XENON_ARCH_INTERRUPTS_H */
