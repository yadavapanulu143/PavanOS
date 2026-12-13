/* Host tests for the boundary-tag heap allocator (kernel/lib/heap.c). */

#include <heap.h>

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

/* Backing store: a fixed arena that the grow callback extends. */
#define ARENA_BYTES (1024u * 1024u)

static _Alignas(4096) uint8_t arena[ARENA_BYTES];
static uint64_t arena_end;
static int grow_calls;
static int grow_fail_after = -1;

static int grow(void *context, uint64_t bytes)
{
    (void)context;

    if (grow_fail_after >= 0 && grow_calls >= grow_fail_after)
        return -1;

    if (arena_end + bytes > ARENA_BYTES)
        return -1;

    arena_end += bytes;
    grow_calls++;
    return 0;
}

static struct heap heap;

static void fresh(uint64_t initial, uint64_t max)
{
    memset(arena, 0, sizeof(arena));
    arena_end = initial;
    grow_calls = 0;
    grow_fail_after = -1;
    heap_init(&heap, arena, initial, max, grow, NULL);
}

static void fill(void *pointer, uint64_t size, uint8_t value)
{
    memset(pointer, value, (size_t)size);
}

static int verify(const void *pointer, uint64_t size, uint8_t value)
{
    const uint8_t *bytes = pointer;

    for (uint64_t i = 0; i < size; i++) {
        if (bytes[i] != value)
            return 0;
    }

    return 1;
}

