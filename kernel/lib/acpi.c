/*
 * ACPI table validation and MADT parsing.  This file has no hardware access,
 * so the host tests can feed synthetic tables through the same checks the
 * kernel uses.
 */

#include <acpi.h>

#include <kstring.h>
#include <stddef.h>

static uint8_t checksum8(const void *data, uint32_t length)
{
    const uint8_t *bytes = data;
    uint8_t sum = 0;

    for (uint32_t i = 0; i < length; i++)
        sum = (uint8_t)(sum + bytes[i]);

    return sum;
}

static bool signature_is(const void *data, const char signature[4])
{
    return memcmp(data, signature, 4) == 0;
}

int acpi_validate_rsdp(const void *data, uint32_t available, uint8_t *revision,
                       uint64_t *root_address, bool *xsdt)
{
    if (data == NULL || available < ACPI_RSDP_V1_BYTES)
        return ACPI_ETRUNCATED;

    const uint8_t *bytes = data;

    if (memcmp(bytes, "RSD PTR ", 8) != 0)
        return ACPI_EBADSIGNATURE;

    if (checksum8(bytes, ACPI_RSDP_V1_BYTES) != 0)
        return ACPI_EBADCHECKSUM;

    const struct acpi_rsdp *rsdp = data;
    uint8_t rev = rsdp->revision;

    if (rev >= 2) {
        if (available < ACPI_RSDP_V2_BYTES)
            return ACPI_ETRUNCATED;

        if (rsdp->length < ACPI_RSDP_V2_BYTES ||
            rsdp->length > available)
            return ACPI_ETRUNCATED;

        if (checksum8(bytes, rsdp->length) != 0)
            return ACPI_EBADCHECKSUM;

        if (rsdp->xsdt_address == 0)
            return ACPI_EINVAL;

        if (root_address != NULL)
            *root_address = rsdp->xsdt_address;
        if (xsdt != NULL)
            *xsdt = true;
    } else {
        if (rsdp->rsdt_address == 0)
            return ACPI_EINVAL;

        if (root_address != NULL)
            *root_address = rsdp->rsdt_address;
        if (xsdt != NULL)
            *xsdt = false;
    }

    if (revision != NULL)
        *revision = rev;

    return ACPI_OK;
}

int acpi_validate_table(const void *data, uint32_t available,
                        const char signature[4], uint32_t *length)
{
    if (data == NULL || available < ACPI_HEADER_BYTES)
        return ACPI_ETRUNCATED;

    const struct acpi_table_header *header = data;

    if (signature != NULL && !signature_is(header->signature, signature))
        return ACPI_EBADSIGNATURE;

    if (header->length < ACPI_HEADER_BYTES || header->length > available ||
        header->length > ACPI_MAX_TABLE_BYTES)
        return ACPI_ETRUNCATED;

    if (checksum8(data, header->length) != 0)
        return ACPI_EBADCHECKSUM;

    if (length != NULL)
        *length = header->length;

    return ACPI_OK;
}

int acpi_parse_madt(const void *data, uint32_t available,
                    struct acpi_madt_info *out)
{
    if (out == NULL)
        return ACPI_EINVAL;

    memset(out, 0, sizeof(*out));

    uint32_t length = 0;
    int rc = acpi_validate_table(data, available, "APIC", &length);

    if (rc != ACPI_OK)
        return rc;

    if (length < ACPI_MADT_HEADER_BYTES)
        return ACPI_ETRUNCATED;

    const uint8_t *bytes = data;
    uint32_t offset = ACPI_MADT_HEADER_BYTES;

    while (offset + 2 <= length) {
        uint8_t type = bytes[offset];
        uint8_t entry_length = bytes[offset + 1];

        if (entry_length < 2 || offset + entry_length > length)
            return ACPI_ETRUNCATED;

        switch (type) {
        case 0:     /* Processor Local APIC */
            if (entry_length < 8)
                return ACPI_ETRUNCATED;
            out->local_apics++;
            if ((bytes[offset + 4] & 0x01u) != 0)
                out->enabled_local_apics++;
            break;
        case 1:     /* I/O APIC */
            if (entry_length < 12)
                return ACPI_ETRUNCATED;
            out->io_apics++;
            break;
        case 2:     /* Interrupt Source Override */
            if (entry_length < 10)
                return ACPI_ETRUNCATED;
            out->interrupt_overrides++;
            break;
        case 9:     /* Processor Local x2APIC */
            if (entry_length < 16)
                return ACPI_ETRUNCATED;
            out->x2apics++;
            if ((bytes[offset + 8] & 0x01u) != 0)
                out->enabled_local_apics++;
            break;
        default:
            break;
        }

        offset += entry_length;
    }

