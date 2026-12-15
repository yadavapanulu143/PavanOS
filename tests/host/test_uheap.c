/* Host tests for the per-process heap allocator (user/lib/uheap.c). */

#include <uheap.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ARENA_SIZE (1024u * 1024u)
#define ARENA_PAGES (ARENA_SIZE / UHEAP_PAGE_SIZE)

static unsigned char arena[ARENA_SIZE] __attribute__((aligned(4096)));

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

struct fake_grow {
    unsigned long total_pages;
    unsigned long max_pages;
    int allowed;
    int calls;
};

static long fake_grow(void *context, unsigned long pages,
                      unsigned long *new_total)
{
    struct fake_grow *grow = context;

    grow->calls++;

    if (grow->allowed >= 0 && grow->calls > grow->allowed)
        return -12;

    if (pages == 0 || grow->total_pages + pages > grow->max_pages)
        return -12;

    grow->total_pages += pages;
    *new_total = grow->total_pages;
    return 0;
}

static void fresh_heap(struct uheap *heap, struct fake_grow *grow,
                       unsigned long max_pages, int allowed)
{
    grow->total_pages = 0;
    grow->max_pages = max_pages;
    grow->allowed = allowed;
    grow->calls = 0;

    uheap_init(heap, (uint64_t)(uintptr_t)arena,
               (uint64_t)max_pages * UHEAP_PAGE_SIZE, fake_grow, grow);
}

static int disjoint(const void *a, size_t a_size, const void *b, size_t b_size)
{
    uintptr_t left = (uintptr_t)a;
    uintptr_t right = (uintptr_t)b;

    return left + a_size <= right || right + b_size <= left;
}

static int all_bytes(const void *memory, size_t length, unsigned char value)
{
    const unsigned char *bytes = memory;

    for (size_t i = 0; i < length; i++) {
        if (bytes[i] != value)
            return 0;
    }

    return 1;
}

static void test_init(void)
{
    struct uheap heap;
    struct fake_grow grow;

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    CHECK(heap.initialized);
    CHECK(heap.committed == 0);
    CHECK(heap.free_list == NULL);
    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);
    CHECK(uheap_committed(&heap) == 0);
    CHECK(uheap_contains(&heap, NULL) == 0);
}

static void test_basic(void)
{
    struct uheap heap;
    struct fake_grow grow;

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    CHECK(uheap_alloc(&heap, 0) == NULL);
    CHECK(uheap_alloc(NULL, 16) == NULL);

    unsigned char *a = uheap_alloc(&heap, 1);
    unsigned char *b = uheap_alloc(&heap, 100);
    unsigned char *c = uheap_alloc(&heap, 1000);

    CHECK(a != NULL && b != NULL && c != NULL);
    CHECK(((uintptr_t)a % UHEAP_ALIGN) == 0);
    CHECK(((uintptr_t)b % UHEAP_ALIGN) == 0);
    CHECK(((uintptr_t)c % UHEAP_ALIGN) == 0);
    CHECK(disjoint(a, 1, b, 100));
    CHECK(disjoint(b, 100, c, 1000));
    CHECK(disjoint(a, 1, c, 1000));

    memset(a, 0x11, 1);
    memset(b, 0x22, 100);
    memset(c, 0x33, 1000);

    CHECK(a[0] == 0x11);
    CHECK(b[0] == 0x22 && b[99] == 0x22);
    CHECK(c[0] == 0x33 && c[999] == 0x33);

    uheap_free(&heap, b);
    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 1001);

    uheap_free(&heap, a);
    uheap_free(&heap, c);
    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);

    uheap_free(&heap, NULL);
    CHECK(uheap_check(&heap));
}

static void test_calloc(void)
{
    struct uheap heap;
    struct fake_grow grow;

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    CHECK(uheap_calloc(&heap, 0, 8) == NULL);
    CHECK(uheap_calloc(&heap, 8, 0) == NULL);

    unsigned char *block = uheap_calloc(&heap, 16, 64);

    CHECK(block != NULL);
    CHECK(all_bytes(block, 16 * 64, 0));

    memset(block, 0xCC, 16 * 64);
    uheap_free(&heap, block);

    unsigned char *again = uheap_calloc(&heap, 16, 64);

    CHECK(again != NULL);
    CHECK(all_bytes(again, 16 * 64, 0));

    uheap_free(&heap, again);
    CHECK(uheap_check(&heap));
}

