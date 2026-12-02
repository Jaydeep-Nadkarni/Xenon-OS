/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/core/acpi.c (table discovery) and kernel/core/madt.c.
 *
 * Physical memory is simulated: physmap_map() translates "physical"
 * addresses inside a host buffer and counts live mappings, so the tests
 * also catch leaked or unbalanced mappings.
 */
#include <stdint.h>
#include <stdlib.h>
#include "test.h"
#include <xenon/acpi.h>
#include <xenon/physmap.h>

/* ---- simulated physical memory ---- */

#define PHYS_BASE 0x000e0000u
#define PHYS_SIZE 0x10000u

static uint8_t phys_mem[PHYS_SIZE];
static int live_mappings;
static size_t live_bytes;

void *physmap_map(uint64_t phys, size_t size, enum physmap_kind kind)
{
    (void)kind;
    if (size == 0 || phys < PHYS_BASE || phys - PHYS_BASE > PHYS_SIZE ||
        size > PHYS_SIZE - (phys - PHYS_BASE))
        return NULL;
    live_mappings++;
    live_bytes += size;
    return phys_mem + (phys - PHYS_BASE);
}

void physmap_unmap(void *virt, size_t size)
{
    (void)virt;
    live_mappings--;
    live_bytes -= size;
}

size_t physmap_slots_used(void) { return 0; }
size_t physmap_slots_total(void) { return 0; }

/* ---- table builders ---- */

static uint8_t *at(uint32_t phys)
{
    return phys_mem + (phys - PHYS_BASE);
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }

static void fix_checksum(uint8_t *p, size_t len, size_t checksum_offset)
{
    p[checksum_offset] = 0;
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++)
        sum = (uint8_t)(sum + p[i]);
    p[checksum_offset] = (uint8_t)(0x100 - sum);
}

/* An SDT with `body_len` body bytes copied from `body`. */
static void make_sdt(uint32_t phys, const char *sig, const void *body, uint32_t body_len)
{
    uint8_t *p = at(phys);
    memset(p, 0, ACPI_SDT_HEADER_SIZE);
    memcpy(p, sig, 4);
    put32(p + 4, ACPI_SDT_HEADER_SIZE + body_len);
    p[8] = 1;
    memcpy(p + 10, "XENONT", 6);
    memcpy(p + ACPI_SDT_HEADER_SIZE, body, body_len);
    fix_checksum(p, ACPI_SDT_HEADER_SIZE + body_len, 9);
}

#define RSDP_AT  0x000e0000u
#define ROOT_AT  0x000e1000u
#define FACP_AT  0x000e2000u
#define APIC_AT  0x000e3000u

static void make_rsdp(uint8_t revision, uint32_t rsdt, uint64_t xsdt)
{
    uint8_t *p = at(RSDP_AT);
    memset(p, 0, 36);
    memcpy(p, "RSD PTR ", 8);
    memcpy(p + 9, "BOCHS ", 6);
    p[15] = revision;
    put32(p + 16, rsdt);
    fix_checksum(p, 20, 8);
    if (revision >= 2) {
        put32(p + 20, 36);
        put64(p + 24, xsdt);
        fix_checksum(p, 36, 32);
    }
}

