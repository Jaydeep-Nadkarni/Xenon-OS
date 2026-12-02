/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — human-readable formatting helpers (pure, host-testable).
 */
#ifndef XENON_UNITS_H
#define XENON_UNITS_H

#include <stddef.h>
#include <stdint.h>

/* "512 B", "1.5 KiB", "511.9 MiB", ... (binary units, one decimal). */
size_t format_bytes(char *buf, size_t size, uint64_t bytes);

struct utc_time {
    int64_t year;
    uint32_t month;   /* 1-12 */
    uint32_t day;     /* 1-31 */
    uint32_t hour, minute, second;
};

/* Convert a UNIX timestamp (seconds) to a proleptic Gregorian UTC date. */
void unix_to_utc(int64_t seconds, struct utc_time *out);

#endif /* XENON_UNITS_H */
