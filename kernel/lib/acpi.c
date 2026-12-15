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
