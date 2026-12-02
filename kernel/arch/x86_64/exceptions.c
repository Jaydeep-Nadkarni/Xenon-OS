/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — CPU exception handling.
 *
 * #BP (INT3) is reported and execution resumes after the instruction; it
 * exercises the full interrupt return path. Every other exception is fatal
 * in V0.2: nothing can be recovered yet (no demand paging, no user mode),
 * so the handler panics with the exception, error code and a full register
 * dump on serial and screen.
 *
 * #DF, NMI and #MC run on dedicated IST stacks (gdt.c), so they are
 * reported even if the faulting code exhausted or corrupted its stack.
 */
#include <stdint.h>
#include <arch/cpu.h>
#include <arch/interrupts.h>
#include <xenon/format.h>
#include <xenon/log.h>
#include <xenon/panic.h>
#include <xenon/string.h>

static const char *const names[VEC_EXCEPTION_COUNT] = {
    [0] = "#DE divide error",
    [1] = "#DB debug",
    [2] = "NMI",
    [3] = "#BP breakpoint",
    [4] = "#OF overflow",
    [5] = "#BR bound range exceeded",
    [6] = "#UD invalid opcode",
    [7] = "#NM device not available",
    [8] = "#DF double fault",
    [9] = "coprocessor segment overrun",
    [10] = "#TS invalid TSS",
    [11] = "#NP segment not present",
    [12] = "#SS stack-segment fault",
    [13] = "#GP general protection",
    [14] = "#PF page fault",
    [16] = "#MF x87 floating-point error",
    [17] = "#AC alignment check",
    [18] = "#MC machine check",
    [19] = "#XM SIMD floating-point",
    [20] = "#VE virtualization exception",
    [21] = "#CP control protection",
    [28] = "#HV hypervisor injection",
    [29] = "#VC VMM communication",
    [30] = "#SX security exception",
};

const char *exception_name(uint64_t vector)
{
    if (vector < VEC_EXCEPTION_COUNT && names[vector])
        return names[vector];
    return "reserved exception";
}

/* Space for the register dump: 9 lines of at most ~80 characters. */
#define DUMP_SIZE 1024

static size_t dump_registers(char *buf, size_t size, const struct interrupt_frame *f,
                             uint64_t cr2)
{
    size_t n = 0;
#define DUMP(...) \
    do { if (n < size) n += ksnprintf(buf + n, size - n, __VA_ARGS__); } while (0)
    DUMP("RIP %016llx  CS %04llx  RFLAGS %016llx\n", (unsigned long long)f->rip,
         (unsigned long long)f->cs, (unsigned long long)f->rflags);
    DUMP("RSP %016llx  SS %04llx  ERR %016llx\n", (unsigned long long)f->rsp,
         (unsigned long long)f->ss, (unsigned long long)f->error_code);
    DUMP("RAX %016llx  RBX %016llx  RCX %016llx\n", (unsigned long long)f->rax,
         (unsigned long long)f->rbx, (unsigned long long)f->rcx);
    DUMP("RDX %016llx  RSI %016llx  RDI %016llx\n", (unsigned long long)f->rdx,
         (unsigned long long)f->rsi, (unsigned long long)f->rdi);
    DUMP("RBP %016llx  R8  %016llx  R9  %016llx\n", (unsigned long long)f->rbp,
         (unsigned long long)f->r8, (unsigned long long)f->r9);
    DUMP("R10 %016llx  R11 %016llx  R12 %016llx\n", (unsigned long long)f->r10,
         (unsigned long long)f->r11, (unsigned long long)f->r12);
    DUMP("R13 %016llx  R14 %016llx  R15 %016llx\n", (unsigned long long)f->r13,
         (unsigned long long)f->r14, (unsigned long long)f->r15);
    DUMP("CR0 %016llx  CR2 %016llx  CR3 %016llx\n", (unsigned long long)arch_read_cr0(),
         (unsigned long long)cr2, (unsigned long long)arch_read_cr3());
    DUMP("CR4 %016llx\n", (unsigned long long)arch_read_cr4());
    if (f->vector == 14) {
        uint64_t e = f->error_code;
        DUMP("page fault: %s %s in %s mode%s%s\n",
             (e & 1) ? "protection violation on" : "non-present page on",
             (e & 0x10) ? "instruction fetch" : (e & 2) ? "write" : "read",
             (e & 4) ? "user" : "kernel", (e & 8) ? ", reserved bit set" : "",
             (e & 0x20) ? ", protection key" : "");
    }
#undef DUMP
    return n;
}

void exception_handle(struct interrupt_frame *frame)
{
    /* Read CR2 first: a later fault (e.g. in the panic path) would replace it. */
    uint64_t cr2 = arch_read_cr2();

    if (frame->vector == 3) {
        /* RIP already points past the INT3; resuming simply continues. */
        log_info("Breakpoint (#BP) at %p; resuming", (void *)(uintptr_t)(frame->rip - 1));
        return;
    }

    static char dump[DUMP_SIZE];    /* static: keep the (possibly IST) stack small */
    dump_registers(dump, sizeof(dump), frame, cr2);
    panic_at_details(__FILE__, __LINE__, dump, "CPU exception %llu (%s), error code 0x%llx",
                     (unsigned long long)frame->vector, exception_name(frame->vector),
                     (unsigned long long)frame->error_code);
}

/* ---- deliberate faults, for the `fault` diagnostics command ---- */

/* Lower-half address that the kernel never maps (no identity map exists
 * under Limine base revision 6; the kernel lives in the higher half). */
#define UNMAPPED_ADDRESS 0x0000000000dead00ull

static const char *const fault_kinds[] = { "bp", "de", "ud", "gp", "pf", "df" };

const char *arch_fault_kinds(size_t index)
{
    return index < XN_ARRAY_SIZE(fault_kinds) ? fault_kinds[index] : 0;
}

bool arch_trigger_fault(const char *kind)
{
    if (strcmp(kind, "bp") == 0) {
        __asm__ volatile("int3" ::: "memory");
        return true;
    }
    if (strcmp(kind, "de") == 0) {
        /* DIV by a zero register (a C division by zero would be UB). */
        __asm__ volatile("xorl %%ecx, %%ecx\n\tdivl %%ecx" : : : "rax", "rcx", "rdx", "memory");
    } else if (strcmp(kind, "ud") == 0) {
        __asm__ volatile("ud2" ::: "memory");
    } else if (strcmp(kind, "gp") == 0) {
        /* Non-canonical address: #GP(0). */
        __asm__ volatile("movabsq $0x8000000000000000, %%rax\n\tmovq (%%rax), %%rax"
                         : : : "rax", "memory");
    } else if (strcmp(kind, "pf") == 0) {
        __asm__ volatile("movq (%0), %%rax" : : "r"(UNMAPPED_ADDRESS) : "rax", "memory");
    } else if (strcmp(kind, "df") == 0) {
        /*
         * Point RSP at a non-canonical address and push: the push raises
         * #SS, delivering #SS pushes to the same bad stack and faults again,
         * and that second contributory fault escalates to #DF, which only
         * succeeds because it switches to its IST stack.
         */
        __asm__ volatile("movabsq $0x8000000000000000, %%rsp\n\tpushq $0" ::: "memory");
    } else {
        return false;
    }
    panic("fault '%s' did not trap", kind);
}
