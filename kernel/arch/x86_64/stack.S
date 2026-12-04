/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — switch to a new stack and continue there.
 *
 * void arch_run_on_stack(void *stack_top, void (*fn)(void))   (noreturn)
 *   rdi = stack_top, 16-byte aligned
 *   rsi = fn
 *
 * RBP is cleared so frame-pointer backtraces stop at fn. The CALL pushes
 * a return address, leaving RSP = 8 mod 16 at fn's entry as the System V
 * ABI requires. fn must not return; if it does, UD2 raises #UD.
 */
    .section .text
    .globl arch_run_on_stack
    .type arch_run_on_stack, @function
arch_run_on_stack:
    movq %rdi, %rsp
    xorl %ebp, %ebp
    callq *%rsi
    ud2
    .size arch_run_on_stack, . - arch_run_on_stack
