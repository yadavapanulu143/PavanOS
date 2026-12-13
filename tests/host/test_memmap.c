/* Host tests for the Multiboot memory map parser (kernel/lib/memmap.c). */

#include <memmap.h>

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

#define ENTRY_BYTES (sizeof(struct multiboot_mmap_entry))

static unsigned char buffer[1024];
static uint32_t used;

static void reset(void)
{
    memset(buffer, 0, sizeof(buffer));
    used = 0;
}

/* Append one entry; `extra` adds padding bytes like some loaders do. */
static void add_entry(uint64_t base, uint64_t length, uint32_t type,
                      uint32_t extra)
{
    struct multiboot_mmap_entry *entry =
        (struct multiboot_mmap_entry *)(void *)(buffer + used);

    entry->size = 20 + extra;
    entry->addr = base;
    entry->len = length;
    entry->type = type;
    used += (uint32_t)ENTRY_BYTES + extra;
}

static struct multiboot_info info_with_map(void)
{
    struct multiboot_info info;

    memset(&info, 0, sizeof(info));
    info.flags = MULTIBOOT_INFO_MEM_MAP | MULTIBOOT_INFO_MEMORY;
    info.mmap_length = used;
    info.mmap_addr = 0x10000;
    info.mem_lower = 639;
    info.mem_upper = 130048;
    return info;
}

