/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — Interrupt Descriptor Table and interrupt dispatch.
 *
 * Every one of the 256 vectors has a gate pointing at its isr.S stub, so an
 * unexpected vector is reported (panic) instead of triple-faulting. All
 * gates are 64-bit interrupt gates (IF cleared on entry), DPL 0.
 */
#include <stdint.h>
#include <arch/apic.h>
#include <arch/interrupts.h>
#include <xenon/compiler.h>
#include <xenon/panic.h>

#define STUB_SIZE        16
#define GATE_INTERRUPT   0x8E   /* P, DPL0, type 0xE (64-bit interrupt gate) */

struct XN_PACKED idt_gate {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
};
XN_STATIC_ASSERT(sizeof(struct idt_gate) == 16, "IDT gate must be 16 bytes");

struct XN_PACKED idt_pointer {
    uint16_t limit;
    uint64_t base;
};

extern const char isr_stubs[];

static XN_ALIGNED(16) struct idt_gate idt[256];

struct vector_slot {
    vector_handler_fn fn;
    const char *name;
    bool needs_eoi;
    uint64_t count;
};
static struct vector_slot slots[256];

static void set_gate(unsigned vector, uint8_t ist)
{
    uint64_t addr = (uint64_t)(uintptr_t)(isr_stubs + (uint64_t)vector * STUB_SIZE);
    idt[vector] = (struct idt_gate){
        .offset_low = (uint16_t)addr,
        .selector = GDT_KERNEL_CODE,
        .ist = ist,
        .type_attr = GATE_INTERRUPT,
        .offset_mid = (uint16_t)(addr >> 16),
        .offset_high = (uint32_t)(addr >> 32),
        .reserved = 0,
    };
}

void idt_init(void)
{
    for (unsigned v = 0; v < 256; v++)
        set_gate(v, 0);
    set_gate(2, IST_NMI);
    set_gate(8, IST_DOUBLE_FAULT);
    set_gate(18, IST_MACHINE_CHECK);

    struct idt_pointer idtr = { sizeof(idt) - 1, (uint64_t)(uintptr_t)idt };
    __asm__ volatile("lidt %0" : : "m"(idtr) : "memory");
}

void vector_register(uint8_t vector, vector_handler_fn fn, const char *name, bool needs_eoi)
{
    if (vector < VEC_EXCEPTION_COUNT || vector == VEC_LAPIC_SPURIOUS)
        panic("vector 0x%x is reserved", vector);
    if (slots[vector].fn)
        panic("vector 0x%x already used by %s", vector, slots[vector].name);
    slots[vector] = (struct vector_slot){ fn, name, needs_eoi, 0 };
}

uint64_t vector_count(uint8_t vector)
{
    /* Counters are only written by this CPU's handlers; a torn read cannot
     * happen for an aligned 64-bit load on x86_64. */
    return __atomic_load_n(&slots[vector].count, __ATOMIC_RELAXED);
}

void interrupt_dispatch(struct interrupt_frame *frame)
{
    uint64_t v = frame->vector;
    if (v < VEC_EXCEPTION_COUNT) {
        exception_handle(frame);
        return;
    }
    struct vector_slot *s = &slots[v];
    if (v == VEC_LAPIC_SPURIOUS) {
        /* Spurious interrupts must not be acknowledged with an EOI. */
        s->count++;
        return;
    }
    if (XN_UNLIKELY(!s->fn))
        panic("unexpected interrupt vector 0x%llx (RIP %p)", (unsigned long long)v,
              (void *)(uintptr_t)frame->rip);
    s->count++;
    s->fn();
    if (s->needs_eoi)
        lapic_eoi();
}
