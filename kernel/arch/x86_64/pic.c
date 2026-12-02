/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — legacy 8259A PIC pair: remap and mask.
 *
 * Interrupts are delivered through the I/O APIC, so the PICs are unused.
 * They are still reinitialised: after reset their vectors overlap the CPU
 * exception range (0x08-0x0F), so a stray PIC interrupt would look like a
 * double fault. Remapping to VEC_PIC_BASE and masking every line makes
 * that impossible; LINT0 (where the PIC output arrives) is masked as well.
 */
#include <arch/apic.h>
#include <arch/interrupts.h>
#include <arch/io.h>

#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1

#define ICW1_INIT  0x10
#define ICW1_ICW4  0x01
#define ICW4_8086  0x01

void pic_disable(void)
{
    outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();
    outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();
    outb(PIC1_DATA, VEC_PIC_BASE);          /* ICW2: vector offset */
    io_wait();
    outb(PIC2_DATA, VEC_PIC_BASE + 8);
    io_wait();
    outb(PIC1_DATA, 1u << 2);               /* ICW3: slave on IRQ2 */
    io_wait();
    outb(PIC2_DATA, 2);                     /* ICW3: cascade identity */
    io_wait();
    outb(PIC1_DATA, ICW4_8086);
    io_wait();
    outb(PIC2_DATA, ICW4_8086);
    io_wait();
    outb(PIC1_DATA, 0xFF);                  /* mask everything */
    outb(PIC2_DATA, 0xFF);
}