static const uint8_t madt_qemu[] = {
    /* LAPIC address, flags (PCAT_COMPAT) */
    0x00, 0x00, 0xe0, 0xfe, 0x01, 0x00, 0x00, 0x00,
    /* LAPIC: acpi 0, apic 0, enabled */
    0, 8, 0, 0, 1, 0, 0, 0,
    /* LAPIC: acpi 1, apic 1, enabled */
    0, 8, 1, 1, 1, 0, 0, 0,
    /* LAPIC: acpi 2, apic 2, neither enabled nor online-capable (skipped) */
    0, 8, 2, 2, 0, 0, 0, 0,
    /* LAPIC: acpi 3, apic 3, online-capable */
    0, 8, 3, 3, 2, 0, 0, 0,
    /* IOAPIC: id 0, address 0xfec00000, GSI base 0 */
    1, 12, 0, 0, 0x00, 0x00, 0xc0, 0xfe, 0, 0, 0, 0,
    /* Override: ISA IRQ 0 -> GSI 2, flags 0 (bus defaults) */
    2, 10, 0, 0, 2, 0, 0, 0, 0x00, 0x00,
    /* Override: ISA IRQ 9 -> GSI 9, active-high, level (0x000d) */
    2, 10, 0, 9, 9, 0, 0, 0, 0x0d, 0x00,
    /* Override: ISA IRQ 5 -> GSI 20, active-low, level (0x000f) */
    2, 10, 0, 5, 20, 0, 0, 0, 0x0f, 0x00,
    /* Override on a non-ISA bus: ignored */
    2, 10, 1, 3, 3, 0, 0, 0, 0x00, 0x00,
    /* LAPIC NMI: all processors, flags 0, LINT1 */
    4, 6, 0xff, 0x00, 0x00, 1,
    /* x2APIC entry (counted) */
    9, 16, 0, 0, 0x10, 0, 0, 0, 1, 0, 0, 0, 0x10, 0, 0, 0,
    /* Unknown entry type (skipped) */
    0x7f, 4, 0xaa, 0xbb,
};

static void make_firmware(bool xsdt)
{
    memset(phys_mem, 0, sizeof(phys_mem));
    make_sdt(FACP_AT, "FACP", "\x01\x02\x03\x04", 4);
    make_sdt(APIC_AT, "APIC", madt_qemu, sizeof(madt_qemu));
    if (xsdt) {
        uint8_t body[16];
        put64(body, FACP_AT);
        put64(body + 8, APIC_AT);
        make_sdt(ROOT_AT, "XSDT", body, sizeof(body));
        make_rsdp(2, 0, ROOT_AT);
    } else {
        uint8_t body[8];
        put32(body, FACP_AT);
        put32(body + 4, APIC_AT);
        make_sdt(ROOT_AT, "RSDT", body, sizeof(body));
        make_rsdp(0, ROOT_AT, 0);
    }
}

/* ---- discovery ---- */

TEST(test_checksum)
{
    uint8_t ok[4] = { 0x10, 0x20, 0x30, 0xa0 };
    CHECK(acpi_checksum_ok(ok, 4));
    ok[1]++;
    CHECK(!acpi_checksum_ok(ok, 4));
    CHECK(acpi_checksum_ok(ok, 0));
}

static void check_discovery(bool xsdt)
{
    make_firmware(xsdt);
    live_mappings = 0;
    live_bytes = 0;
    struct acpi_info info;
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_OK);
    CHECK(info.uses_xsdt == xsdt);
    CHECK_U64(info.rsdp_revision, xsdt ? 2 : 0);
    CHECK_U64(info.table_count, 2);
    CHECK_U64(info.root_phys, ROOT_AT);
    CHECK_STR(info.oem_id, "BOCHS ");
    CHECK(live_mappings == 1);          /* only the root table stays mapped */

    const struct acpi_sdt_header *t = NULL;
    CHECK(acpi_find_table("APIC", &t) == ACPI_OK);
    CHECK(t != NULL && memcmp(t->signature, "APIC", 4) == 0);
    CHECK(live_mappings == 2);
    acpi_release_table(t);
    CHECK(live_mappings == 1);

    CHECK(acpi_find_table("HPET", &t) == ACPI_ERR_NOT_FOUND);
    CHECK(live_mappings == 1);
}

TEST(test_rsdt_discovery) { check_discovery(false); }
TEST(test_xsdt_discovery) { check_discovery(true); }

