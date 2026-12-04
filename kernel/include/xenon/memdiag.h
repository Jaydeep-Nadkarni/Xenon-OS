/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — memory manager self-test, benchmark and report (shell
 * commands `memtest`, `membench` and the memory part of `meminfo`).
 */
#ifndef XENON_MEMDIAG_H
#define XENON_MEMDIAG_H

#include <stdbool.h>

/* Print allocator state: frames, page tables, kernel virtual area, heap. */
void memdiag_report(void);

/*
 * Exercise every allocator on live memory, verify data patterns and that
 * all memory is returned. Prints one line per check and a PASS/FAIL line.
 */
bool memdiag_selftest(void);

/* Measure allocation and free latency; prints a table in ns per operation. */
void memdiag_benchmark(void);

#endif /* XENON_MEMDIAG_H */