static void test_realloc(void)
{
    struct uheap heap;
    struct fake_grow grow;

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    unsigned char *block = uheap_alloc(&heap, 32);

    CHECK(block != NULL);

    for (int i = 0; i < 32; i++)
        block[i] = (unsigned char)i;

    unsigned char *grown = uheap_realloc(&heap, block, 4096);

    CHECK(grown != NULL);

    for (int i = 0; i < 32; i++)
        CHECK(grown[i] == (unsigned char)i);

    for (int i = 32; i < 4096; i++)
        grown[i] = (unsigned char)(i & 0xFF);

    unsigned char *shrunk = uheap_realloc(&heap, grown, 16);

    CHECK(shrunk != NULL);

    for (int i = 0; i < 16; i++)
        CHECK(shrunk[i] == (unsigned char)i);

    CHECK(uheap_realloc(&heap, shrunk, 0) == NULL);
    CHECK(uheap_check(&heap));

    unsigned char *fresh = uheap_realloc(&heap, NULL, 64);

    CHECK(fresh != NULL);
    memset(fresh, 0x7E, 64);

    unsigned char *failed = uheap_realloc(&heap, fresh, (size_t)-1);

    CHECK(failed == NULL);
    CHECK(fresh[0] == 0x7E && fresh[63] == 0x7E);

    uheap_free(&heap, fresh);
    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);
}

static void test_aligned(void)
{
    struct uheap heap;
    struct fake_grow grow;
    static const size_t alignments[] = { 32, 64, 256, 4096 };

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    CHECK(uheap_aligned_alloc(&heap, 0, 32) == NULL);
    CHECK(uheap_aligned_alloc(&heap, 24, 32) == NULL);
    CHECK(uheap_aligned_alloc(&heap, 64, 0) == NULL);

    for (size_t i = 0; i < sizeof(alignments) / sizeof(alignments[0]); i++) {
        unsigned char *block =
            uheap_aligned_alloc(&heap, alignments[i], 100);

        CHECK(block != NULL);
        CHECK(((uintptr_t)block % alignments[i]) == 0);

        memset(block, (int)(0x40 + i), 100);
        CHECK(block[0] == (unsigned char)(0x40 + i));
        CHECK(block[99] == (unsigned char)(0x40 + i));

        uheap_free(&heap, block);
        CHECK(uheap_check(&heap));
    }

    CHECK(uheap_used(&heap) == 0);
}

static void test_aligned_realloc(void)
{
    struct uheap heap;
    struct fake_grow grow;

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    /* An alignment larger than the arena cannot produce a valid pointer. */
    CHECK(uheap_aligned_alloc(&heap, (size_t)1 << 63, 32) == NULL);
    CHECK(uheap_check(&heap));

    unsigned char *block = uheap_aligned_alloc(&heap, 256, 128);

    CHECK(block != NULL);
    CHECK(((uintptr_t)block % 256) == 0);

    for (int i = 0; i < 128; i++)
        block[i] = (unsigned char)i;

    unsigned char *grown = uheap_realloc(&heap, block, 512);

    CHECK(grown != NULL);

    for (int i = 0; i < 128; i++)
        CHECK(grown[i] == (unsigned char)i);

    unsigned char *shrunk = uheap_realloc(&heap, grown, 32);

    CHECK(shrunk != NULL);

    for (int i = 0; i < 32; i++)
        CHECK(shrunk[i] == (unsigned char)i);

    uheap_free(&heap, shrunk);
    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);
}

static void test_coalesce(void)
{
    struct uheap heap;
    struct fake_grow grow;
    enum { BLOCKS = 64 };
    unsigned char *blocks[BLOCKS];

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    for (int i = 0; i < BLOCKS; i++) {
        blocks[i] = uheap_alloc(&heap, 4096);
        CHECK(blocks[i] != NULL);
        memset(blocks[i], i & 0xFF, 4096);
    }

    CHECK(uheap_check(&heap));

    for (int i = 0; i < BLOCKS; i++)
        uheap_free(&heap, blocks[i]);

    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);

    uint64_t committed = uheap_committed(&heap);
    unsigned char *whole = uheap_alloc(&heap, (size_t)(committed - 4096));

    CHECK(whole != NULL);
    CHECK(uheap_check(&heap));

    uheap_free(&heap, whole);
    CHECK(uheap_check(&heap));
}