int main(void)
{
    struct heap_stats stats;

    /* Basic allocation, alignment and contents. */
    fresh(65536, ARENA_BYTES);
    CHECK(heap_validate(&heap) == 0);
    CHECK(heap.size == 65536);
    CHECK(heap.head != NULL);

    void *a = heap_alloc(&heap, 100);
    CHECK(a != NULL);
    CHECK(((uintptr_t)a % HEAP_ALIGN) == 0);
    CHECK(heap_owns(&heap, a));
    CHECK(heap_block_size(&heap, a) >= 100);
    fill(a, 100, 0xAA);
    CHECK(verify(a, 100, 0xAA));
    CHECK(heap_validate(&heap) == 0);

    void *b = heap_alloc(&heap, 4000);
    CHECK(b != NULL);
    CHECK(b != a);
    CHECK((uint8_t *)b >= (uint8_t *)a + 100);
    fill(b, 4000, 0xBB);
    CHECK(verify(a, 100, 0xAA));
    CHECK(verify(b, 4000, 0xBB));

    /* Zeroed allocation. */
    void *c = heap_calloc(&heap, 64, 8);
    CHECK(c != NULL);
    CHECK(verify(c, 512, 0));
    CHECK(heap_calloc(&heap, 0, 8) == NULL);
    CHECK(heap_calloc(&heap, UINT64_MAX, 2) == NULL);

    heap_free(&heap, c);
    heap_free(&heap, b);
    heap_free(&heap, a);

    heap_get_stats(&heap, &stats);
    CHECK(stats.blocks == 1);
    CHECK(stats.free_blocks == 1);
    CHECK(stats.used_bytes == 0);
    CHECK(stats.free_bytes == heap.size);
    CHECK(heap_validate(&heap) == 0);

    /* Coalescing: a long run of alloc/free leaves a single free block. */
    fresh(65536, ARENA_BYTES);
    {
        void *blocks[64];

        for (int i = 0; i < 64; i++) {
            blocks[i] = heap_alloc(&heap, 64);
            CHECK(blocks[i] != NULL);
        }

        for (int i = 0; i < 64; i++)
            heap_free(&heap, blocks[i]);

        heap_get_stats(&heap, &stats);
        CHECK(stats.blocks == 1);
        CHECK(stats.free_bytes == heap.size);
        CHECK(heap_validate(&heap) == 0);
    }

    /* Freeing out of order still coalesces. */
    fresh(65536, ARENA_BYTES);
    {
        void *blocks[16];

        for (int i = 0; i < 16; i++)
            blocks[i] = heap_alloc(&heap, 128);

        for (int i = 15; i >= 0; i -= 2)
            heap_free(&heap, blocks[i]);

        for (int i = 14; i >= 0; i -= 2)
            heap_free(&heap, blocks[i]);

        heap_get_stats(&heap, &stats);
        CHECK(stats.blocks == 1);
        CHECK(stats.used_bytes == 0);
        CHECK(heap_validate(&heap) == 0);
    }

    /* Growth: allocation past the initial arena extends it. */
    fresh(4096, ARENA_BYTES);
    CHECK(heap.size == 4096);
    {
        void *big = heap_alloc(&heap, 30000);

        CHECK(big != NULL);
        CHECK(heap.size > 30000);
        CHECK(grow_calls >= 1);
        fill(big, 30000, 0x5A);
        CHECK(verify(big, 30000, 0x5A));
        heap_free(&heap, big);
        CHECK(heap_validate(&heap) == 0);
    }

    /* Exhaustion: growth fails, allocation returns NULL and stats notice. */
    fresh(4096, 8192);
    grow_fail_after = 1;
    {
        void *first = heap_alloc(&heap, 3000);
        CHECK(first != NULL);

        void *second = heap_alloc(&heap, 3000);
        CHECK(second != NULL);

        void *third = heap_alloc(&heap, 3000);
        CHECK(third == NULL);

        heap_get_stats(&heap, &stats);
        CHECK(stats.failed_allocs == 1);
        CHECK(heap_validate(&heap) == 0);

        heap_free(&heap, first);
        heap_free(&heap, second);
    }

    /* A request larger than the hard limit fails immediately. */
    fresh(4096, 4096);
    CHECK(heap_alloc(&heap, 8192) == NULL);
    CHECK(heap_alloc(&heap, 0) == NULL);
    CHECK(heap_alloc(&heap, UINT64_MAX) == NULL);
    CHECK(heap_alloc(NULL, 16) == NULL);

    /* Invalid frees are counted and ignored. */
    fresh(65536, ARENA_BYTES);
    {
        void *block = heap_alloc(&heap, 64);

        CHECK(block != NULL);
        heap_free(&heap, block);
        heap_free(&heap, block);        /* double free */
        heap_free(&heap, (uint8_t *)block + 8);  /* interior pointer */
        heap_free(&heap, arena + ARENA_BYTES - 8);
        heap_free(&heap, NULL);

        heap_get_stats(&heap, &stats);
        CHECK(stats.corrupt_frees == 3);
        CHECK(heap_validate(&heap) == 0);
    }

    /* Aligned allocations. */
    fresh(65536, ARENA_BYTES);
    {
        static const uint64_t aligns[] = { 16, 32, 64, 256, 1024, 4096 };

        for (unsigned i = 0; i < sizeof(aligns) / sizeof(aligns[0]); i++) {
            for (int round = 0; round < 4; round++) {
                void *block = heap_alloc_aligned(&heap, 200, aligns[i]);

                CHECK(block != NULL);
                CHECK(block != NULL && ((uintptr_t)block % aligns[i]) == 0);
                CHECK(heap_block_size(&heap, block) >= 200);

                if (block != NULL) {
                    fill(block, 200, (uint8_t)(i + round));
                    CHECK(verify(block, 200, (uint8_t)(i + round)));
                }

                CHECK(heap_validate(&heap) == 0);
            }
        }

        CHECK(heap_alloc_aligned(&heap, 64, 0) == NULL);
        CHECK(heap_alloc_aligned(&heap, 64, 48) == NULL);
        CHECK(heap_alloc_aligned(&heap, 0, 64) == NULL);
    }

    /* Aligned allocations must not corrupt neighbours. */
    fresh(65536, ARENA_BYTES);
    {
        void *guard_before = heap_alloc(&heap, 64);
        void *aligned = heap_alloc_aligned(&heap, 300, 4096);
        void *guard_after = heap_alloc(&heap, 64);

        CHECK(guard_before != NULL && aligned != NULL && guard_after != NULL);

        if (guard_before && aligned && guard_after) {
            fill(guard_before, 64, 0x11);
            fill(aligned, 300, 0x22);
            fill(guard_after, 64, 0x33);

            CHECK(verify(guard_before, 64, 0x11));
            CHECK(verify(aligned, 300, 0x22));
            CHECK(verify(guard_after, 64, 0x33));
            CHECK(((uintptr_t)aligned % 4096) == 0);

            /* The alignment gap becomes a free block, so guard_after may be
             * served from either side; the three regions must not overlap. */
            CHECK((uint8_t *)guard_before + 64 <= (uint8_t *)aligned ||
                  (uint8_t *)aligned + 300 <= (uint8_t *)guard_before);
            CHECK((uint8_t *)guard_after + 64 <= (uint8_t *)aligned ||
                  (uint8_t *)aligned + 300 <= (uint8_t *)guard_after);

            heap_free(&heap, guard_before);
            heap_free(&heap, aligned);
            heap_free(&heap, guard_after);

            heap_get_stats(&heap, &stats);
            CHECK(stats.used_bytes == 0);
            CHECK(heap_validate(&heap) == 0);
        }
    }

    /* Randomised alloc/free with pattern checks. */
    fresh(65536, ARENA_BYTES);
    {
        enum { SLOTS = 96 };
        static void *slots[SLOTS];
        static uint64_t sizes[SLOTS];
        uint32_t seed = 0x1234ABCD;
        int live = 0;

        for (int step = 0; step < 4000; step++) {
            seed = seed * 1664525u + 1013904223u;

            int index = (int)((seed >> 8) % SLOTS);

            if (slots[index] == NULL) {
                sizes[index] = 1 + (seed >> 3) % 500;
                slots[index] = heap_alloc(&heap, sizes[index]);

                if (slots[index] != NULL) {
                    fill(slots[index], sizes[index], (uint8_t)index);
                    live++;
                } else {
                    CHECK(heap.size >= heap.max - 65536);
                }
            } else {
                CHECK(verify(slots[index], sizes[index], (uint8_t)index));
                heap_free(&heap, slots[index]);
                slots[index] = NULL;
                live--;
            }

            CHECK(heap_validate(&heap) == 0);
        }

        for (int i = 0; i < SLOTS; i++) {
            if (slots[i] != NULL) {
                CHECK(verify(slots[i], sizes[i], (uint8_t)i));
                heap_free(&heap, slots[i]);
            }
        }

        heap_get_stats(&heap, &stats);
        CHECK(stats.used_bytes == 0);
        CHECK(stats.blocks == 1);
        CHECK(heap_validate(&heap) == 0);
        CHECK(live >= 0);
    }

    /* Degenerate initialisation. */
    {
        struct heap broken;

        memset(&broken, 0, sizeof(broken));
        heap_init(&broken, NULL, 0, 0, NULL, NULL);
        CHECK(heap_validate(&broken) == 0);
        CHECK(heap_alloc(&broken, 16) == NULL);

        heap_init(&broken, arena, 16, 16, NULL, NULL);  /* too small */
        CHECK(broken.head == NULL);
        CHECK(heap_alloc(&broken, 16) == NULL);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
