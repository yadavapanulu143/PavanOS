#include <vrange.h>

#include <stddef.h>

static bool power_of_two(uint64_t value)
{
    return value != 0 && (value & (value - 1)) == 0;
}

static bool align_up(uint64_t value, uint64_t align, uint64_t *out)
{
    if (value > UINT64_MAX - (align - 1))
        return false;

    *out = (value + align - 1) & ~(align - 1);
    return true;
}

void vrange_init(struct vrange *range, uint64_t base, uint64_t size)
{
    if (range == NULL)
        return;

    range->base = base;
    range->size = size;
    range->count = 0;
    range->alloc_calls = 0;
    range->free_calls = 0;
    range->failed_allocs = 0;

    if (size > 0) {
        range->free[0].base = base;
        range->free[0].size = size;
        range->count = 1;
    }
}

bool vrange_contains(const struct vrange *range, uint64_t base, uint64_t size)
{
    if (range == NULL || size == 0)
        return false;

    if (base < range->base)
        return false;

    uint64_t offset = base - range->base;

    return offset <= range->size && size <= range->size - offset;
}

int vrange_alloc(struct vrange *range, uint64_t size, uint64_t align,
                 uint64_t *out_base)
{
    if (range == NULL || out_base == NULL)
        return VRANGE_EINVAL;

    if (size == 0 || !power_of_two(align) || align == 0)
        return VRANGE_EINVAL;

    if ((range->base & (align - 1)) != 0 && align > 1)
        return VRANGE_EINVAL;

    for (uint32_t i = 0; i < range->count; i++) {
        struct vrange_slot *slot = &range->free[i];
        uint64_t candidate;

        if (!align_up(slot->base, align, &candidate))
            continue;

        if (candidate < slot->base)
            continue;

        uint64_t skip = candidate - slot->base;

        if (skip >= slot->size || slot->size - skip < size)
            continue;

        uint64_t leftover = slot->size - skip - size;

        if (skip > 0) {
            slot->size = skip;
            if (leftover > 0) {
                if (range->count >= VRANGE_MAX_FREE)
                    return VRANGE_EFULL;

                for (uint32_t j = range->count; j > i + 1; j--)
                    range->free[j] = range->free[j - 1];

                range->free[i + 1].base = candidate + size;
                range->free[i + 1].size = leftover;
                range->count++;
            }
        } else if (leftover > 0) {
            slot->base = candidate + size;
            slot->size = leftover;
        } else {
            for (uint32_t j = i; j + 1 < range->count; j++)
                range->free[j] = range->free[j + 1];
            range->count--;
        }

        range->alloc_calls++;
        *out_base = candidate;
        return VRANGE_OK;
    }

    range->failed_allocs++;
    return VRANGE_ENOMEM;
}

int vrange_free(struct vrange *range, uint64_t base, uint64_t size)
{
    if (range == NULL || size == 0)
        return VRANGE_EINVAL;

    if (!vrange_contains(range, base, size))
        return VRANGE_EINVAL;

    /* The range must not overlap something that is already free. */
    for (uint32_t i = 0; i < range->count; i++) {
        uint64_t start = range->free[i].base;
        uint64_t end = start + range->free[i].size;

        if (base < end && start < base + size)
            return VRANGE_EINVAL;
    }

    if (range->count >= VRANGE_MAX_FREE)
        return VRANGE_EFULL;

    /* Insert in address order, then merge neighbours. */
    uint32_t pos = 0;
    while (pos < range->count && range->free[pos].base < base)
        pos++;

    for (uint32_t j = range->count; j > pos; j--)
        range->free[j] = range->free[j - 1];

    range->free[pos].base = base;
    range->free[pos].size = size;
    range->count++;

    for (uint32_t i = 0; i + 1 < range->count; ) {
        uint64_t end = range->free[i].base + range->free[i].size;

        if (range->free[i + 1].base == end) {
            range->free[i].size += range->free[i + 1].size;
            for (uint32_t j = i + 1; j + 1 < range->count; j++)
                range->free[j] = range->free[j + 1];
            range->count--;
        } else {
            i++;
        }
    }

    range->free_calls++;
    return VRANGE_OK;
}


int vrange_find(const struct vrange *range, uint64_t size, uint64_t align,
                uint64_t *out_base)
{
    if (range == NULL || out_base == NULL)
        return VRANGE_EINVAL;

    if (size == 0 || !power_of_two(align) || align == 0)
        return VRANGE_EINVAL;

    if ((range->base & (align - 1)) != 0 && align > 1)
        return VRANGE_EINVAL;

    for (uint32_t i = 0; i < range->count; i++) {
        const struct vrange_slot *slot = &range->free[i];
        uint64_t candidate;

        if (!align_up(slot->base, align, &candidate))
            continue;

        if (candidate < slot->base)
            continue;

        uint64_t skip = candidate - slot->base;

        if (skip >= slot->size || slot->size - skip < size)
            continue;

        *out_base = candidate;
        return VRANGE_OK;
    }

    return VRANGE_ENOMEM;
}

int vrange_alloc_at(struct vrange *range, uint64_t base, uint64_t size)
{
    if (range == NULL || size == 0)
        return VRANGE_EINVAL;

    if (!vrange_contains(range, base, size))
        return VRANGE_EINVAL;

    for (uint32_t i = 0; i < range->count; i++) {
        struct vrange_slot *slot = &range->free[i];

        if (base < slot->base)
            continue;

        uint64_t skip = base - slot->base;

        if (skip >= slot->size || slot->size - skip < size)
            continue;

        uint64_t leftover = slot->size - skip - size;

        if (skip > 0 && leftover > 0 && range->count >= VRANGE_MAX_FREE)
            return VRANGE_EFULL;

        if (skip > 0) {
            slot->size = skip;

            if (leftover > 0) {
                for (uint32_t j = range->count; j > i + 1; j--)
                    range->free[j] = range->free[j - 1];

                range->free[i + 1].base = base + size;
                range->free[i + 1].size = leftover;
                range->count++;
            }
        } else if (leftover > 0) {
            slot->base = base + size;
            slot->size = leftover;
        } else {
            for (uint32_t j = i; j + 1 < range->count; j++)
                range->free[j] = range->free[j + 1];
            range->count--;
        }

        range->alloc_calls++;
        return VRANGE_OK;
    }

    return VRANGE_ENOMEM;
}

bool vrange_is_allocated(const struct vrange *range, uint64_t base,
                         uint64_t size)
{
    if (range == NULL || size == 0 || !vrange_contains(range, base, size))
        return false;

    for (uint32_t i = 0; i < range->count; i++) {
        uint64_t free_base = range->free[i].base;
        uint64_t free_end = free_base + range->free[i].size;

        if (base < free_end && free_base < base + size)
            return false;
    }

    return true;
}

uint64_t vrange_free_bytes(const struct vrange *range)
{
    uint64_t total = 0;

    if (range == NULL)
        return 0;

    for (uint32_t i = 0; i < range->count; i++)
        total += range->free[i].size;

    return total;
}

uint64_t vrange_largest_free(const struct vrange *range)
{
    uint64_t best = 0;

    if (range == NULL)
        return 0;

    for (uint32_t i = 0; i < range->count; i++) {
        if (range->free[i].size > best)
            best = range->free[i].size;
    }

    return best;
}
