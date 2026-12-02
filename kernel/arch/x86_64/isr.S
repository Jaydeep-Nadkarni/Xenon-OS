/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — interrupt entry stubs (x86_64, GNU as, AT&T syntax).
 *
 * One 16-byte stub per vector, laid out back to back from isr_stubs so the
 * IDT can compute stub addresses as isr_stubs + 16 * vector. Each stub
 * pushes a dummy error code (unless the CPU pushes one for that vector)
 * and the vector number, then jumps to isr_common.
 *
 * isr_common saves all general-purpose registers in the order described by
 * struct interrupt_frame (arch/interrupts.h), calls
 * interrupt_dispatch(frame) per the System V ABI (frame pointer in %rdi;
 * the callee preserves rbx, rbp, r12-r15), restores the registers and
 * returns with IRETQ.
 *
 * Stack alignment: in 64-bit mode the CPU aligns RSP to 16 bytes before
 * pushing its 5-word frame. 5 + error code + vector + 15 registers = 22
 * words = 176 bytes, a multiple of 16, so RSP is 16-byte aligned at the
 * CALL as the ABI requires.
 *
 * Assumptions: no ring 3 code exists yet (V0.6), so there is no SWAPGS.
 * The kernel uses no FP/SIMD, so no extended state is saved. All gates are
 * interrupt gates: IF is clear for the whole handler, so handlers never
 * nest (except NMI/#MC/#DF, which run on their own IST stacks).
 */

#define STUB_SIZE 16

    .section .text
    .code64

    .balign STUB_SIZE
    .globl isr_stubs
isr_stubs:
    .set vec, 0
    .rept 256
    /* .org refuses to move backwards, so an oversized stub is a build error. */
    .org isr_stubs + vec * STUB_SIZE, 0xCC
    /* Vectors where the CPU pushes an error code: #DF #TS #NP #SS #GP #PF
     * #AC #CP #VC #SX. */
    .if (vec == 8) || (vec == 10) || (vec == 11) || (vec == 12) || (vec == 13) || (vec == 14) || (vec == 17) || (vec == 21) || (vec == 29) || (vec == 30)
    pushq $vec
    .else
    pushq $0
    pushq $vec
    .endif
    jmp isr_common
    .set vec, vec + 1
    .endr
    .org isr_stubs + 256 * STUB_SIZE, 0xCC

isr_common:
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, %rdi
    call interrupt_dispatch

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp          /* vector and error code */
    iretq

    .section .note.GNU-stack, "", @progbits
