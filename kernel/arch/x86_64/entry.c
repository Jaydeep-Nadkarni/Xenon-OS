/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 kernel entry point.
 *
 * Limine enters `_start` in 64-bit long mode with paging enabled, the kernel
 * mapped at 0xffffffff80000000, interrupts disabled, a valid stack (64 KiB,
 * requested explicitly in bootinfo.c) and a 0 return address pushed. SSE is
 * not enabled (base revision 5+ clears unspecified CR0/CR4 bits), which is
 * why the kernel is compiled without FP/SIMD. No assembly stub is needed:
 * the System V ABI state at entry is already sufficient for C.
 */
#include <arch/cpu.h>
#include <xenon/kernel.h>

XN_NORETURN void _start(void);

void _start(void)
{
    /* Timestamp first, so kernel init time includes everything that follows. */
    uint64_t entry_ticks = arch_read_timestamp();
    kernel_main(entry_ticks);
}
