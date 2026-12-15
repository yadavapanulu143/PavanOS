/* Host tests for the virtual range allocator (kernel/lib/vrange.c). */

#include <vrange.h>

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

#define BASE 0xFFFFA00000000000ull
#define SIZE (1ull * 1024 * 1024)

int main(void)
{
    struct vrange range;
    uint64_t base = 0;

    /* Fresh arena. */
    vrange_init(&range, BASE, SIZE);
    CHECK(range.base == BASE);
    CHECK(range.count == 1);
    CHECK(vrange_free_bytes(&range) == SIZE);
    CHECK(vrange_largest_free(&range) == SIZE);
    CHECK(vrange_contains(&range, BASE, SIZE));
    CHECK(!vrange_contains(&range, BASE + SIZE, 1));
    CHECK(!vrange_contains(&range, BASE - 4096, 4096));

    /* First fit from the bottom. */
    CHECK(vrange_alloc(&range, 4096, 4096, &base) == VRANGE_OK);
    CHECK(base == BASE);
    CHECK(vrange_free_bytes(&range) == SIZE - 4096);
    CHECK(vrange_alloc(&range, 8192, 4096, &base) == VRANGE_OK);
    CHECK(base == BASE + 4096);
    CHECK(vrange_alloc(&range, 4096, 4096, &base) == VRANGE_OK);
    CHECK(base == BASE + 4096 + 8192);

    /* Freeing the middle leaves two free slots and no merge. */
    CHECK(vrange_free(&range, BASE + 4096, 8192) == VRANGE_OK);
    CHECK(range.count == 2);
    CHECK(vrange_free_bytes(&range) == SIZE - 8192);
    CHECK(vrange_alloc(&range, 4096, 4096, &base) == VRANGE_OK);
    CHECK(base == BASE + 4096);         /* the hole is reused */

    /* Freeing every allocation merges back into a single range. */
    CHECK(vrange_free(&range, BASE, 4096) == VRANGE_OK);
    CHECK(vrange_free(&range, BASE + 4096, 4096) == VRANGE_OK);
    CHECK(vrange_free(&range, BASE + 12288, 4096) == VRANGE_OK);
    CHECK(range.count == 1);
    CHECK(vrange_free_bytes(&range) == SIZE);

    /* Alignment. */
    CHECK(vrange_alloc(&range, 4096, 4096, &base) == VRANGE_OK);
    CHECK(vrange_alloc(&range, 4096, 65536, &base) == VRANGE_OK);
    CHECK(base == BASE + 65536);
    CHECK((base % 65536) == 0);

    /* Double free and out of range frees are rejected. */
    CHECK(vrange_free(&range, BASE, 4096) == VRANGE_OK);
    CHECK(vrange_free(&range, BASE, 4096) == VRANGE_EINVAL);
    CHECK(vrange_free(&range, BASE + SIZE, 4096) == VRANGE_EINVAL);
    CHECK(vrange_free(&range, BASE - 4096, 4096) == VRANGE_EINVAL);

    /* Invalid arguments. */
    CHECK(vrange_alloc(&range, 0, 4096, &base) == VRANGE_EINVAL);
    CHECK(vrange_alloc(&range, 4096, 0, &base) == VRANGE_EINVAL);
    CHECK(vrange_alloc(&range, 4096, 48, &base) == VRANGE_EINVAL);
    CHECK(vrange_alloc(NULL, 4096, 4096, &base) == VRANGE_EINVAL);
    CHECK(vrange_alloc(&range, 4096, 4096, NULL) == VRANGE_EINVAL);
    CHECK(vrange_free(NULL, BASE, 4096) == VRANGE_EINVAL);
    CHECK(vrange_free(&range, BASE, 0) == VRANGE_EINVAL);

    /* Exhaustion. */
    vrange_init(&range, BASE, 4 * 4096);
    for (int i = 0; i < 4; i++)
        CHECK(vrange_alloc(&range, 4096, 4096, &base) == VRANGE_OK);

    CHECK(vrange_free_bytes(&range) == 0);
    CHECK(vrange_largest_free(&range) == 0);
    CHECK(vrange_alloc(&range, 4096, 4096, &base) == VRANGE_ENOMEM);
    CHECK(range.failed_allocs == 1);

    /* A request larger than the arena fails cleanly. */
    vrange_init(&range, BASE, 4096);
    CHECK(vrange_alloc(&range, 8192, 4096, &base) == VRANGE_ENOMEM);


    /* Exact allocation, lookup and ownership queries. */
    vrange_init(&range, BASE, 64 * 4096);
    CHECK(vrange_find(&range, 8192, 4096, &base) == VRANGE_OK);
    CHECK(base == BASE);
    CHECK(vrange_alloc_at(&range, base, 8192) == VRANGE_OK);
    CHECK(vrange_is_allocated(&range, BASE, 8192));
    CHECK(vrange_alloc_at(&range, BASE + 8192, 4096) == VRANGE_OK);
    CHECK(vrange_is_allocated(&range, BASE, 12288));
    CHECK(!vrange_is_allocated(&range, BASE, 16384));
    CHECK(vrange_alloc_at(&range, BASE + 8192, 4096) == VRANGE_ENOMEM);
    CHECK(vrange_alloc_at(&range, BASE, 4096) == VRANGE_ENOMEM);
    CHECK(vrange_find(&range, 4096, 4096, &base) == VRANGE_OK);
    CHECK(base == BASE + 12288);
    CHECK(vrange_free(&range, BASE, 8192) == VRANGE_OK);
    CHECK(vrange_free(&range, BASE + 8192, 4096) == VRANGE_OK);
    CHECK(range.count == 1);
    CHECK(vrange_free_bytes(&range) == 64 * 4096);
    CHECK(vrange_find(NULL, 4096, 4096, &base) == VRANGE_EINVAL);
    CHECK(vrange_alloc_at(NULL, BASE, 4096) == VRANGE_EINVAL);
    CHECK(!vrange_is_allocated(NULL, BASE, 4096));

    /* Randomised alloc/free: the bookkeeping must stay exact and the free
     * list must never hold overlapping ranges. */
    vrange_init(&range, BASE, 128 * 4096);
    {
        uint64_t held[128];
        int held_count = 0;
        uint32_t seed = 12345;

        for (int step = 0; step < 2000; step++) {
            seed = seed * 1103515245u + 12345u;

            if ((seed >> 16) % 3 != 0 && held_count < 128) {
                uint64_t got = 0;

                if (vrange_alloc(&range, 4096, 4096, &got) == VRANGE_OK) {
                    CHECK(got >= BASE && got < BASE + 128 * 4096);
                    held[held_count++] = got;
                } else {
                    CHECK(held_count == 128);
                }
            } else if (held_count > 0) {
                int index = (int)((seed >> 8) % (uint32_t)held_count);

                CHECK(vrange_free(&range, held[index], 4096) == VRANGE_OK);
                held[index] = held[--held_count];
            }

            CHECK(range.count <= VRANGE_MAX_FREE);
            CHECK(vrange_free_bytes(&range) ==
                  (uint64_t)(128 - held_count) * 4096);
        }

        while (held_count > 0)
            CHECK(vrange_free(&range, held[--held_count], 4096) == VRANGE_OK);

        CHECK(range.count == 1);
        CHECK(vrange_free_bytes(&range) == 128 * 4096);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
