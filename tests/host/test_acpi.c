/* Host tests for ACPI RSDP/table validation and MADT parsing. */

#include <acpi.h>

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

static void fix_checksum(void *data, uint32_t length, uint32_t offset)
{
    uint8_t *bytes = data;
    uint8_t sum = 0;

    bytes[offset] = 0;
    for (uint32_t i = 0; i < length; i++)
        sum = (uint8_t)(sum + bytes[i]);
    bytes[offset] = (uint8_t)(0u - sum);
}

static void make_table_header(void *data, const char signature[4],
                              uint32_t length)
{
    struct acpi_table_header *header = data;

    memset(header, 0, sizeof(*header));
    memcpy(header->signature, signature, 4);
    header->length = length;
    header->revision = 2;
}

static uint32_t make_madt(uint8_t *data)
{
    make_table_header(data, "APIC", 90);
    uint32_t offset = ACPI_MADT_HEADER_BYTES;

    /* Processor Local APIC, enabled. */
    data[offset + 0] = 0;
    data[offset + 1] = 8;
    data[offset + 4] = 1;
    offset += 8;

    /* I/O APIC. */
    data[offset + 0] = 1;
    data[offset + 1] = 12;
    offset += 12;

    /* Interrupt Source Override. */
    data[offset + 0] = 2;
    data[offset + 1] = 10;
    offset += 10;

    /* Processor Local x2APIC, enabled. */
    data[offset + 0] = 9;
    data[offset + 1] = 16;
    data[offset + 8] = 1;
    offset += 16;

    fix_checksum(data, 90, 9);
    return 90;
}

static uint32_t make_rsdt(uint8_t *data, uint32_t madt_address)
{
    make_table_header(data, "RSDT", 40);
    memcpy(data + ACPI_HEADER_BYTES, &madt_address, 4);
    fix_checksum(data, 40, 9);
    return 40;
}

static uint32_t make_xsdt(uint8_t *data, uint64_t madt_address)
{
    make_table_header(data, "XSDT", 44);
    memcpy(data + ACPI_HEADER_BYTES, &madt_address, 8);
    fix_checksum(data, 44, 9);
    return 44;
}

static uint32_t make_rsdp(uint8_t *data, uint32_t root, uint64_t xroot,
                          uint8_t revision)
{
    memset(data, 0, 36);
    memcpy(data, "RSD PTR ", 8);
    memcpy(data + 9, "PAVAN ", 6);
    data[15] = revision;
    memcpy(data + 16, &root, 4);
    uint32_t length = 36;

    memcpy(data + 20, &length, 4);
    memcpy(data + 24, &xroot, 8);
    fix_checksum(data, 20, 8);
    fix_checksum(data, 36, 32);
    return 36;
}

static void test_rsdp(void)
{
    uint8_t rsdp[36];
    uint8_t revision = 0;
    uint64_t root = 0;
    bool xsdt = false;

    make_rsdp(rsdp, 0x1234, 0, 0);
    CHECK(acpi_validate_rsdp(rsdp, sizeof(rsdp), &revision, &root, &xsdt) ==
          ACPI_OK);
    CHECK(revision == 0 && root == 0x1234 && !xsdt);

    make_rsdp(rsdp, 0, 0x123456789ull, 2);
    CHECK(acpi_validate_rsdp(rsdp, sizeof(rsdp), &revision, &root, &xsdt) ==
          ACPI_OK);
    CHECK(revision == 2 && root == 0x123456789ull && xsdt);

    CHECK(acpi_validate_rsdp(NULL, 36, NULL, NULL, NULL) == ACPI_ETRUNCATED);
    CHECK(acpi_validate_rsdp(rsdp, 19, NULL, NULL, NULL) == ACPI_ETRUNCATED);
    CHECK(acpi_validate_rsdp(rsdp, 20, NULL, NULL, NULL) == ACPI_ETRUNCATED);

    make_rsdp(rsdp, 0x1234, 0, 0);
    rsdp[0] = 'X';
    CHECK(acpi_validate_rsdp(rsdp, sizeof(rsdp), NULL, NULL, NULL) ==
          ACPI_EBADSIGNATURE);

    make_rsdp(rsdp, 0x1234, 0, 0);
    rsdp[8] ^= 0x01;
    CHECK(acpi_validate_rsdp(rsdp, sizeof(rsdp), NULL, NULL, NULL) ==
          ACPI_EBADCHECKSUM);

    make_rsdp(rsdp, 0, 0, 0);
    CHECK(acpi_validate_rsdp(rsdp, sizeof(rsdp), NULL, NULL, NULL) ==
          ACPI_EINVAL);

    make_rsdp(rsdp, 0, 0x1000, 2);
    rsdp[32] ^= 0x01;
    CHECK(acpi_validate_rsdp(rsdp, sizeof(rsdp), NULL, NULL, NULL) ==
          ACPI_EBADCHECKSUM);
}