static void test_fragmentation(void)
{
    struct uheap heap;
    struct fake_grow grow;
    enum { BLOCKS = 96 };
    unsigned char *blocks[BLOCKS];

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    for (int i = 0; i < BLOCKS; i++) {
        blocks[i] = uheap_alloc(&heap, 512 + (size_t)i * 16);
        CHECK(blocks[i] != NULL);
        memset(blocks[i], (i * 7) & 0xFF, 512 + (size_t)i * 16);
    }

    for (int i = 0; i < BLOCKS; i += 2)
        uheap_free(&heap, blocks[i]);

    CHECK(uheap_check(&heap));

    unsigned char *fillers[BLOCKS / 2];

    for (int i = 0; i < BLOCKS / 2; i++) {
        fillers[i] = uheap_alloc(&heap, 256);
        CHECK(fillers[i] != NULL);
    }

    for (int i = 1; i < BLOCKS; i += 2) {
        unsigned char pattern = (i * 7) & 0xFF;

        CHECK(all_bytes(blocks[i], 512 + (size_t)i * 16, pattern));
    }

    for (int i = 0; i < BLOCKS / 2; i++)
        uheap_free(&heap, fillers[i]);

    for (int i = 1; i < BLOCKS; i += 2)
        uheap_free(&heap, blocks[i]);

    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);
}

static void test_invalid(void)
{
    struct uheap heap;
    struct fake_grow grow;
    unsigned char stack_block[64];

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    unsigned char *block = uheap_alloc(&heap, 64);

    CHECK(block != NULL);

    uheap_free(&heap, stack_block);
    CHECK(heap.invalid_frees == 1);

    uheap_free(&heap, block + 1);
    CHECK(heap.invalid_frees == 2);

    uheap_free(&heap, block);
    CHECK(heap.double_frees == 0);

    uheap_free(&heap, block);
    CHECK(heap.double_frees == 1);

    CHECK(uheap_check(&heap));
}

static void test_growth_failure(void)
{
    struct uheap heap;
    struct fake_grow grow;
    unsigned char *blocks[64];
    int allocated = 0;

    fresh_heap(&heap, &grow, 16, 1);

    for (; allocated < 64; allocated++) {
        unsigned char *block = uheap_alloc(&heap, 8192);

        if (block == NULL)
            break;

        memset(block, 0xA5, 8192);
        blocks[allocated] = block;
    }

    CHECK(allocated > 0);
    CHECK(heap.grow_failures > 0);
    CHECK(uheap_check(&heap));

    /* A failed grow must leave the arena usable for the blocks it already
     * has: allocate one more small block from the remaining free space. */
    unsigned char *small = uheap_alloc(&heap, 16);

    CHECK(small != NULL);
    uheap_free(&heap, small);

    for (int i = 0; i < allocated; i++)
        uheap_free(&heap, blocks[i]);

    CHECK(uheap_check(&heap));
    CHECK(uheap_used(&heap) == 0);
    CHECK(heap.free_list != NULL && heap.free_list->next_free == NULL);
}

static void test_overflow(void)
{
    struct uheap heap;
    struct fake_grow grow;

    fresh_heap(&heap, &grow, ARENA_PAGES, -1);

    CHECK(uheap_alloc(&heap, (size_t)-1) == NULL);
    CHECK(uheap_calloc(&heap, (size_t)-1, 2) == NULL);
    CHECK(uheap_calloc(&heap, 2, (size_t)-1) == NULL);
    CHECK(uheap_realloc(&heap, NULL, (size_t)-1) == NULL);
    CHECK(uheap_aligned_alloc(&heap, 64, (size_t)-1) == NULL);
    CHECK(uheap_check(&heap));
}

int main(void)
{
    test_init();
    test_basic();
    test_calloc();
    test_realloc();
    test_aligned();
    test_aligned_realloc();
    test_coalesce();
    test_fragmentation();
    test_invalid();
    test_growth_failure();
    test_overflow();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
