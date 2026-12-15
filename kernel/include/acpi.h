#ifndef PAVANOS_ACPI_H
#define PAVANOS_ACPI_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Read-only ACPI discovery.
 *
 * PavanOS only reads the RSDP, the RSDT/XSDT and the MADT.  It never writes
 * ACPI memory, programs the FADT, or performs power management.  Every table
 * is checked for its signature, declared length and checksum before a single
 * field is consumed.
 */

#define ACPI_MAX_TABLES 16
#define ACPI_MAX_TABLE_BYTES 65536u
#define ACPI_RSDP_V1_BYTES 20u
#define ACPI_RSDP_V2_BYTES 36u
#define ACPI_HEADER_BYTES 36u
#define ACPI_MADT_HEADER_BYTES 44u

struct acpi_rsdp {
    char signature[8];
    uint8_t checksum;
    char oem_id[6];
    uint8_t revision;
    uint32_t rsdt_address;
    uint32_t length;
    uint64_t xsdt_address;
    uint8_t extended_checksum;
    uint8_t reserved[3];
} __attribute__((packed));

struct acpi_table_header {
    char signature[4];
    uint32_t length;
    uint8_t revision;
    uint8_t checksum;
    char oem_id[6];
    char oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
} __attribute__((packed));

struct acpi_madt_info {
    uint32_t local_apics;
    uint32_t enabled_local_apics;
    uint32_t io_apics;
    uint32_t interrupt_overrides;
    uint32_t x2apics;
};

struct acpi_table_ref {
    uint64_t address;
    uint32_t length;
    char signature[4];
};

struct acpi_info {
    bool present;
    bool valid;
    bool xsdt;
    uint64_t rsdp_address;
    uint64_t root_address;
    uint8_t revision;
    char oem_id[7];
    char root_signature[5];
    uint32_t table_count;
    struct acpi_table_ref tables[ACPI_MAX_TABLES];
    bool have_madt;
    int madt_status;
    struct acpi_madt_info madt;
    int last_status;
    char last_error[48];
};

enum {
    ACPI_OK = 0,
    ACPI_EINVAL = -1,
    ACPI_ENOTFOUND = -2,
    ACPI_EBADCHECKSUM = -3,
    ACPI_ETRUNCATED = -4,
    ACPI_EBADSIGNATURE = -5,
    ACPI_ENOTREADY = -6,
    ACPI_EFULL = -7,
};

/* Validate an RSDP and return the root table address. */
int acpi_validate_rsdp(const void *data, uint32_t available, uint8_t *revision,
                       uint64_t *root_address, bool *xsdt);

/* Validate a standard ACPI table.  `signature` may be NULL to skip the name
 * check.  `length` receives the declared table length. */
int acpi_validate_table(const void *data, uint32_t available,
                        const char signature[4], uint32_t *length);

/* Validate and walk the MADT entries. */
int acpi_parse_madt(const void *data, uint32_t available,
                    struct acpi_madt_info *out);

/* Read-only discovery, called once after paging is ready. */
int acpi_init(void);
bool acpi_ready(void);
const struct acpi_info *acpi_info(void);
int acpi_last_status(void);
const char *acpi_status_string(int status);

#endif