    return ACPI_OK;
}

static uint32_t read_u32(const uint8_t *bytes, uint32_t offset)
{
    uint32_t value;

    memcpy(&value, bytes + offset, 4);
    return value;
}

static uint16_t read_u16(const uint8_t *bytes, uint32_t offset)
{
    uint16_t value;

    memcpy(&value, bytes + offset, 2);
    return value;
}

static uint64_t read_u64(const uint8_t *bytes, uint32_t offset)
{
    uint64_t value;

    memcpy(&value, bytes + offset, 8);
    return value;
}

int acpi_parse_fadt(const void *data, uint32_t available,
                    struct acpi_fadt_info *out)
{
    if (out == NULL)
        return ACPI_EINVAL;

    memset(out, 0, sizeof(*out));

    uint32_t length = 0;
    int rc = acpi_validate_table(data, available, "FACP", &length);

    if (rc != ACPI_OK)
        return rc;

    if (length < ACPI_FADT_MIN_BYTES)
        return ACPI_ETRUNCATED;

    const uint8_t *bytes = data;

    out->length = length;
    out->revision = bytes[8];
    out->sci_int = read_u16(bytes, 46);
    out->smi_command = read_u32(bytes, 48);
    out->acpi_enable = bytes[52];
    out->pm1a_event = read_u32(bytes, 56);
    out->pm1b_event = read_u32(bytes, 60);
    out->pm1a_control = read_u32(bytes, 64);
    out->pm1b_control = read_u32(bytes, 68);
    out->pm_timer = read_u32(bytes, 76);
    out->dsdt = read_u32(bytes, 40);
    out->flags = read_u32(bytes, ACPI_FADT_FLAGS_OFFSET);

    if ((out->flags & ACPI_FADT_FLAG_RESET_REG_SUP) != 0 &&
        length >= ACPI_FADT_RESET_MIN_BYTES) {
        const uint8_t *gas = bytes + ACPI_FADT_RESET_REG_OFFSET;

        out->reset.space = gas[0];
        out->reset.bit_width = gas[1];
        out->reset.bit_offset = gas[2];
        out->reset.access_size = gas[3];
        out->reset.address = read_u64(gas, 4);
        out->reset_value = bytes[ACPI_FADT_RESET_VALUE_OFFSET];
        out->have_reset = out->reset.address != 0 && out->reset_value != 0;
    }

    /*
     * Only the two address spaces the kernel can drive without a PCI
     * configuration walk are accepted, and only the access widths the CPU
     * can issue.  Anything else is reported as unsupported instead of being
     * guessed at.
     */
    if (out->have_reset) {
        bool space_ok = out->reset.space == ACPI_GAS_IO ||
                        out->reset.space == ACPI_GAS_MEMORY;
        bool size_ok = out->reset.access_size == 1 ||
                       out->reset.access_size == 2 ||
                       out->reset.access_size == 4;

        out->reset_supported = space_ok && size_ok &&
                               out->reset.address < 0x100000000ull;
    }

    out->valid = true;
    return ACPI_OK;
}

bool acpi_can_power_off(const struct acpi_fadt_info *fadt)
{
    return fadt != NULL && fadt->valid && fadt->pm1a_control != 0;
}

bool acpi_can_reset(const struct acpi_fadt_info *fadt)
{
    return fadt != NULL && fadt->valid && fadt->reset_supported;
}

const char *acpi_status_string(int status)
{
    switch (status) {
    case ACPI_OK:           return "ok";
    case ACPI_EINVAL:       return "invalid argument";
    case ACPI_ENOTFOUND:    return "RSDP not found";
    case ACPI_EBADCHECKSUM: return "bad checksum";
    case ACPI_ETRUNCATED:   return "truncated table";
    case ACPI_EBADSIGNATURE: return "bad signature";
    case ACPI_ENOTREADY:    return "paging not ready";
    case ACPI_EFULL:        return "table list full";
    default:                return "unknown error";
    }
}
