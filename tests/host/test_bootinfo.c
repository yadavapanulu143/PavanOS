/*
 * Host tests for the Multiboot 2 boot information parser, with emphasis on
 * the ACPI tags: tags 14/15 carry a copy of the RSDP, not a pointer to it.
 */

#include <bootinfo.h>
#include <mb2.h>

#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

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

/*
 * bootinfo_parse() takes the structure address as a 32-bit physical address,
 * so the test buffer must live below 4 GiB to survive the round trip.
 */
#define INFO_BYTES 1024u

static uint8_t *info;
static uint32_t offset;

static int map_info(void)
{
    void *map = mmap(NULL, INFO_BYTES, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);

    if (map == MAP_FAILED)
        return -1;

    info = map;
    return 0;
}

static uint32_t info_address(void)
{
    return (uint32_t)(uintptr_t)info;
}

static void begin_info(void)
{
    memset(info, 0, INFO_BYTES);
    offset = 8;
}

static uint32_t *tag_size_slot(void)
{
    return (uint32_t *)(info + offset + 4);
}

static void tag_begin(uint32_t type, uint32_t size)
{
    memcpy(info + offset, &type, 4);
    memcpy(info + offset + 4, &size, 4);
}

static void tag_end(void)
{
    offset = (offset + *tag_size_slot() + 7u) & ~7u;
}

static void add_basic_meminfo(void)
{
    uint32_t size = sizeof(struct mb2_tag_basic_meminfo);

    tag_begin(MB2_TAG_BASIC_MEMINFO, size);
    memcpy(info + offset + 8, &(uint32_t){ 640 }, 4);
    memcpy(info + offset + 12, &(uint32_t){ 64512 }, 4);
    tag_end();
}

static void add_acpi(uint32_t type, const void *payload, uint32_t bytes)
{
    uint32_t size = (uint32_t)sizeof(struct mb2_tag) + bytes;

    tag_begin(type, size);
    memcpy(info + offset + 8, payload, bytes);
    tag_end();
}

static void add_efi64(uint64_t pointer)
{
    uint32_t size = sizeof(struct mb2_tag_efi64);

    tag_begin(MB2_TAG_EFI64, size);
    memcpy(info + offset + 8, &pointer, 8);
    tag_end();
}

static void add_end(void)
{
    tag_begin(MB2_TAG_END, sizeof(struct mb2_tag));
    tag_end();

    uint32_t total = offset;

    memcpy(info, &total, 4);
}

static void make_rsdp(uint8_t *rsdp, uint8_t revision, uint32_t rsdt,
                      uint64_t xsdt)
{
    uint32_t length = 36;
    uint8_t sum = 0;

    memset(rsdp, 0, 36);
    memcpy(rsdp, "RSD PTR ", 8);
    memcpy(rsdp + 9, "PAVAN ", 6);
    rsdp[15] = revision;
    memcpy(rsdp + 16, &rsdt, 4);
    memcpy(rsdp + 20, &length, 4);
    memcpy(rsdp + 24, &xsdt, 8);

    rsdp[8] = 0;
    for (uint32_t i = 0; i < 20; i++)
        sum = (uint8_t)(sum + rsdp[i]);
    rsdp[8] = (uint8_t)(0u - sum);

    rsdp[32] = 0;
    sum = 0;
    for (uint32_t i = 0; i < 36; i++)
        sum = (uint8_t)(sum + rsdp[i]);
    rsdp[32] = (uint8_t)(0u - sum);
}

static void test_acpi_new_tag(void)
{
    uint8_t rsdp[36];
    struct boot_info parsed;

    make_rsdp(rsdp, 2, 0x1000, 0x200000000ull);

    begin_info();
    add_basic_meminfo();
    add_acpi(MB2_TAG_ACPI_NEW, rsdp, 36);
    add_end();

    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, info_address(),
                         &parsed) == 0);
    CHECK((parsed.flags & BOOT_FLAG_ACPI) != 0);
    CHECK(parsed.acpi_rsdp_bytes == 36);
    CHECK(memcmp(parsed.acpi_rsdp, rsdp, 36) == 0);
    CHECK(parsed.acpi_rsdp_phys == 0);

    /* The old tag carries the 20-byte ACPI 1.0 structure. */
    make_rsdp(rsdp, 0, 0x3000, 0);

    begin_info();
    add_basic_meminfo();
    add_acpi(MB2_TAG_ACPI_OLD, rsdp, 20);
    add_end();

    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, info_address(),
                         &parsed) == 0);
    CHECK(parsed.acpi_rsdp_bytes == 20);
    CHECK(memcmp(parsed.acpi_rsdp, rsdp, 20) == 0);
}

static void test_acpi_legacy_address(void)
{
    struct boot_info parsed;
    uint64_t address = 0x7FE1234ull;

    begin_info();
    add_basic_meminfo();
    add_acpi(MB2_TAG_ACPI_NEW, &address, 8);
    add_end();

    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, info_address(),
                         &parsed) == 0);
    CHECK(parsed.acpi_rsdp_phys == address);
    CHECK(parsed.acpi_rsdp_bytes == 0);
    CHECK((parsed.flags & BOOT_FLAG_ACPI) != 0);
}

static void test_acpi_bad_payload(void)
{
    struct boot_info parsed;
    uint8_t payload[12];

    memset(payload, 0xAA, sizeof(payload));

    begin_info();
    add_basic_meminfo();
    add_acpi(MB2_TAG_ACPI_NEW, payload, sizeof(payload));
    add_end();

    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, info_address(),
                         &parsed) == 0);
    CHECK(parsed.acpi_rsdp_bytes == 0);
    CHECK(parsed.acpi_rsdp_phys == 0);
    CHECK((parsed.flags & BOOT_FLAG_ACPI) == 0);
}

static void test_efi_tag(void)
{
    struct boot_info parsed;

    begin_info();
    add_basic_meminfo();
    add_efi64(0x80000000ull);
    add_end();

    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, info_address(),
                         &parsed) == 0);
    CHECK(parsed.efi_system_table == 0x80000000ull);
    CHECK(parsed.firmware == BOOT_FIRMWARE_UEFI);
}

static void test_truncated_tag(void)
{
    struct boot_info parsed;

    begin_info();
    add_basic_meminfo();
    tag_begin(MB2_TAG_ACPI_NEW, 4); /* smaller than the tag header */
    offset += 8;

    uint32_t total = offset;

    memcpy(info, &total, 4);

    /* The walk stops on the short tag instead of reading past the buffer. */
    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, info_address(),
                         &parsed) == 0);
    CHECK(parsed.acpi_rsdp_bytes == 0);
}

static void test_unknown_magic(void)
{
    struct boot_info parsed;

    begin_info();
    add_basic_meminfo();
    add_end();

    CHECK(bootinfo_parse(0xDEADBEEFu, info_address(), &parsed) != 0);
    CHECK(bootinfo_parse(MULTIBOOT2_BOOTLOADER_MAGIC, 0, &parsed) != 0);
}

int main(void)
{
    if (map_info() != 0) {
        printf("cannot map the boot info buffer below 4 GiB\n");
        return 1;
    }

    test_acpi_new_tag();
    test_acpi_legacy_address();
    test_acpi_bad_payload();
    test_efi_tag();
    test_truncated_tag();
    test_unknown_magic();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