TEST(test_discovery_errors)
{
    struct acpi_info info;
    const struct acpi_sdt_header *t;

    make_firmware(false);
    at(RSDP_AT)[0] = 'X';
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_RSDP_SIGNATURE);

    make_firmware(false);
    at(RSDP_AT)[16] ^= 1;               /* RSDT address changes, checksum stale */
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_RSDP_CHECKSUM);

    make_firmware(true);
    at(RSDP_AT)[24] ^= 1;               /* extended checksum stale */
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_RSDP_CHECKSUM);

    make_firmware(true);
    put32(at(RSDP_AT) + 20, 8);         /* RSDP length too small */
    fix_checksum(at(RSDP_AT), 20, 8);
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_RSDP_LENGTH);

    make_firmware(false);
    at(ROOT_AT + ACPI_SDT_HEADER_SIZE)[0] ^= 0xff;  /* root checksum stale */
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_ROOT_CHECKSUM);

    make_firmware(false);
    memcpy(at(ROOT_AT), "XSDT", 4);     /* wrong signature for an RSDT */
    fix_checksum(at(ROOT_AT), ACPI_SDT_HEADER_SIZE + 8, 9);
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_ROOT_SIGNATURE);

    make_firmware(false);
    put32(at(ROOT_AT) + 4, ACPI_SDT_HEADER_SIZE + 7);   /* not a multiple of 4 */
    fix_checksum(at(ROOT_AT), ACPI_SDT_HEADER_SIZE + 7, 9);
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_ROOT_LENGTH);

    make_firmware(false);
    put32(at(ROOT_AT) + 4, 10);         /* shorter than a header */
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_ERR_ROOT_LENGTH);

    CHECK(acpi_init(0x1000, &info) == ACPI_ERR_MAP);  /* outside "memory" */

    make_firmware(false);
    CHECK(acpi_init(RSDP_AT, &info) == ACPI_OK);
    at(APIC_AT + 40)[0] ^= 1;           /* table body changes, checksum stale */
    CHECK(acpi_find_table("APIC", &t) == ACPI_ERR_TABLE_CHECKSUM);
    put32(at(APIC_AT) + 4, 0x7fffffff); /* absurd length */
    CHECK(acpi_find_table("APIC", &t) == ACPI_ERR_TABLE_LENGTH);
}

/* ---- MADT ---- */

TEST(test_madt_qemu_layout)
{
    make_firmware(false);
    struct madt_info m;
    CHECK(madt_parse(at(APIC_AT), ACPI_SDT_HEADER_SIZE + sizeof(madt_qemu), &m) == MADT_OK);
    CHECK_U64(m.lapic_address, 0xfee00000u);
    CHECK(!m.lapic_address_overridden);
    CHECK(m.pcat_compat);
    CHECK_U64(m.cpu_count, 3);
    CHECK_U64(m.cpu_enabled, 2);
    CHECK(m.cpus[0].apic_id == 0 && m.cpus[1].apic_id == 1 && m.cpus[2].apic_id == 3);
    CHECK(m.cpus[2].online_capable && !m.cpus[2].enabled);
    CHECK_U64(m.ioapic_count, 1);
    CHECK_U64(m.ioapics[0].address, 0xfec00000u);
    CHECK_U64(m.ioapics[0].gsi_base, 0);
    CHECK_U64(m.override_count, 3);
    CHECK_U64(m.nmi_count, 1);
    CHECK(m.nmis[0].acpi_id == 0xff && m.nmis[0].lint == 1);
    CHECK_U64(m.x2apic_entries, 1);
    CHECK_U64(m.ignored_entries, 2);    /* non-ISA override + unknown type */
    CHECK(!m.truncated);

    struct irq_route r;
    CHECK(madt_isa_route(&m, 0, &r));
    CHECK(r.gsi == 2 && !r.active_low && !r.level_triggered);
    CHECK(madt_isa_route(&m, 1, &r));
    CHECK(r.gsi == 1 && !r.active_low && !r.level_triggered);   /* identity */
    CHECK(madt_isa_route(&m, 9, &r));
    CHECK(r.gsi == 9 && !r.active_low && r.level_triggered);
    CHECK(madt_isa_route(&m, 5, &r));
    CHECK(r.gsi == 20 && r.active_low && r.level_triggered);
    CHECK(!madt_isa_route(&m, 16, &r));
}

