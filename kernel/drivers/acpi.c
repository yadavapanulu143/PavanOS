/*
 * Read-only ACPI discovery.
 *
 * The RSDP comes from one of four places, in this order:
 *
 *   1. the copy the Multiboot 2 loader embedded in tags 14/15 (the normal
 *      UEFI path: the tag payload is the RSDP itself, not a pointer),
 *   2. a physical address supplied by a loader,
 *   3. the UEFI system table's ACPI configuration table,
 *   4. the legacy EBDA / BIOS window scan used by Multiboot 1 boots.
 *
 * The RSDP, the RSDT/XSDT, the MADT and the FADT are consumed.  Nothing in
 * firmware memory is written; the FADT is only read so the power commands can
 * use a validated PM1 control block or reset register.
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

/* EFI_SYSTEM_TABLE field offsets (UEFI 2.x, 64-bit). */
#define EFI_ST_CONF_TABLE_COUNT 0x68u
#define EFI_ST_CONF_TABLE       0x70u
#define EFI_CONF_ENTRY_BYTES    24u
#define EFI_CONF_TABLE_MAX      64u

static struct acpi_info info;

/* Where the accepted RSDP bytes live: a loader copy or mapped firmware. */
static const void *rsdp_bytes;
static uint32_t rsdp_bytes_available;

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

static bool validate_at(uint64_t address, uint8_t *revision,
                        uint64_t *root_address, bool *xsdt)
{
    if (address == 0 || address >= ACPI_PHYS_LIMIT)
        return false;

    const void *table = phys_to_virt(address);

    if (acpi_validate_rsdp(table, ACPI_RSDP_V2_BYTES, revision, root_address,
                           xsdt) != ACPI_OK)
        return false;

    rsdp_bytes = table;
    rsdp_bytes_available = ACPI_RSDP_V2_BYTES;
    return true;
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

        if (validate_at(address, &revision, &root, &xsdt))
            return address;
    }

    return 0;
}

static bool rsdp_signature_matches(const uint8_t *bytes)
{
    return memcmp(bytes, "RSD PTR ", 8) == 0;
}

/*
 * The loader copy is the payload of Multiboot 2 tags 14/15.  It has no
 * physical address of its own, so it is validated in place; the root table
 * address inside it is still a physical address.
 */
static bool use_loader_copy(void)
{
    const struct boot_info *boot = bootinfo_get();

    if (boot->acpi_rsdp_bytes < ACPI_RSDP_V1_BYTES ||
        !rsdp_signature_matches(boot->acpi_rsdp))
        return false;

    uint8_t revision = 0;
    uint64_t root = 0;
    bool xsdt = false;

    if (acpi_validate_rsdp(boot->acpi_rsdp, boot->acpi_rsdp_bytes, &revision,
                           &root, &xsdt) != ACPI_OK)
        return false;

    rsdp_bytes = boot->acpi_rsdp;
    rsdp_bytes_available = boot->acpi_rsdp_bytes;
    info.rsdp_copy = true;
    return true;
}

/* The ACPI RSDP GUID from the UEFI specification, in EFI byte order. */
static const uint8_t acpi_table_guid[16] = {
    0x71, 0xE8, 0x68, 0x88, 0xF1, 0xE4, 0xD3, 0x11,
    0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81,
};

static bool efi_rsdp_address(uint64_t *address)
{
    const struct boot_info *boot = bootinfo_get();

    if (boot->efi_system_table == 0 ||
        boot->efi_system_table >= ACPI_PHYS_LIMIT)
        return false;

    const uint8_t *table = phys_to_virt(boot->efi_system_table);
    uint64_t count = 0;
    uint64_t entries = 0;

    memcpy(&count, table + EFI_ST_CONF_TABLE_COUNT, 8);
    memcpy(&entries, table + EFI_ST_CONF_TABLE, 8);

    if (entries == 0 || count == 0 || count > EFI_CONF_TABLE_MAX ||
        entries >= ACPI_PHYS_LIMIT)
        return false;

    const uint8_t *entry = phys_to_virt(entries);

    for (uint64_t i = 0; i < count; i++) {
        const uint8_t *base = entry + i * EFI_CONF_ENTRY_BYTES;

        if (memcmp(base, acpi_table_guid, sizeof(acpi_table_guid)) == 0) {
            uint64_t pointer = 0;

            memcpy(&pointer, base + 16, 8);

            if (pointer == 0 || pointer >= ACPI_PHYS_LIMIT)
                return false;

            *address = pointer;
            return true;
        }
    }

    return false;
}

static uint64_t find_rsdp(void)
{
    const struct boot_info *boot = bootinfo_get();

    if (use_loader_copy())
        return 0;

    if ((boot->flags & BOOT_FLAG_ACPI) != 0 && boot->acpi_rsdp_phys != 0) {
        uint8_t revision = 0;
        uint64_t root = 0;
        bool xsdt = false;

        if (validate_at(boot->acpi_rsdp_phys, &revision, &root, &xsdt))
            return boot->acpi_rsdp_phys;
    }

    uint64_t address = 0;

    if (efi_rsdp_address(&address)) {
        uint8_t revision = 0;
        uint64_t root = 0;
        bool xsdt = false;

        if (validate_at(address, &revision, &root, &xsdt))
            return address;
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
    } else if (memcmp(header->signature, "FACP", 4) == 0) {
        struct acpi_fadt_info fadt;
        int rc = acpi_parse_fadt(phys_to_virt(address), length, &fadt);

        info.fadt_status = rc;

        if (rc == ACPI_OK) {
            info.have_fadt = true;
            info.fadt = fadt;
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
    info.fadt_status = ACPI_ENOTFOUND;
    rsdp_bytes = NULL;
    rsdp_bytes_available = 0;

    uint64_t address = find_rsdp();

    if (rsdp_bytes == NULL) {
        set_error(ACPI_ENOTFOUND, "RSDP not found");
        return ACPI_ENOTFOUND;
    }

    const struct acpi_rsdp *rsdp = rsdp_bytes;
    uint8_t revision = 0;
    uint64_t root = 0;
    bool xsdt = false;
    int rc = acpi_validate_rsdp(rsdp, rsdp_bytes_available, &revision, &root,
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
