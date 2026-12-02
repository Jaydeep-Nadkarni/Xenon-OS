/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — kernel-level interactive command shell (V0.1).
 *
 * Runs in ring 0 with polled input. It will be replaced by a userspace shell
 * in V0.6; it exists to inspect and exercise the kernel during bring-up.
 */
#ifndef XENON_SHELL_H
#define XENON_SHELL_H

#include <xenon/compiler.h>

XN_NORETURN void shell_run(void);

#endif /* XENON_SHELL_H */
