/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — ACPI root table discovery (RSDP -> RSDT/XSDT -> tables).
 *
 * References: ACPI 6.5, sections 5.2.5 (RSDP), 5.2.7 (RSDT), 5.2.8 (XSDT).
 */
#include <xenon/acpi.h>
#include <xenon/physmap.h>
#include <xenon/string.h>

#define RSDP_V1_SIZE       20
#define RSDP_V2_SIZE       36
#define RSDP_MAX_LENGTH    4096           /* far above any real RSDP */
#define ROOT_MAX_ENTRIES   1024
#define TABLE_MAX_LENGTH   (1024 * 1024)  /* bound for any single table */

static struct {
    bool ready;
    bool xsdt;
    const uint8_t *root;        /* mapped root table */
    uint32_t root_length;
    uint32_t entries;
} state;

const char *acpi_status_str(enum acpi_status st)
{
    switch (st) {
    case ACPI_OK:                 return "ok";
    case ACPI_ERR_MAP:            return "cannot map table";
    case ACPI_ERR_RSDP_SIGNATURE: return "bad RSDP signature";
    case ACPI_ERR_RSDP_CHECKSUM:  return "bad RSDP checksum";
    case ACPI_ERR_RSDP_LENGTH:    return "bad RSDP length";
    case ACPI_ERR_ROOT_SIGNATURE: return "bad RSDT/XSDT signature";
    case ACPI_ERR_ROOT_LENGTH:    return "bad RSDT/XSDT length";
    case ACPI_ERR_ROOT_CHECKSUM:  return "bad RSDT/XSDT checksum";
    case ACPI_ERR_NOT_FOUND:      return "table not found";
    case ACPI_ERR_TABLE_LENGTH:   return "bad table length";
    case ACPI_ERR_TABLE_CHECKSUM: return "bad table checksum";
    case ACPI_ERR_NOT_INITIALIZED: return "ACPI not initialized";
    }
    return "unknown";
}

bool acpi_checksum_ok(const void *data, size_t length)
{
    const uint8_t *p = data;
    uint8_t sum = 0;
    for (size_t i = 0; i < length; i++)
        sum = (uint8_t)(sum + p[i]);
    return sum == 0;
}

