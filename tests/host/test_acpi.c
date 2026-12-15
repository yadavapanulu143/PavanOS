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

int main(void)
{
    test_rsdp();
    test_tables();
    test_madt();
    test_roots();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
