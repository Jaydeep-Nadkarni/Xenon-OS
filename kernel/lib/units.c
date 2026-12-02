/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — human-readable units (pure logic).
 */
#include <xenon/format.h>
#include <xenon/units.h>

size_t format_bytes(char *buf, size_t size, uint64_t bytes)
{
    static const char *const units[] = { "KiB", "MiB", "GiB", "TiB", "PiB", "EiB" };
    if (bytes < 1024)
        return ksnprintf(buf, size, "%llu B", (unsigned long long)bytes);

    int u = 0;
    uint64_t unit = 1024;
    while (u < 5 && bytes / unit >= 1024) {
        unit *= 1024;
        u++;
    }
    uint64_t whole = bytes / unit;
    uint64_t rem = bytes % unit;
    /* rem < unit <= 2^60, so rem * 10 cannot overflow. Round half up. */
    uint64_t tenths = (rem * 10 + unit / 2) / unit;
    if (tenths == 10) {
        whole++;
        tenths = 0;
    }
    return ksnprintf(buf, size, "%llu.%llu %s", (unsigned long long)whole,
                     (unsigned long long)tenths, units[u]);
}

void unix_to_utc(int64_t seconds, struct utc_time *out)
{
    /* Floor division so negative timestamps (before 1970) work. */
    int64_t days = seconds / 86400;
    int64_t secs = seconds % 86400;
    if (secs < 0) {
        secs += 86400;
        days--;
    }
    out->hour = (uint32_t)(secs / 3600);
    out->minute = (uint32_t)(secs % 3600 / 60);
    out->second = (uint32_t)(secs % 60);

    /* Howard Hinnant's civil_from_days algorithm. */
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;                                   /* [0, 146096] */
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; /* [0, 399] */
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);             /* [0, 365] */
    int64_t mp = (5 * doy + 2) / 153;                                  /* [0, 11] */
    int64_t d = doy - (153 * mp + 2) / 5 + 1;                          /* [1, 31] */
    int64_t m = mp < 10 ? mp + 3 : mp - 9;                             /* [1, 12] */
    out->year = y + (m <= 2);
    out->month = (uint32_t)m;
    out->day = (uint32_t)d;
}
