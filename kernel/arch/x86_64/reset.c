/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — machine reset for PC-compatible x86_64 systems.
 *
 * ACPI-based reset (FADT RESET_REG) needs an ACPI table parser, which is
 * outside V0.1. The three methods below cover QEMU (q35 and i440fx) and the
 * vast majority of PC hardware; the triple fault is architecturally
 * guaranteed to reset the processor.
 */
#include <arch/cpu.h>
#include <arch/io.h>

#define RESET_CONTROL_PORT   0xCF9  /* Intel chipset Reset Control Register */
#define RCR_SYS_RST          0x02   /* full (not CPU-only) reset */
#define RCR_RST_CPU          0x04   /* 0->1 transition triggers the reset */

#define I8042_STATUS_PORT    0x64
#define I8042_COMMAND_PORT   0x64
#define I8042_STATUS_INFULL  0x02
#define I8042_CMD_PULSE_RESET 0xFE  /* pulse output line 0 (CPU reset) */

/* Spin long enough for a reset to take effect before trying the next method. */
static void settle(void)
{
    for (int i = 0; i < 100000; i++)
        io_wait();
}

XN_NORETURN static void triple_fault(void)
{
    /* Load an empty IDT; any exception then escalates to a triple fault. */
    struct XN_PACKED {
        uint16_t limit;
        uint64_t base;
    } idtr = { 0, 0 };
    __asm__ volatile("lidt %0; int3" : : "m"(idtr) : "memory");
    arch_halt_forever();
}

void arch_reboot(void)
{
    arch_irq_disable();

    /* 1. i8042 keyboard controller reset line (bounded wait for input buffer). */
    for (int i = 0; i < 100000 && (inb(I8042_STATUS_PORT) & I8042_STATUS_INFULL); i++)
        io_wait();
    outb(I8042_COMMAND_PORT, I8042_CMD_PULSE_RESET);
    settle();

    /* 2. Chipset reset control register. */
    outb(RESET_CONTROL_PORT, RCR_SYS_RST);
    io_wait();
    outb(RESET_CONTROL_PORT, RCR_SYS_RST | RCR_RST_CPU);
    settle();

    /* 3. Triple fault. */
    triple_fault();
}
