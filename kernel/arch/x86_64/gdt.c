/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — Global Descriptor Table and Task State Segment.
 *
 * Limine's GDT lives in bootloader-reclaimable memory, so the kernel loads
 * its own. In long mode segmentation is mostly vestigial: the GDT provides
 * the 64-bit code selector, a data selector for SS/DS, and the TSS.
 *
 * The TSS is used only for its Interrupt Stack Table. Exceptions that can
 * occur with a corrupt or exhausted stack (#DF), or at any instruction
 * boundary (NMI, #MC), switch to a dedicated known-good stack. RSP0 is not
 * set: nothing runs in ring 3 yet (V0.6), and user segments are added then.
 *
 * Layout:
 *   0x00 null
 *   0x08 kernel code, 64-bit (L=1), DPL 0
 *   0x10 kernel data, DPL 0
 *   0x18 TSS (16-byte system descriptor)
 */
#include <stdint.h>
#include <arch/interrupts.h>
#include <xenon/compiler.h>
#include <xenon/string.h>

/* IST stack sizes: #DF gets the most because the panic path (formatting and
 * framebuffer drawing) runs on it. Sizes are generous relative to the
 * measured needs of the panic path; they live in .bss. */
#define IST_DF_STACK_SIZE  (16 * 1024)
#define IST_NMI_STACK_SIZE (8 * 1024)
#define IST_MC_STACK_SIZE  (8 * 1024)

struct XN_PACKED tss64 {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iopb_offset;
};
XN_STATIC_ASSERT(sizeof(struct tss64) == 104, "TSS must be 104 bytes");

struct XN_PACKED descriptor_pointer {
    uint16_t limit;
    uint64_t base;
};

static XN_ALIGNED(16) uint8_t ist_df_stack[IST_DF_STACK_SIZE];
static XN_ALIGNED(16) uint8_t ist_nmi_stack[IST_NMI_STACK_SIZE];
static XN_ALIGNED(16) uint8_t ist_mc_stack[IST_MC_STACK_SIZE];

static XN_ALIGNED(16) struct tss64 tss;
static XN_ALIGNED(16) uint64_t gdt[5];

/* Access byte / flags for the flat code and data descriptors. */
#define SEG_KERNEL_CODE 0x00AF9A000000FFFFull  /* P, DPL0, S, exec/read, L=1, G */
#define SEG_KERNEL_DATA 0x00CF92000000FFFFull  /* P, DPL0, S, read/write, D/B, G */
#define TSS_TYPE_AVAILABLE 0x89                /* P, DPL0, 64-bit TSS (available) */

static void set_tss_descriptor(uint64_t *slot, uint64_t base, uint32_t limit)
{
    slot[0] = (limit & 0xFFFFull) | ((base & 0xFFFFFFull) << 16) |
              ((uint64_t)TSS_TYPE_AVAILABLE << 40) | (((uint64_t)limit >> 16 & 0xF) << 48) |
              (((base >> 24) & 0xFFull) << 56);
    slot[1] = base >> 32;
}

/* The top of a stack array; stacks grow down and must stay 16-byte aligned. */
static uint64_t stack_top(uint8_t *stack, size_t size)
{
    return ((uint64_t)(uintptr_t)(stack + size)) & ~0xFull;
}

void gdt_init(void)
{
    memset(&tss, 0, sizeof(tss));
    tss.ist[IST_DOUBLE_FAULT - 1] = stack_top(ist_df_stack, sizeof(ist_df_stack));
    tss.ist[IST_NMI - 1] = stack_top(ist_nmi_stack, sizeof(ist_nmi_stack));
    tss.ist[IST_MACHINE_CHECK - 1] = stack_top(ist_mc_stack, sizeof(ist_mc_stack));
    tss.iopb_offset = sizeof(tss);     /* no I/O permission bitmap */

    gdt[0] = 0;
    gdt[GDT_KERNEL_CODE / 8] = SEG_KERNEL_CODE;
    gdt[GDT_KERNEL_DATA / 8] = SEG_KERNEL_DATA;
    set_tss_descriptor(&gdt[GDT_TSS / 8], (uint64_t)(uintptr_t)&tss, sizeof(tss) - 1);

    struct descriptor_pointer gdtr = { sizeof(gdt) - 1, (uint64_t)(uintptr_t)gdt };

    /*
     * Load the GDT, reload CS with a far return (MOV cannot load CS), then
     * the data segment registers, then the task register.
     */
    __asm__ volatile(
        "lgdt %0\n\t"
        "pushq %1\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n"
        "1:\n\t"
        "movw %w2, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%ss\n\t"
        "xorl %%eax, %%eax\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw %w3, %%ax\n\t"
        "ltr %%ax\n\t"
        :
        : "m"(gdtr), "i"(GDT_KERNEL_CODE), "i"(GDT_KERNEL_DATA), "i"(GDT_TSS)
        : "rax", "memory");
}
