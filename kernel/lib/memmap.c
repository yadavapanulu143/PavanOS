#include <memmap.h>

#include <stddef.h>

#define MMAP_ENTRY_MIN 20u      /* addr + len + type */

void memmap_reset(struct memmap *map)
{
    map->count = 0;
    map->ignored = 0;
    map->truncated = false;
    map->used_mmap = false;
    map->bad_entries = false;
    map->usable_bytes = 0;
    map->reserved_bytes = 0;
}

void memmap_add(struct memmap *map, uint64_t base, uint64_t length,
                uint32_t type)
{
    if (length == 0)
        return;

    if (base >= MEMMAP_MAX_PHYS) {
        map->ignored++;
        return;
    }

    if (length > MEMMAP_MAX_PHYS - base)
        length = MEMMAP_MAX_PHYS - base;

    if (map->count >= MEMMAP_MAX_REGIONS) {
        map->truncated = true;
        return;
    }

    struct memory_region *region = &map->regions[map->count++];
    region->base = base;
    region->length = length;
    region->type = type;
}

static void sort_regions(struct memmap *map)
{
    for (uint32_t i = 1; i < map->count; i++) {
        struct memory_region key = map->regions[i];
        uint32_t j = i;

        while (j > 0 && (map->regions[j - 1].base > key.base ||
                         (map->regions[j - 1].base == key.base &&
                          map->regions[j - 1].type > key.type))) {
            map->regions[j] = map->regions[j - 1];
            j--;
        }

        map->regions[j] = key;
    }
}

static void merge_regions(struct memmap *map)
{
    uint32_t out = 0;

    for (uint32_t i = 0; i < map->count; i++) {
        struct memory_region *cur = &map->regions[i];

        if (out > 0) {
            struct memory_region *prev = &map->regions[out - 1];
            uint64_t prev_end = prev->base + prev->length;

            if (prev->type == cur->type && cur->base <= prev_end) {
                uint64_t end = cur->base + cur->length;

                if (end > prev_end)
                    prev->length = end - prev->base;
                continue;
            }
        }

        map->regions[out++] = *cur;
    }

    map->count = out;
}

static void accumulate(struct memmap *map)
{
    map->usable_bytes = 0;
    map->reserved_bytes = 0;

    for (uint32_t i = 0; i < map->count; i++) {
        if (map->regions[i].type == MULTIBOOT_MEMORY_AVAILABLE)
            map->usable_bytes += map->regions[i].length;
        else
            map->reserved_bytes += map->regions[i].length;
    }
}

static int parse_mmap(const struct multiboot_info *info, const void *data,
                      struct memmap *map)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t length = info->mmap_length;
    uint32_t offset = 0;

    while (offset + 4 <= length) {
        const struct multiboot_mmap_entry *entry =
            (const struct multiboot_mmap_entry *)(const void *)(bytes + offset);
        uint32_t stride = entry->size + 4u;

        if (entry->size < MMAP_ENTRY_MIN) {
            map->bad_entries = true;
            break;
        }

        if (stride > length - offset) {
            map->bad_entries = true;
            break;
        }

        memmap_add(map, entry->addr, entry->len, entry->type);
        offset += stride;
    }

    return map->count > 0 ? MEMMAP_OK : MEMMAP_EBADMAP;
}

static int parse_lower_upper(const struct multiboot_info *info, struct memmap *map)
{
    memmap_add(map, 0, (uint64_t)info->mem_lower * 1024u,
               MULTIBOOT_MEMORY_AVAILABLE);

    if (info->mem_upper != 0)
        memmap_add(map, 0x100000ull, (uint64_t)info->mem_upper * 1024u,
                   MULTIBOOT_MEMORY_AVAILABLE);

    return map->count > 0 ? MEMMAP_OK : MEMMAP_ENODATA;
}

int memmap_finalise(struct memmap *map)
{
    if (map == NULL || map->count == 0)
        return MEMMAP_EBADMAP;

    sort_regions(map);
    merge_regions(map);
    accumulate(map);
    return MEMMAP_OK;
}

int memmap_parse(const struct multiboot_info *info, const void *mmap_data,
                 struct memmap *out)
{
    if (info == NULL || out == NULL)
        return MEMMAP_EINVAL;

    memmap_reset(out);

    int rc = MEMMAP_ENODATA;

    if ((info->flags & MULTIBOOT_INFO_MEM_MAP) != 0 && mmap_data != NULL &&
        info->mmap_length >= 4) {
        out->used_mmap = true;
        rc = parse_mmap(info, mmap_data, out);
    }

    if (rc != MEMMAP_OK && (info->flags & MULTIBOOT_INFO_MEMORY) != 0) {
        out->used_mmap = false;
        out->count = 0;
        rc = parse_lower_upper(info, out);
    }

    if (rc != MEMMAP_OK)
        return rc;

    return memmap_finalise(out);
}

const char *memmap_type_name(uint32_t type)
{
    switch (type) {
    case MULTIBOOT_MEMORY_AVAILABLE:
        return "available";
    case MULTIBOOT_MEMORY_RESERVED:
        return "reserved";
    case MULTIBOOT_MEMORY_ACPI:
        return "ACPI reclaim";
    case MULTIBOOT_MEMORY_NVS:
        return "ACPI NVS";
    case MULTIBOOT_MEMORY_BAD:
        return "bad";
    default:
        return "unknown";
    }
}
