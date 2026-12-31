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

/* Generic address structure (ACPI 2.0+), used by the FADT reset register. */
struct acpi_gas {
    uint8_t space;      /* 0 = system memory, 1 = system I/O, 2 = PCI config */
    uint8_t bit_width;
    uint8_t bit_offset;
    uint8_t access_size; /* 1, 2, 3 (word), 4 (dword), 0 = undefined        */
    uint64_t address;
} __attribute__((packed));

#define ACPI_GAS_MEMORY 0u
#define ACPI_GAS_IO     1u
#define ACPI_GAS_PCI    2u

/* FADT fields PavanOS consumes.  Offsets are the ACPI 6.x layout: Flags at
 * 112 (after the one reserved byte at 111), RESET_REG at 116 and RESET_VALUE
 * at 128, so a table shorter than 129 bytes has no reset register even when
 * the capability flag is set.  Every field is checked against the declared
 * table length before it is read. */
#define ACPI_FADT_FLAGS_OFFSET        112u
#define ACPI_FADT_RESET_REG_OFFSET    116u
#define ACPI_FADT_RESET_REG_BYTES     12u
#define ACPI_FADT_MIN_BYTES           116u
#define ACPI_FADT_RESET_VALUE_OFFSET  128u
#define ACPI_FADT_RESET_MIN_BYTES     129u
#define ACPI_FADT_FLAG_RESET_REG_SUP  0x00000400u
#define ACPI_FADT_FLAG_SLEEP_BUTTON   0x00002000u

struct acpi_fadt_info {
    bool valid;
    uint8_t revision;
    uint32_t length;
    uint32_t flags;
    uint16_t sci_int;
    uint32_t smi_command;
    uint8_t acpi_enable;
    uint32_t pm1a_event;
    uint32_t pm1b_event;
    uint32_t pm1a_control;
    uint32_t pm1b_control;
    uint32_t pm_timer;
    uint64_t dsdt;
    bool have_reset;
    struct acpi_gas reset;
    uint8_t reset_value;
    bool reset_supported;   /* a space/access combination we can drive */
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
    bool have_fadt;
    int fadt_status;
    struct acpi_fadt_info fadt;
    bool rsdp_copy;         /* the RSDP came from the loader as a copy */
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

/*
 * Validate the FADT and extract the power-management fields.  Only fields
 * that fit inside the declared table length are read; `out` is zeroed first,
 * so an unusable table leaves `valid` false rather than stale data.
 */
int acpi_parse_fadt(const void *data, uint32_t available,
                    struct acpi_fadt_info *out);

/* True when the FADT gives a PM1 control block we can write an S5 request to. */
bool acpi_can_power_off(const struct acpi_fadt_info *fadt);

/* True when the FADT reset register is present and in a supported space. */
bool acpi_can_reset(const struct acpi_fadt_info *fadt);

/* Read-only discovery, called once after paging is ready. */
int acpi_init(void);
bool acpi_ready(void);
const struct acpi_info *acpi_info(void);
int acpi_last_status(void);
const char *acpi_status_string(int status);

#endif