static uint32_t read_u32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint64_t read_u64(const uint8_t *p)
{
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

/* Map an SDT: header first to learn the length, then the whole table. */
static enum acpi_status map_table(uint64_t phys, const uint8_t **out, uint32_t *length,
                                  uint32_t max_length)
{
    const uint8_t *hdr = physmap_map(phys, ACPI_SDT_HEADER_SIZE, PHYSMAP_READONLY);
    if (!hdr)
        return ACPI_ERR_MAP;
    uint32_t len = read_u32(hdr + 4);
    physmap_unmap((void *)(uintptr_t)hdr, ACPI_SDT_HEADER_SIZE);
    if (len < ACPI_SDT_HEADER_SIZE || len > max_length)
        return ACPI_ERR_TABLE_LENGTH;
    const uint8_t *table = physmap_map(phys, len, PHYSMAP_READONLY);
    if (!table)
        return ACPI_ERR_MAP;
    if (!acpi_checksum_ok(table, len)) {
        physmap_unmap((void *)(uintptr_t)table, len);
        return ACPI_ERR_TABLE_CHECKSUM;
    }
    *out = table;
    *length = len;
    return ACPI_OK;
}

enum acpi_status acpi_init(uint64_t rsdp_phys, struct acpi_info *out)
{
    memset(out, 0, sizeof(*out));
    const uint8_t *rsdp = physmap_map(rsdp_phys, RSDP_V2_SIZE, PHYSMAP_READONLY);
    if (!rsdp)
        return ACPI_ERR_MAP;
    if (memcmp(rsdp, "RSD PTR ", 8) != 0) {
        physmap_unmap((void *)(uintptr_t)rsdp, RSDP_V2_SIZE);
        return ACPI_ERR_RSDP_SIGNATURE;
    }
    enum acpi_status st = ACPI_OK;
    uint8_t revision = rsdp[15];
    uint64_t root = read_u32(rsdp + 16);   /* RSDT address */
    bool xsdt = false;
    if (!acpi_checksum_ok(rsdp, RSDP_V1_SIZE))
        st = ACPI_ERR_RSDP_CHECKSUM;
    if (st == ACPI_OK && revision >= 2) {
        uint32_t len = read_u32(rsdp + 20);
        if (len < RSDP_V2_SIZE || len > RSDP_MAX_LENGTH) {
            st = ACPI_ERR_RSDP_LENGTH;
        } else {
            const uint8_t *full = physmap_map(rsdp_phys, len, PHYSMAP_READONLY);
            if (!full) {
                st = ACPI_ERR_MAP;
            } else {
                if (!acpi_checksum_ok(full, len))
                    st = ACPI_ERR_RSDP_CHECKSUM;
                physmap_unmap((void *)(uintptr_t)full, len);
            }
        }
        uint64_t x = read_u64(rsdp + 24);
        if (st == ACPI_OK && x != 0) {
            root = x;
            xsdt = true;
        }
    }
    for (int i = 0; i < 6; i++) {
        char c = (char)rsdp[9 + i];
        out->oem_id[i] = (c >= 0x20 && c <= 0x7E) ? c : '?';
    }
    out->oem_id[6] = '\0';
    out->rsdp_revision = revision;
    physmap_unmap((void *)(uintptr_t)rsdp, RSDP_V2_SIZE);
    if (st != ACPI_OK)
        return st;

    const uint8_t *table;
    uint32_t len;
    st = map_table(root, &table, &len, ACPI_SDT_HEADER_SIZE + ROOT_MAX_ENTRIES * 8);
    if (st == ACPI_ERR_TABLE_LENGTH)
        return ACPI_ERR_ROOT_LENGTH;
    if (st == ACPI_ERR_TABLE_CHECKSUM)
        return ACPI_ERR_ROOT_CHECKSUM;
    if (st != ACPI_OK)
        return st;
    if (memcmp(table, xsdt ? "XSDT" : "RSDT", 4) != 0) {
        physmap_unmap((void *)(uintptr_t)table, len);
        return ACPI_ERR_ROOT_SIGNATURE;
    }
    uint32_t entry_size = xsdt ? 8 : 4;
    if ((len - ACPI_SDT_HEADER_SIZE) % entry_size != 0) {
        physmap_unmap((void *)(uintptr_t)table, len);
        return ACPI_ERR_ROOT_LENGTH;
    }

    state.ready = true;
    state.xsdt = xsdt;
    state.root = table;
    state.root_length = len;
    state.entries = (len - ACPI_SDT_HEADER_SIZE) / entry_size;
    out->uses_xsdt = xsdt;
    out->root_phys = root;
    out->table_count = state.entries;
    return ACPI_OK;
}

enum acpi_status acpi_find_table(const char signature[4], const struct acpi_sdt_header **table)
{
    if (!state.ready)
        return ACPI_ERR_NOT_INITIALIZED;
    for (uint32_t i = 0; i < state.entries; i++) {
        const uint8_t *entry = state.root + ACPI_SDT_HEADER_SIZE + i * (state.xsdt ? 8 : 4);
        uint64_t phys = state.xsdt ? read_u64(entry) : read_u32(entry);
        if (phys == 0)
            continue;
        const uint8_t *hdr = physmap_map(phys, 4, PHYSMAP_READONLY);
        if (!hdr)
            return ACPI_ERR_MAP;
        bool match = memcmp(hdr, signature, 4) == 0;
        physmap_unmap((void *)(uintptr_t)hdr, 4);
        if (!match)
            continue;
        const uint8_t *t;
        uint32_t len;
        enum acpi_status st = map_table(phys, &t, &len, TABLE_MAX_LENGTH);
        if (st != ACPI_OK)
            return st;
        *table = (const struct acpi_sdt_header *)(const void *)t;
        return ACPI_OK;
    }
    return ACPI_ERR_NOT_FOUND;
}

void acpi_release_table(const struct acpi_sdt_header *table)
{
    uint32_t len;
    memcpy(&len, &table->length, sizeof(len));
    physmap_unmap((void *)(uintptr_t)table, len);
}
