/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel entry contract and kernel image layout.
 */
#ifndef XENON_KERNEL_H
#define XENON_KERNEL_H

#include <stdint.h>
#include <xenon/compiler.h>

/*
 * Generic kernel entry, called by the architecture entry point once the CPU
 * is in a state where C code can run. `entry_ticks` is the timestamp taken
 * at the very first instruction of the kernel.
 */
XN_NORETURN void kernel_main(uint64_t entry_ticks);

/* Section boundaries defined by linker.ld. */
extern char __kernel_start[], __kernel_end[];
extern char __text_start[], __text_end[];
extern char __rodata_start[], __rodata_end[];
extern char __data_start[], __data_end[];
extern char __bss_start[], __bss_end[];

struct kernel_layout {
    uint64_t text, rodata, data, bss, total;   /* bytes */
};

static inline struct kernel_layout kernel_layout(void)
{
    struct kernel_layout l;
    l.text = (uint64_t)(__text_end - __text_start);
    l.rodata = (uint64_t)(__rodata_end - __rodata_start);
    l.data = (uint64_t)(__data_end - __data_start);
    l.bss = (uint64_t)(__bss_end - __bss_start);
    l.total = (uint64_t)(__kernel_end - __kernel_start);
    return l;
}

#endif /* XENON_KERNEL_H */