static void test_tables(void)
{
    uint8_t madt[128];
    uint32_t length = make_madt(madt);

    CHECK(acpi_validate_table(madt, sizeof(madt), "APIC", &length) == ACPI_OK);
    CHECK(length == 90);

    CHECK(acpi_validate_table(NULL, 36, NULL, NULL) == ACPI_ETRUNCATED);
    CHECK(acpi_validate_table(madt, 35, NULL, NULL) == ACPI_ETRUNCATED);
    CHECK(acpi_validate_table(madt, sizeof(madt), "FACP", NULL) ==
          ACPI_EBADSIGNATURE);

    make_madt(madt);
    madt[9] ^= 0x01;
    CHECK(acpi_validate_table(madt, sizeof(madt), NULL, NULL) ==
          ACPI_EBADCHECKSUM);

    make_madt(madt);
    madt[4] = 0xFF;
    madt[5] = 0xFF;
    madt[6] = 0x00;
    madt[7] = 0x00;
    fix_checksum(madt, 90, 9);
    CHECK(acpi_validate_table(madt, sizeof(madt), NULL, NULL) ==
          ACPI_ETRUNCATED);

    CHECK(acpi_parse_madt(NULL, 0, NULL) == ACPI_EINVAL);
    CHECK(acpi_parse_madt(madt, sizeof(madt), NULL) == ACPI_EINVAL);
}

static void test_madt(void)
{
    uint8_t madt[128];
    struct acpi_madt_info info;

    make_madt(madt);
    CHECK(acpi_parse_madt(madt, sizeof(madt), &info) == ACPI_OK);
    CHECK(info.local_apics == 1);
    CHECK(info.enabled_local_apics == 2);
    CHECK(info.io_apics == 1);
    CHECK(info.interrupt_overrides == 1);
    CHECK(info.x2apics == 1);

    make_madt(madt);
    madt[ACPI_MADT_HEADER_BYTES + 1] = 1;   /* entry shorter than its type */
    fix_checksum(madt, 90, 9);
    CHECK(acpi_parse_madt(madt, sizeof(madt), &info) == ACPI_ETRUNCATED);

    make_madt(madt);
    madt[ACPI_MADT_HEADER_BYTES + 1] = 0;
    fix_checksum(madt, 90, 9);
    CHECK(acpi_parse_madt(madt, sizeof(madt), &info) == ACPI_ETRUNCATED);

    make_madt(madt);
    madt[ACPI_MADT_HEADER_BYTES + 1] = 9;   /* runs past the table length */
    fix_checksum(madt, 90, 9);
    CHECK(acpi_parse_madt(madt, sizeof(madt), &info) == ACPI_ETRUNCATED);
}

static void test_roots(void)
{
    uint8_t madt[128];
    uint8_t root[64];
    uint32_t madt_length = make_madt(madt);
    uint32_t root_length;

    (void)madt_length;
    root_length = make_rsdt(root, 0x1000);
    CHECK(acpi_validate_table(root, sizeof(root), "RSDT", &root_length) ==
          ACPI_OK);
    CHECK(root_length == 40);

    root_length = make_xsdt(root, 0x100000000ull);
    CHECK(acpi_validate_table(root, sizeof(root), "XSDT", &root_length) ==
          ACPI_OK);
    CHECK(root_length == 44);

    CHECK(strcmp(acpi_status_string(ACPI_OK), "ok") == 0);
    CHECK(strcmp(acpi_status_string(ACPI_EBADCHECKSUM), "bad checksum") == 0);
    CHECK(strcmp(acpi_status_string(ACPI_ENOTFOUND), "RSDP not found") == 0);
    CHECK(strcmp(acpi_status_string(1234), "unknown error") == 0);
}

/* FADT with a PM1a/PM1b control block and an optional reset register. */
static uint32_t make_fadt(uint8_t *data, uint32_t length, uint16_t pm1a_cnt,
                          uint16_t pm1b_cnt, uint8_t reset_space,
                          uint8_t reset_access, uint64_t reset_address,
                          uint8_t reset_value)
{
    uint32_t smi = 0xB2;
    uint32_t pm1a_event = 0x400;
    uint32_t pm1b_event = 0;
    uint32_t pm_timer = 0x408;
    uint32_t dsdt = 0x2000;
    uint32_t flags = reset_space != 0xFFu ? ACPI_FADT_FLAG_RESET_REG_SUP : 0;

    memset(data, 0, length);
    make_table_header(data, "FACP", length);
    data[8] = 6;
    memcpy(data + 10, "PAVAN ", 6);
    memcpy(data + 16, "PAVANFAD", 8);

    data[46] = 0x09;
    data[47] = 0x00;
    memcpy(data + 48, &smi, 4);
    data[52] = 0xA0;

    memcpy(data + 56, &pm1a_event, 4);
    memcpy(data + 60, &pm1b_event, 4);
    memcpy(data + 64, &pm1a_cnt, 2);
    memcpy(data + 68, &pm1b_cnt, 2);
    memcpy(data + 76, &pm_timer, 4);
    memcpy(data + 40, &dsdt, 4);

    memcpy(data + ACPI_FADT_FLAGS_OFFSET, &flags, 4);

    if (flags != 0) {
        uint8_t *gas = data + ACPI_FADT_RESET_REG_OFFSET;

        gas[0] = reset_space;
        gas[1] = 8;
        gas[2] = 0;
        gas[3] = reset_access;
        memcpy(gas + 4, &reset_address, 8);
        data[ACPI_FADT_RESET_VALUE_OFFSET] = reset_value;
    }

    fix_checksum(data, length, 9);
    return length;
}