int main(void)
{
    struct memmap map;

    /* NULL arguments. */
    CHECK(memmap_parse(NULL, NULL, &map) == MEMMAP_EINVAL);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, NULL) == MEMMAP_EINVAL);
    }

    /* A typical QEMU map, deliberately unsorted. */
    reset();
    add_entry(0x100000, 0x0FF00000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x000000, 0x09FC00, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x09FC00, 0x400, MULTIBOOT_MEMORY_RESERVED, 0);
    add_entry(0x0F0000, 0x10000, MULTIBOOT_MEMORY_RESERVED, 0);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.count == 4);
        CHECK(map.used_mmap);
        CHECK(!map.truncated);
        CHECK(!map.bad_entries);
        CHECK(map.regions[0].base == 0x0);
        CHECK(map.regions[0].length == 0x09FC00);
        CHECK(map.regions[1].base == 0x09FC00);
        CHECK(map.regions[1].type == MULTIBOOT_MEMORY_RESERVED);
        CHECK(map.regions[2].base == 0x0F0000);
        CHECK(map.regions[3].base == 0x100000);
        CHECK(map.usable_bytes == 0x09FC00ull + 0x0FF00000ull);
        CHECK(map.reserved_bytes == 0x400ull + 0x10000ull);
    }

    /* Adjacent entries of the same type must merge. */
    reset();
    add_entry(0x100000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x101000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x102000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.count == 1);
        CHECK(map.regions[0].base == 0x100000);
        CHECK(map.regions[0].length == 0x3000);
        CHECK(map.usable_bytes == 0x3000);
    }

    /* Overlapping entries of the same type merge without double counting. */
    reset();
    add_entry(0x100000, 0x4000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x102000, 0x4000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.count == 1);
        CHECK(map.regions[0].length == 0x6000);
        CHECK(map.usable_bytes == 0x6000);
    }

    /* A reserved hole inside a usable region is kept as an overlapping
     * region; the physical allocator reserves non-usable regions after it
     * releases the usable ones, so the hole survives. */
    reset();
    add_entry(0x100000, 0x10000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x104000, 0x1000, MULTIBOOT_MEMORY_RESERVED, 0);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.count == 2);
        CHECK(map.regions[0].type == MULTIBOOT_MEMORY_AVAILABLE);
        CHECK(map.regions[0].base == 0x100000);
        CHECK(map.regions[1].type == MULTIBOOT_MEMORY_RESERVED);
        CHECK(map.regions[1].base == 0x104000);
        CHECK(map.usable_bytes == 0x10000);
    }

    /* Entries with trailing padding (size 24) are still walked correctly. */
    reset();
    add_entry(0x100000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 4);
    add_entry(0x200000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 4);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.count == 2);
        CHECK(map.regions[1].base == 0x200000);
    }

    /* Zero length entries are ignored. */
    reset();
    add_entry(0x100000, 0, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x200000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.count == 1);
        CHECK(map.regions[0].base == 0x200000);
    }

    /* Memory above 4 GiB is dropped and counted. */
    reset();
    add_entry(0x100000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x100000000ull, 0x100000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x0FFFFFF00ull, 0x200, MULTIBOOT_MEMORY_AVAILABLE, 0);
    {
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.ignored == 1);
        CHECK(map.count == 2);
        CHECK(map.regions[1].base == 0x0FFFFFF00ull);
        CHECK(map.regions[1].length == 0x100);      /* clamped at 4 GiB */
    }

    /* A truncated last entry is detected, the good ones are kept. */
    reset();
    add_entry(0x100000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    add_entry(0x200000, 0x1000, MULTIBOOT_MEMORY_AVAILABLE, 0);
    {
        struct multiboot_info info = info_with_map();
        info.mmap_length = used - 8;                /* cut the last entry */
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.bad_entries);
        CHECK(map.used_mmap);
        CHECK(map.count == 1);
        CHECK(map.regions[0].base == 0x100000);
    }

    /* An impossible entry size stops parsing. */
    reset();
    {
        struct multiboot_mmap_entry *entry =
            (struct multiboot_mmap_entry *)(void *)buffer;
        entry->size = 4;
        entry->addr = 0x100000;
        entry->len = 0x1000;
        entry->type = MULTIBOOT_MEMORY_AVAILABLE;
        used = ENTRY_BYTES;

        /* No usable entry: fall back to mem_lower/mem_upper, but keep the
         * corruption flag so diagnostics can report it. */
        struct multiboot_info info = info_with_map();
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_OK);
        CHECK(map.bad_entries);
        CHECK(!map.used_mmap);
        CHECK(map.count == 2);
    }

    /* Without the memory flags a corrupt map is fatal. */
    reset();
    {
        struct multiboot_mmap_entry *entry =
            (struct multiboot_mmap_entry *)(void *)buffer;
        entry->size = 4;
        entry->addr = 0x100000;
        entry->len = 0x1000;
        entry->type = MULTIBOOT_MEMORY_AVAILABLE;
        used = ENTRY_BYTES;

        struct multiboot_info info = info_with_map();
        info.flags = MULTIBOOT_INFO_MEM_MAP;
        CHECK(memmap_parse(&info, buffer, &map) == MEMMAP_EBADMAP);
    }

    /* No memory map: fall back to mem_lower / mem_upper. */
    {
        struct multiboot_info info;

        memset(&info, 0, sizeof(info));
        info.flags = MULTIBOOT_INFO_MEMORY;
        info.mem_lower = 640;
        info.mem_upper = 261120;                    /* 255 MiB above 1 MiB */

        CHECK(memmap_parse(&info, NULL, &map) == MEMMAP_OK);
        CHECK(!map.used_mmap);
        CHECK(map.count == 2);
        CHECK(map.regions[0].base == 0);
        CHECK(map.regions[0].length == 640 * 1024);
        CHECK(map.regions[1].base == 0x100000);
        CHECK(map.regions[1].length == 261120ull * 1024);
        CHECK(map.usable_bytes == 640 * 1024ull + 261120ull * 1024);
    }

    /* mem_upper of zero still yields the low memory region. */
    {
        struct multiboot_info info;

        memset(&info, 0, sizeof(info));
        info.flags = MULTIBOOT_INFO_MEMORY;
        info.mem_lower = 639;
        info.mem_upper = 0;

        CHECK(memmap_parse(&info, NULL, &map) == MEMMAP_OK);
        CHECK(map.count == 1);
        CHECK(map.regions[0].length == 639 * 1024);
    }

    /* Nothing usable at all. */
    {
        struct multiboot_info info;

        memset(&info, 0, sizeof(info));
        CHECK(memmap_parse(&info, NULL, &map) == MEMMAP_ENODATA);
    }

    /* Region type names. */
    CHECK(strcmp(memmap_type_name(MULTIBOOT_MEMORY_AVAILABLE), "available") == 0);
    CHECK(strcmp(memmap_type_name(MULTIBOOT_MEMORY_RESERVED), "reserved") == 0);
    CHECK(strcmp(memmap_type_name(MULTIBOOT_MEMORY_ACPI), "ACPI reclaim") == 0);
    CHECK(strcmp(memmap_type_name(MULTIBOOT_MEMORY_NVS), "ACPI NVS") == 0);
    CHECK(strcmp(memmap_type_name(MULTIBOOT_MEMORY_BAD), "bad") == 0);
    CHECK(strcmp(memmap_type_name(99), "unknown") == 0);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
