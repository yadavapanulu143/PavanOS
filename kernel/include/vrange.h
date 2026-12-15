#ifndef PAVANOS_VRANGE_H
#define PAVANOS_VRANGE_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Virtual address range allocator.
 *
 * Each virtual window (heap, DMA, MMIO, test) owns one of these. It hands out
 * page aligned sub-ranges from a small free list and merges neighbours on
 * release, so repeated map/unmap cycles cannot fragment the window away.
 */

#define VRANGE_MAX_FREE 64

enum {
    VRANGE_OK = 0,
    VRANGE_ENOMEM = -1,     /* no free range of the requested size */
    VRANGE_EINVAL = -2,     /* bad argument or a range that is not allocated */
    VRANGE_EFULL = -3,      /* free list is full */
};

struct vrange_slot {
    uint64_t base;
    uint64_t size;
};

struct vrange {
    uint64_t base;
    uint64_t size;
    uint32_t count;
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t failed_allocs;
    struct vrange_slot free[VRANGE_MAX_FREE];
};

/* The arena must be page aligned and a whole number of pages. */
void vrange_init(struct vrange *range, uint64_t base, uint64_t size);

/* Allocate `size` bytes at a `align` aligned address (both page multiples). */
int vrange_alloc(struct vrange *range, uint64_t size, uint64_t align,
                 uint64_t *out_base);

/* Return a range previously handed out by vrange_alloc(). */
int vrange_free(struct vrange *range, uint64_t base, uint64_t size);

/* Find a free range without consuming it. */
int vrange_find(const struct vrange *range, uint64_t size, uint64_t align,
                uint64_t *out_base);

/* Consume an exact free range, for MAP_FIXED style requests. */
int vrange_alloc_at(struct vrange *range, uint64_t base, uint64_t size);

/* True when [base, base + size) is inside the arena and entirely allocated. */
bool vrange_is_allocated(const struct vrange *range, uint64_t base,
                         uint64_t size);

uint64_t vrange_free_bytes(const struct vrange *range);
uint64_t vrange_largest_free(const struct vrange *range);
bool vrange_contains(const struct vrange *range, uint64_t base, uint64_t size);

#endif
