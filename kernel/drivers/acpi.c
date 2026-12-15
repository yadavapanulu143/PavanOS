/*
 * Read-only ACPI discovery.
 *
 * The RSDP comes from the Multiboot 2 ACPI tag when the loader supplies one;
 * otherwise the BIOS search covers the EBDA and the 0xE0000..0xFFFFF window.
 * Only the RSDP, the RSDT/XSDT and the MADT are consumed.  No ACPI memory is
 * written and no power-management operation is performed.
 */

#include <acpi.h>

#include <bootinfo.h>
#include <kstring.h>
#include <stddef.h>
#include <vmm.h>

#define ACPI_PHYS_LIMIT 0x100000000ull
#define ACPI_EBDA_POINTER 0x040E
#define ACPI_BIOS_START 0xE0000ull
#define ACPI_BIOS_LENGTH 0x20000ull

static struct acpi_info info;

static void set_error(int status, const char *text)
{
    info.last_status = status;

    size_t i = 0;

    if (text != NULL) {
        while (text[i] != '\0' && i + 1 < sizeof(info.last_error)) {
            info.last_error[i] = text[i];
            i++;
        }
    }

    info.last_error[i] = '\0';
}

static bool read_rsdp(uint64_t address, uint8_t *revision,
                      uint64_t *root_address, bool *xsdt)
{
    if (address == 0 || address >= ACPI_PHYS_LIMIT)
        return false;

    const void *table = phys_to_virt(address);

    return acpi_validate_rsdp(table, ACPI_RSDP_V2_BYTES, revision,
                              root_address, xsdt) == ACPI_OK;
}

static uint64_t scan_rsdp(uint64_t start, uint64_t length)
{
    if (start >= ACPI_PHYS_LIMIT)
        return 0;

    if (length > ACPI_PHYS_LIMIT - start)
        length = ACPI_PHYS_LIMIT - start;

    const uint8_t *base = phys_to_virt(start);

    for (uint64_t offset = 0; offset + ACPI_RSDP_V1_BYTES <= length;
         offset += 16) {
        if (memcmp(base + offset, "RSD PTR ", 8) != 0)
            continue;

        uint64_t address = start + offset;
        uint8_t revision = 0;
        uint64_t root = 0;
        bool xsdt = false;

        if (read_rsdp(address, &revision, &root, &xsdt))
            return address;
    }

    return 0;
}

static uint64_t find_rsdp(void)
{
    const struct boot_info *boot = bootinfo_get();

    if ((boot->flags & BOOT_FLAG_ACPI) != 0 && boot->acpi_rsdp_phys != 0) {
        uint8_t revision = 0;
        uint64_t root = 0;
        bool xsdt = false;

        if (read_rsdp(boot->acpi_rsdp_phys, &revision, &root, &xsdt))
            return boot->acpi_rsdp_phys;
    }

    uint16_t ebda = *(volatile const uint16_t *)phys_to_virt(ACPI_EBDA_POINTER);
    uint64_t found = scan_rsdp((uint64_t)ebda << 4, 1024);

    if (found != 0)
        return found;

    return scan_rsdp(ACPI_BIOS_START, ACPI_BIOS_LENGTH);
}

static void record_table(uint64_t address, uint32_t length,
                         const struct acpi_table_header *header)
{
    if (info.table_count >= ACPI_MAX_TABLES)
        return;

    struct acpi_table_ref *ref = &info.tables[info.table_count++];

    ref->address = address;
    ref->length = length;
    memcpy(ref->signature, header->signature, 4);

    if (memcmp(header->signature, "APIC", 4) == 0) {
        struct acpi_madt_info madt;
        int rc = acpi_parse_madt(phys_to_virt(address), length, &madt);

        info.madt_status = rc;

        if (rc == ACPI_OK) {
            info.have_madt = true;
            info.madt = madt;
        }
    }
}

static int parse_root(uint64_t root_address, bool xsdt)
{
    if (root_address == 0 || root_address >= ACPI_PHYS_LIMIT)
        return ACPI_EINVAL;

    const struct acpi_table_header *root = phys_to_virt(root_address);
    uint32_t root_length = 0;
    const char *signature = xsdt ? "XSDT" : "RSDT";
    int rc = acpi_validate_table(root, ACPI_MAX_TABLE_BYTES, signature,
                                 &root_length);

    if (rc != ACPI_OK)
        return rc;

    info.root_address = root_address;
    memcpy(info.root_signature, signature, 4);
    info.root_signature[4] = '\0';

    uint32_t entry_size = xsdt ? 8u : 4u;
    uint32_t entries = (root_length - ACPI_HEADER_BYTES) / entry_size;
    const uint8_t *bytes = (const uint8_t *)root;

    for (uint32_t i = 0; i < entries; i++) {
        uint64_t address;

        if (xsdt) {
            uint64_t value;

            memcpy(&value, bytes + ACPI_HEADER_BYTES + i * 8u, 8);
            address = value;
        } else {
            uint32_t value;

            memcpy(&value, bytes + ACPI_HEADER_BYTES + i * 4u, 4);
            address = value;
        }

        if (address == 0 || address >= ACPI_PHYS_LIMIT)
            continue;

        const struct acpi_table_header *header = phys_to_virt(address);
        uint32_t length = 0;

        if (acpi_validate_table(header, ACPI_MAX_TABLE_BYTES, NULL,
                                &length) != ACPI_OK)
            continue;

        record_table(address, length, header);
    }

    return ACPI_OK;
}

int acpi_init(void)
{
    memset(&info, 0, sizeof(info));
    info.last_status = ACPI_ENOTFOUND;
    info.madt_status = ACPI_ENOTFOUND;

    uint64_t address = find_rsdp();

    if (address == 0) {
        set_error(ACPI_ENOTFOUND, "RSDP not found");
        return ACPI_ENOTFOUND;
    }

    const struct acpi_rsdp *rsdp = phys_to_virt(address);
    uint8_t revision = 0;
    uint64_t root = 0;
    bool xsdt = false;
    int rc = acpi_validate_rsdp(rsdp, ACPI_RSDP_V2_BYTES, &revision, &root,
                                &xsdt);

    if (rc != ACPI_OK) {
        set_error(rc, acpi_status_string(rc));
        return rc;
    }

    info.present = true;
    info.rsdp_address = address;
    info.revision = revision;
    info.xsdt = xsdt;
    memcpy(info.oem_id, rsdp->oem_id, 6);
    info.oem_id[6] = '\0';

    rc = parse_root(root, xsdt);

    if (rc != ACPI_OK) {
        set_error(rc, acpi_status_string(rc));
        return rc;
    }

    info.valid = true;
    info.last_status = ACPI_OK;
    info.last_error[0] = '\0';
    return ACPI_OK;
}

bool acpi_ready(void)
{
    return info.valid;
}

const struct acpi_info *acpi_info(void)
{
    return &info;
}

int acpi_last_status(void)
{
    return info.last_status;
}
