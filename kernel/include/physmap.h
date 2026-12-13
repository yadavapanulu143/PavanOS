#ifndef PAVANOS_PHYSMAP_H
#define PAVANOS_PHYSMAP_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Bitmap page allocator.
 *
 * One bit per 4 KiB page, 1 = used. The bitmap itself is owned by the caller
 * (the kernel keeps it in .bss, host tests on the stack), which keeps this
 * module free of memory dependencies and easy to test.
 *
 * All ranges are expressed in pages, never bytes.
 */

#define PHYSMAP_PAGE_SIZE 4096u

enum {
    PHYSMAP_OK = 0,
    PHYSMAP_ENOMEM = -1,    /* no run of the requested size */
    PHYSMAP_EINVAL = -2,    /* bad argument, bad alignment, out of range */
    PHYSMAP_EBUSY = -3,     /* freeing a page that is already free */
};

struct physmap {
    uint8_t *bits;
    uint64_t pages;
    uint64_t used;          /* pages with a set bit */
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t failed_allocs;
    uint64_t double_frees;
};

/* Mark every page free. `bits` must hold at least (pages + 7) / 8 bytes. */
void physmap_init(struct physmap *map, uint8_t *bits, uint64_t pages);

/* Mark / unmark a range without touching the statistics. */
int physmap_reserve(struct physmap *map, uint64_t first, uint64_t count);
int physmap_release(struct physmap *map, uint64_t first, uint64_t count);

/* Allocate `count` contiguous pages, first fit. */
int physmap_alloc(struct physmap *map, uint64_t count, uint64_t *first_page);
/* Allocate `count` pages starting at a multiple of `align` pages. */
int physmap_alloc_aligned(struct physmap *map, uint64_t count, uint64_t align,
                          uint64_t *first_page);
/* Allocate `count` pages that end at or below `limit` (exclusive). */
int physmap_alloc_below(struct physmap *map, uint64_t count, uint64_t limit,
                        uint64_t *first_page);
/* Give pages back. A page that is already free is a double free: the whole
 * request is rejected and nothing changes. */
int physmap_free(struct physmap *map, uint64_t first, uint64_t count);

bool physmap_is_used(const struct physmap *map, uint64_t page);
uint64_t physmap_free_pages(const struct physmap *map);
uint64_t physmap_largest_run(const struct physmap *map);
uint64_t physmap_count_run_from(const struct physmap *map, uint64_t page);

const char *physmap_status_string(int status);

#endif
