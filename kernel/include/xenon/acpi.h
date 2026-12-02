/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — ACPI static table discovery and MADT parsing.
 *
 * Only what interrupt routing needs: RSDP -> RSDT/XSDT -> a table by
 * signature, and the MADT (APIC) table. There is no AML interpreter.
 *
 * Firmware tables are untrusted input: every signature, length and
 * checksum is validated, every entry is bounds-checked, and fixed-size
 * result arrays report truncation instead of overflowing.
 *
 * Neither module touches hardware or logs; physical memory is reached only
 * through physmap_map(), so both are unit-tested on the host.
 */
#ifndef XENON_ACPI_H
#define XENON_ACPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xenon/compiler.h>

#define ACPI_SDT_HEADER_SIZE 36

struct XN_PACKED acpi_sdt_header {
    char signature[4];
    uint32_t length;
    uint8_t revision;
    uint8_t checksum;
    char oem_id[6];
    char oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
};
XN_STATIC_ASSERT(sizeof(struct acpi_sdt_header) == ACPI_SDT_HEADER_SIZE, "SDT header");

enum acpi_status {
    ACPI_OK = 0,
    ACPI_ERR_MAP,               /* physmap window full or address invalid */
    ACPI_ERR_RSDP_SIGNATURE,
    ACPI_ERR_RSDP_CHECKSUM,
    ACPI_ERR_RSDP_LENGTH,
    ACPI_ERR_ROOT_SIGNATURE,
    ACPI_ERR_ROOT_LENGTH,
    ACPI_ERR_ROOT_CHECKSUM,
    ACPI_ERR_NOT_FOUND,
    ACPI_ERR_TABLE_LENGTH,
    ACPI_ERR_TABLE_CHECKSUM,
    ACPI_ERR_NOT_INITIALIZED,
};

const char *acpi_status_str(enum acpi_status st);

struct acpi_info {
    uint8_t rsdp_revision;      /* 0 = ACPI 1.0 (RSDT), >= 2 = XSDT available */
    bool uses_xsdt;
    char oem_id[7];             /* from the RSDP, printable, NUL-terminated */
    uint64_t root_phys;
    uint32_t table_count;
};

/* Sum of all bytes is 0 mod 256 (the ACPI checksum rule). */
bool acpi_checksum_ok(const void *data, size_t length);

/* Validate the RSDP and root table at `rsdp_phys`; keeps the root mapped. */
enum acpi_status acpi_init(uint64_t rsdp_phys, struct acpi_info *out);

/*
 * Find the first table with `signature`, map it whole (read-only) and
 * validate its length and checksum. On success `*table` stays mapped; the
 * caller releases it with acpi_release_table() when done.
 */
enum acpi_status acpi_find_table(const char signature[4], const struct acpi_sdt_header **table);
void acpi_release_table(const struct acpi_sdt_header *table);

/* ---- MADT ("APIC") ---- */

#define MADT_MAX_CPUS     64
#define MADT_MAX_IOAPICS  8
#define MADT_MAX_NMIS     8
#define MADT_ISA_IRQS     16

struct madt_cpu {
    uint8_t acpi_id;
    uint8_t apic_id;
    bool enabled;           /* usable now */
    bool online_capable;    /* may be enabled at runtime */
};

struct madt_ioapic {
    uint8_t id;
    uint32_t address;
    uint32_t gsi_base;
};

struct madt_override {
    bool present;
    uint32_t gsi;
    uint16_t flags;         /* MPS INTI flags: polarity [1:0], trigger [3:2] */
};

struct madt_nmi {
    uint8_t acpi_id;        /* 0xFF = all processors */
    uint16_t flags;
    uint8_t lint;           /* 0 or 1 */
};

struct madt_info {
    uint64_t lapic_address;     /* after any 64-bit address override */
    bool lapic_address_overridden;
    bool pcat_compat;           /* dual 8259 PICs present */

    size_t cpu_count;           /* entries stored (enabled or online-capable) */
    size_t cpu_enabled;         /* of those, enabled */
    struct madt_cpu cpus[MADT_MAX_CPUS];

    size_t ioapic_count;
    struct madt_ioapic ioapics[MADT_MAX_IOAPICS];

    size_t override_count;
    struct madt_override overrides[MADT_ISA_IRQS];   /* indexed by ISA IRQ */

    size_t nmi_count;
    struct madt_nmi nmis[MADT_MAX_NMIS];

    size_t x2apic_entries;      /* processors only describable as x2APIC */
    size_t ignored_entries;     /* unknown types, non-ISA overrides */
    bool truncated;             /* some entries did not fit the arrays above */
};

enum madt_status {
    MADT_OK = 0,
    MADT_ERR_LENGTH,            /* table shorter than its fixed header */
    MADT_ERR_ENTRY,             /* an entry overruns the table or is too short */
};

/* Parse a whole MADT (`length` bytes starting at the SDT header). */
enum madt_status madt_parse(const void *table, size_t length, struct madt_info *out);

struct irq_route {
    uint32_t gsi;
    bool active_low;
    bool level_triggered;
};

/*
 * Resolve ISA IRQ `irq` through the MADT's interrupt source overrides
 * (identity mapping, active-high, edge-triggered by default). Returns false
 * for an IRQ >= 16 or flags using reserved encodings.
 */
bool madt_isa_route(const struct madt_info *madt, uint8_t irq, struct irq_route *out);

#endif /* XENON_ACPI_H */
