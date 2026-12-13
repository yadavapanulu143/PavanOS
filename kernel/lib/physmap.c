#include <physmap.h>

#include <stddef.h>

static bool bit_get(const struct physmap *map, uint64_t page)
{
    return (map->bits[page >> 3] & (uint8_t)(1u << (page & 7))) != 0;
}

static void bit_set(struct physmap *map, uint64_t page)
{
    map->bits[page >> 3] |= (uint8_t)(1u << (page & 7));
}

static void bit_clear(struct physmap *map, uint64_t page)
{
    map->bits[page >> 3] &= (uint8_t)~(1u << (page & 7));
}

static bool power_of_two(uint64_t value)
{
    return value != 0 && (value & (value - 1)) == 0;
}

static uint64_t align_up(uint64_t value, uint64_t align)
{
    return (value + align - 1) & ~(align - 1);
}

void physmap_init(struct physmap *map, uint8_t *bits, uint64_t pages)
{
    if (map == NULL)
        return;

    map->bits = bits;
    map->pages = pages;
    map->used = 0;
    map->alloc_calls = 0;
    map->free_calls = 0;
    map->failed_allocs = 0;
    map->double_frees = 0;

    uint64_t bytes = (pages + 7) / 8;

    if (bits != NULL) {
        for (uint64_t i = 0; i < bytes; i++)
            bits[i] = 0;
    }
}

static int mark_range(struct physmap *map, uint64_t first, uint64_t count,
                      bool used)
{
    if (map == NULL || map->bits == NULL)
        return PHYSMAP_EINVAL;

    if (count == 0 || first >= map->pages || count > map->pages - first)
        return PHYSMAP_EINVAL;

    for (uint64_t page = first; page < first + count; page++) {
        bool current = bit_get(map, page);

        if (current == used)
            continue;

        if (used) {
            bit_set(map, page);
            map->used++;
        } else {
            bit_clear(map, page);
            map->used--;
        }
    }

    return PHYSMAP_OK;
}

int physmap_reserve(struct physmap *map, uint64_t first, uint64_t count)
{
    return mark_range(map, first, count, true);
}

int physmap_release(struct physmap *map, uint64_t first, uint64_t count)
{
    return mark_range(map, first, count, false);
}

uint64_t physmap_count_run_from(const struct physmap *map, uint64_t page)
{
    uint64_t run = 0;

    if (map == NULL || map->bits == NULL)
        return 0;

    while (page + run < map->pages && !bit_get(map, page + run))
        run++;

    return run;
}

static int alloc_run(struct physmap *map, uint64_t count, uint64_t align,
                     uint64_t limit, uint64_t *first_page)
{
    if (map == NULL || map->bits == NULL || first_page == NULL)
        return PHYSMAP_EINVAL;

    if (count == 0 || count > map->pages)
        return PHYSMAP_EINVAL;

    if (!power_of_two(align))
        return PHYSMAP_EINVAL;

    if (limit > map->pages)
        limit = map->pages;

    if (count > limit)
        goto no_space;

    for (uint64_t page = 0; page + count <= limit; ) {
        uint64_t run = physmap_count_run_from(map, page);

        if (run >= count) {
            uint64_t candidate = align_up(page, align);

            if (candidate + count <= page + run && candidate + count <= limit) {
                for (uint64_t i = 0; i < count; i++)
                    bit_set(map, candidate + i);

                map->used += count;
                map->alloc_calls++;
                *first_page = candidate;
                return PHYSMAP_OK;
            }
        }

        page += run + 1;
    }

no_space:
    map->failed_allocs++;
    return PHYSMAP_ENOMEM;
}

int physmap_alloc(struct physmap *map, uint64_t count, uint64_t *first_page)
{
    return alloc_run(map, count, 1, map != NULL ? map->pages : 0, first_page);
}

int physmap_alloc_aligned(struct physmap *map, uint64_t count, uint64_t align,
                          uint64_t *first_page)
{
    return alloc_run(map, count, align, map != NULL ? map->pages : 0, first_page);
}

int physmap_alloc_below(struct physmap *map, uint64_t count, uint64_t limit,
                        uint64_t *first_page)
{
    return alloc_run(map, count, 1, limit, first_page);
}

int physmap_free(struct physmap *map, uint64_t first, uint64_t count)
{
    if (map == NULL || map->bits == NULL)
        return PHYSMAP_EINVAL;

    if (count == 0 || first >= map->pages || count > map->pages - first)
        return PHYSMAP_EINVAL;

    for (uint64_t page = first; page < first + count; page++) {
        if (!bit_get(map, page)) {
            map->double_frees++;
            return PHYSMAP_EBUSY;
        }
    }

    for (uint64_t page = first; page < first + count; page++)
        bit_clear(map, page);

    map->used -= count;
    map->free_calls++;
    return PHYSMAP_OK;
}

bool physmap_is_used(const struct physmap *map, uint64_t page)
{
    if (map == NULL || map->bits == NULL || page >= map->pages)
        return true;

    return bit_get(map, page);
}

uint64_t physmap_free_pages(const struct physmap *map)
{
    if (map == NULL)
        return 0;

    return map->pages - map->used;
}

uint64_t physmap_largest_run(const struct physmap *map)
{
    uint64_t best = 0;
    uint64_t page = 0;

    if (map == NULL || map->bits == NULL)
        return 0;

    while (page < map->pages) {
        uint64_t run = physmap_count_run_from(map, page);

        if (run > best)
            best = run;

        if (run == 0)
            page++;
        else
            page += run;
    }

    return best;
}

const char *physmap_status_string(int status)
{
    switch (status) {
    case PHYSMAP_OK:
        return "ok";
    case PHYSMAP_ENOMEM:
        return "out of physical pages";
    case PHYSMAP_EINVAL:
        return "invalid request";
    case PHYSMAP_EBUSY:
        return "page already free";
    default:
        return "unknown error";
    }
}
