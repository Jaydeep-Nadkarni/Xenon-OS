/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — MADT (Multiple APIC Description Table) parser.
 *
 * Reference: ACPI 6.5, section 5.2.12. Pure function over a byte buffer.
 */
#include <xenon/acpi.h>
#include <xenon/string.h>

#define MADT_FIXED_SIZE   (ACPI_SDT_HEADER_SIZE + 8)  /* + LAPIC address + flags */
#define MADT_PCAT_COMPAT  1u

enum {
    ENTRY_LAPIC = 0,
    ENTRY_IOAPIC = 1,
    ENTRY_OVERRIDE = 2,
    ENTRY_NMI_SOURCE = 3,
    ENTRY_LAPIC_NMI = 4,
    ENTRY_LAPIC_ADDRESS = 5,
    ENTRY_X2APIC = 9,
};

static uint16_t u16_at(const uint8_t *p)
{
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint32_t u32_at(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint64_t u64_at(const uint8_t *p)
{
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

/* Minimum length of each entry type the parser reads. */
static uint8_t min_length(uint8_t type)
{
    switch (type) {
    case ENTRY_LAPIC:         return 8;
    case ENTRY_IOAPIC:        return 12;
    case ENTRY_OVERRIDE:      return 10;
    case ENTRY_LAPIC_NMI:     return 6;
    case ENTRY_LAPIC_ADDRESS: return 12;
    default:                  return 2;
    }
}

enum madt_status madt_parse(const void *table, size_t length, struct madt_info *m)
{
    memset(m, 0, sizeof(*m));
    if (length < MADT_FIXED_SIZE)
        return MADT_ERR_LENGTH;
    const uint8_t *t = table;
    m->lapic_address = u32_at(t + ACPI_SDT_HEADER_SIZE);
    m->pcat_compat = u32_at(t + ACPI_SDT_HEADER_SIZE + 4) & MADT_PCAT_COMPAT;

    size_t off = MADT_FIXED_SIZE;
    while (off < length) {
        if (length - off < 2)
            return MADT_ERR_ENTRY;
        const uint8_t *e = t + off;
        uint8_t type = e[0], len = e[1];
        if (len < min_length(type) || len > length - off)
            return MADT_ERR_ENTRY;

        switch (type) {
        case ENTRY_LAPIC: {
            uint32_t flags = u32_at(e + 4);
            bool enabled = flags & 1, capable = flags & 2;
            if (!enabled && !capable)
                break;  /* permanently unusable processor */
            if (m->cpu_count == MADT_MAX_CPUS) {
                m->truncated = true;
                break;
            }
            m->cpus[m->cpu_count++] = (struct madt_cpu){ e[2], e[3], enabled, capable };
            if (enabled)
                m->cpu_enabled++;
            break;
        }
        case ENTRY_IOAPIC:
            if (m->ioapic_count == MADT_MAX_IOAPICS) {
                m->truncated = true;
                break;
            }
            m->ioapics[m->ioapic_count++] =
                (struct madt_ioapic){ e[2], u32_at(e + 4), u32_at(e + 8) };
            break;
        case ENTRY_OVERRIDE: {
            uint8_t bus = e[2], source = e[3];
            if (bus != 0 || source >= MADT_ISA_IRQS) {
                m->ignored_entries++;
                break;
            }
            if (!m->overrides[source].present)
                m->override_count++;
            /* A later duplicate replaces an earlier one. */
            m->overrides[source] = (struct madt_override){ true, u32_at(e + 4), u16_at(e + 8) };
            break;
        }
        case ENTRY_LAPIC_NMI:
            if (m->nmi_count == MADT_MAX_NMIS) {
                m->truncated = true;
                break;
            }
            m->nmis[m->nmi_count++] = (struct madt_nmi){ e[2], u16_at(e + 3), e[5] };
            break;
        case ENTRY_LAPIC_ADDRESS:
            m->lapic_address = u64_at(e + 4);
            m->lapic_address_overridden = true;
            break;
        case ENTRY_X2APIC:
            m->x2apic_entries++;
            break;
        default:
            m->ignored_entries++;
            break;
        }
        off += len;
    }
    return MADT_OK;
}

bool madt_isa_route(const struct madt_info *m, uint8_t irq, struct irq_route *out)
{
    if (irq >= MADT_ISA_IRQS)
        return false;
    /* ISA defaults: identity GSI, active-high, edge-triggered. */
    *out = (struct irq_route){ irq, false, false };
    const struct madt_override *o = &m->overrides[irq];
    if (!o->present)
        return true;
    out->gsi = o->gsi;
    switch (o->flags & 3) {
    case 0: /* conforms to the bus: ISA is active-high */
    case 1: out->active_low = false; break;
    case 3: out->active_low = true; break;
    default: return false;
    }
    switch ((o->flags >> 2) & 3) {
    case 0: /* conforms to the bus: ISA is edge-triggered */
    case 1: out->level_triggered = false; break;
    case 3: out->level_triggered = true; break;
    default: return false;
    }
    return true;
}