static void test_fadt(void)
{
    uint8_t fadt[256];
    struct acpi_fadt_info info;

    /* ACPI 6.x layout, not the pre-6.0 one that omitted the reserved byte. */
    CHECK(ACPI_FADT_FLAGS_OFFSET == 112u);
    CHECK(ACPI_FADT_RESET_REG_OFFSET == 116u);
    CHECK(ACPI_FADT_RESET_REG_BYTES == 12u);
    CHECK(ACPI_FADT_RESET_VALUE_OFFSET == 128u);
    CHECK(ACPI_FADT_MIN_BYTES == 116u);
    CHECK(ACPI_FADT_RESET_MIN_BYTES == 129u);

    make_fadt(fadt, 244, 0x1800, 0x1804, ACPI_GAS_IO, 1, 0xCF9, 0x06);

    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(info.valid);
    CHECK(info.revision == 6);
    CHECK(info.length == 244);
    CHECK(info.pm1a_control == 0x1800);
    CHECK(info.pm1b_control == 0x1804);
    CHECK(info.sci_int == 9);
    CHECK(info.smi_command == 0xB2);
    CHECK(info.acpi_enable == 0xA0);
    CHECK(info.dsdt == 0x2000);
    CHECK(info.have_reset && info.reset_supported);
    CHECK(info.reset.space == ACPI_GAS_IO);
    CHECK(info.reset.access_size == 1);
    CHECK(info.reset.address == 0xCF9);
    CHECK(info.reset_value == 0x06);
    CHECK(acpi_can_power_off(&info));
    CHECK(acpi_can_reset(&info));

    /* No reset register: PM1 still supports a power-off, reset does not. */
    make_fadt(fadt, 244, 0x1800, 0, 0xFF, 0, 0, 0);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(!info.have_reset && !info.reset_supported);
    CHECK(acpi_can_power_off(&info));
    CHECK(!acpi_can_reset(&info));

    /* A reset register in PCI configuration space is not driven. */
    make_fadt(fadt, 244, 0x1800, 0, ACPI_GAS_PCI, 4, 0x1000, 0x06);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(info.have_reset);
    CHECK(!info.reset_supported);
    CHECK(!acpi_can_reset(&info));

    /* A zero reset value cannot reset anything. */
    make_fadt(fadt, 244, 0x1800, 0, ACPI_GAS_IO, 1, 0xCF9, 0);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(!info.have_reset);

    /* No PM1a control block: no power-off, even with a reset register. */
    make_fadt(fadt, 244, 0, 0, ACPI_GAS_IO, 1, 0xCF9, 0x06);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(!acpi_can_power_off(&info));

    /* A table shorter than the flags field is truncated. */
    make_fadt(fadt, 115, 0x1800, 0, 0xFF, 0, 0, 0);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_ETRUNCATED);
    CHECK(!info.valid);

    /* An ACPI 1.0 table (116 bytes) is valid and has no reset register. */
    make_fadt(fadt, 116, 0x1800, 0, 0xFF, 0, 0, 0);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(info.valid && acpi_can_power_off(&info));
    CHECK(!info.have_reset && !acpi_can_reset(&info));

    /* A reset flag without room for the reset value falls back safely. */
    make_fadt(fadt, 128, 0x1800, 0, ACPI_GAS_IO, 1, 0xCF9, 0x06);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_OK);
    CHECK(!info.have_reset);

    make_fadt(fadt, 244, 0x1800, 0, ACPI_GAS_IO, 1, 0xCF9, 0x06);
    fadt[9] ^= 0x01;
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_EBADCHECKSUM);
    CHECK(!info.valid);

    make_fadt(fadt, 244, 0x1800, 0, ACPI_GAS_IO, 1, 0xCF9, 0x06);
    memcpy(fadt, "XXXX", 4);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), &info) == ACPI_EBADSIGNATURE);

    CHECK(acpi_parse_fadt(NULL, 0, &info) == ACPI_ETRUNCATED);
    CHECK(acpi_parse_fadt(fadt, sizeof(fadt), NULL) == ACPI_EINVAL);
    CHECK(!acpi_can_power_off(NULL));
    CHECK(!acpi_can_reset(NULL));
}

int main(void)
{
    test_rsdp();
    test_tables();
    test_madt();
    test_roots();
    test_fadt();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
