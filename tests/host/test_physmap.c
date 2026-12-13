/* Host tests for the bitmap physical page allocator (kernel/lib/physmap.c). */

#include <physmap.h>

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

#define PAGES 256

static uint8_t bits[(PAGES + 7) / 8];

static void fresh(struct physmap *map, uint64_t pages)
{
    memset(bits, 0, sizeof(bits));
    physmap_init(map, bits, pages);
}

int main(void)
{
    struct physmap map;
    uint64_t first = 0;

    /* Fresh map: everything free. */
    fresh(&map, PAGES);
    CHECK(map.pages == PAGES);
    CHECK(map.used == 0);
    CHECK(physmap_free_pages(&map) == PAGES);
    CHECK(physmap_largest_run(&map) == PAGES);
    CHECK(!physmap_is_used(&map, 0));
    CHECK(!physmap_is_used(&map, PAGES - 1));
    CHECK(physmap_is_used(&map, PAGES));        /* out of range reads as used */

    /* Reserve and release. */
    CHECK(physmap_reserve(&map, 0, 8) == PHYSMAP_OK);
    CHECK(map.used == 8);
    CHECK(physmap_is_used(&map, 0));
    CHECK(physmap_is_used(&map, 7));
    CHECK(!physmap_is_used(&map, 8));
    CHECK(physmap_free_pages(&map) == PAGES - 8);
    CHECK(physmap_release(&map, 0, 8) == PHYSMAP_OK);
    CHECK(map.used == 0);
    CHECK(physmap_reserve(&map, 0, 8) == PHYSMAP_OK);
    CHECK(physmap_reserve(&map, 0, 8) == PHYSMAP_OK);   /* idempotent */
    CHECK(map.used == 8);

    /* Out of range reservations are rejected. */
    CHECK(physmap_reserve(&map, PAGES - 1, 2) == PHYSMAP_EINVAL);
    CHECK(physmap_reserve(&map, PAGES, 1) == PHYSMAP_EINVAL);
    CHECK(physmap_reserve(&map, 0, 0) == PHYSMAP_EINVAL);
    CHECK(physmap_reserve(NULL, 0, 1) == PHYSMAP_EINVAL);

    /* First fit starts at the lowest free page. */
    fresh(&map, PAGES);
    CHECK(physmap_reserve(&map, 0, 4) == PHYSMAP_OK);
    CHECK(physmap_alloc(&map, 2, &first) == PHYSMAP_OK);
    CHECK(first == 4);
    CHECK(physmap_is_used(&map, 4));
    CHECK(physmap_is_used(&map, 5));
    CHECK(physmap_alloc(&map, 1, &first) == PHYSMAP_OK);
    CHECK(first == 6);
    CHECK(map.alloc_calls == 2);

    /* Freeing merges runs again. */
    CHECK(physmap_free(&map, 4, 3) == PHYSMAP_OK);
    CHECK(map.used == 4);
    CHECK(physmap_alloc(&map, 3, &first) == PHYSMAP_OK);
    CHECK(first == 4);

    /* Double free is rejected without changing anything. */
    uint64_t used_before = map.used;
    CHECK(physmap_free(&map, 4, 3) == PHYSMAP_OK);
    CHECK(physmap_free(&map, 4, 3) == PHYSMAP_EBUSY);
    CHECK(map.double_frees == 1);
    CHECK(map.used == used_before - 3);

    /* Alignment. */
    fresh(&map, PAGES);
    CHECK(physmap_reserve(&map, 0, 1) == PHYSMAP_OK);
    CHECK(physmap_alloc_aligned(&map, 1, 16, &first) == PHYSMAP_OK);
    CHECK(first == 16);
    CHECK(physmap_alloc_aligned(&map, 4, 64, &first) == PHYSMAP_OK);
    CHECK(first == 64);
    CHECK(physmap_is_used(&map, 67));
    CHECK(physmap_alloc_aligned(&map, 1, 0, &first) == PHYSMAP_EINVAL);
    CHECK(physmap_alloc_aligned(&map, 1, 3, &first) == PHYSMAP_EINVAL);

    /* An aligned request must not walk off the end of a run. */
    fresh(&map, PAGES);
    CHECK(physmap_reserve(&map, 0, 3) == PHYSMAP_OK);   /* free run 3..255 */
    CHECK(physmap_alloc_aligned(&map, 2, 8, &first) == PHYSMAP_OK);
    CHECK(first == 8);
    CHECK(physmap_is_used(&map, 9));

    /* Below a limit. */
    fresh(&map, PAGES);
    CHECK(physmap_reserve(&map, 0, 32) == PHYSMAP_OK);
    CHECK(physmap_alloc_below(&map, 4, 40, &first) == PHYSMAP_OK);
    CHECK(first == 32);
    CHECK(physmap_alloc_below(&map, 1, 16, &first) == PHYSMAP_ENOMEM);
    CHECK(physmap_alloc_below(&map, 1, 36, &first) == PHYSMAP_ENOMEM);
    CHECK(physmap_alloc_below(&map, 1, 37, &first) == PHYSMAP_OK);
    CHECK(first == 36);

    /* Exhaustion: allocate everything one page at a time. */
    fresh(&map, 64);
    for (uint64_t i = 0; i < 64; i++)
        CHECK(physmap_alloc(&map, 1, &first) == PHYSMAP_OK);

    CHECK(physmap_free_pages(&map) == 0);
    CHECK(physmap_alloc(&map, 1, &first) == PHYSMAP_ENOMEM);
    CHECK(map.failed_allocs == 1);
    CHECK(physmap_largest_run(&map) == 0);

    /* Contiguous requests that do not fit fail cleanly. */
    CHECK(physmap_free(&map, 10, 1) == PHYSMAP_OK);
    CHECK(physmap_alloc(&map, 2, &first) == PHYSMAP_ENOMEM);
    CHECK(physmap_alloc(&map, 1, &first) == PHYSMAP_OK);
    CHECK(first == 10);
    CHECK(physmap_alloc(&map, 0, &first) == PHYSMAP_EINVAL);
    CHECK(physmap_alloc(&map, 65, &first) == PHYSMAP_EINVAL);

    /* Freeing a range that is partly free is rejected atomically. */
    fresh(&map, 16);
    CHECK(physmap_alloc(&map, 4, &first) == PHYSMAP_OK);
    CHECK(physmap_free(&map, first, 4) == PHYSMAP_OK);
    CHECK(physmap_free(&map, first, 2) == PHYSMAP_EBUSY);
    CHECK(map.used == 0);

    /* Largest run tracking. */
    fresh(&map, 16);
    CHECK(physmap_reserve(&map, 0, 2) == PHYSMAP_OK);
    CHECK(physmap_reserve(&map, 6, 2) == PHYSMAP_OK);
    CHECK(physmap_reserve(&map, 12, 4) == PHYSMAP_OK);
    CHECK(physmap_largest_run(&map) == 4);       /* 2..5 */
    CHECK(physmap_count_run_from(&map, 2) == 4);
    CHECK(physmap_count_run_from(&map, 8) == 4);

    /* Status strings. */
    CHECK(strcmp(physmap_status_string(PHYSMAP_OK), "ok") == 0);
    CHECK(strcmp(physmap_status_string(PHYSMAP_ENOMEM), "out of physical pages") == 0);
    CHECK(strcmp(physmap_status_string(PHYSMAP_EINVAL), "invalid request") == 0);
    CHECK(strcmp(physmap_status_string(PHYSMAP_EBUSY), "page already free") == 0);
    CHECK(strcmp(physmap_status_string(-99), "unknown error") == 0);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