TEST(test_madt_reserved_flags)
{
    struct madt_info m;
    memset(&m, 0, sizeof(m));
    struct irq_route r;
    m.overrides[3] = (struct madt_override){ true, 3, 0x0002 };   /* polarity 10 */
    CHECK(!madt_isa_route(&m, 3, &r));
    m.overrides[3].flags = 0x0008;                              /* trigger 10 */
    CHECK(!madt_isa_route(&m, 3, &r));
}

/* Build a MADT from raw entry bytes into a heap buffer. */
static uint8_t *madt_with(const uint8_t *entries, size_t len, size_t *total)
{
    *total = ACPI_SDT_HEADER_SIZE + 8 + len;
    uint8_t *t = calloc(1, *total);
    memcpy(t, "APIC", 4);
    put32(t + ACPI_SDT_HEADER_SIZE, 0xfee00000u);
    if (len)
        memcpy(t + ACPI_SDT_HEADER_SIZE + 8, entries, len);
    return t;
}

TEST(test_madt_malformed)
{
    struct madt_info m;
    size_t total;
    uint8_t *t;

    CHECK(madt_parse(madt_qemu, ACPI_SDT_HEADER_SIZE + 7, &m) == MADT_ERR_LENGTH);

    static const uint8_t zero_len[] = { 0, 0, 0, 0 };
    t = madt_with(zero_len, sizeof(zero_len), &total);
    CHECK(madt_parse(t, total, &m) == MADT_ERR_ENTRY);  /* would loop forever */
    free(t);

    static const uint8_t overrun[] = { 1, 12, 0, 0, 0, 0 };
    t = madt_with(overrun, sizeof(overrun), &total);
    CHECK(madt_parse(t, total, &m) == MADT_ERR_ENTRY);
    free(t);

    static const uint8_t short_lapic[] = { 0, 6, 0, 0, 1, 0 };
    t = madt_with(short_lapic, sizeof(short_lapic), &total);
    CHECK(madt_parse(t, total, &m) == MADT_ERR_ENTRY);
    free(t);

    static const uint8_t trailing[] = { 0, 8, 0, 0, 1, 0, 0, 0, 0x55 };
    t = madt_with(trailing, sizeof(trailing), &total);
    CHECK(madt_parse(t, total, &m) == MADT_ERR_ENTRY);
    free(t);

    static const uint8_t addr_override[] = { 5, 12, 0, 0, 0, 0, 0, 0xfe, 0x10, 0, 0, 0 };
    t = madt_with(addr_override, sizeof(addr_override), &total);
    CHECK(madt_parse(t, total, &m) == MADT_OK);
    CHECK(m.lapic_address_overridden);
    CHECK_U64(m.lapic_address, 0x00000010fe000000ull);
    free(t);

    t = madt_with(NULL, 0, &total);     /* no entries at all is valid */
    CHECK(madt_parse(t, total, &m) == MADT_OK);
    CHECK_U64(m.cpu_count, 0);
    free(t);
}

TEST(test_madt_truncation)
{
    uint8_t entries[70 * 8];
    for (int i = 0; i < 70; i++) {
        uint8_t e[8] = { 0, 8, (uint8_t)i, (uint8_t)i, 1, 0, 0, 0 };
        memcpy(entries + i * 8, e, 8);
    }
    size_t total;
    uint8_t *t = madt_with(entries, sizeof(entries), &total);
    struct madt_info m;
    CHECK(madt_parse(t, total, &m) == MADT_OK);
    CHECK_U64(m.cpu_count, MADT_MAX_CPUS);
    CHECK(m.truncated);
    free(t);
}

int main(void)
{
    RUN(test_checksum);
    RUN(test_rsdt_discovery);
    RUN(test_xsdt_discovery);
    RUN(test_discovery_errors);
    RUN(test_madt_qemu_layout);
    RUN(test_madt_reserved_flags);
    RUN(test_madt_malformed);
    RUN(test_madt_truncation);
    return test_summary("acpi/madt");
}
