/* HEAPFRAG: fragmentation, reuse of holes and coalescing of free blocks. */

#include <uapp.h>

#define BLOCKS 128
#define CHUNK (16u * 1024u)

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("HEAPFRAG: FAIL %s\n", name);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    unsigned char *blocks[BLOCKS];
    unsigned char *fillers[BLOCKS / 2];

    for (int i = 0; i < BLOCKS; i++) {
        blocks[i] = malloc(CHUNK);
        check(blocks[i] != NULL, "initial chunk");

        if (blocks[i] != NULL)
            memset(blocks[i], (unsigned char)(i & 0xFF), CHUNK);
    }

    for (int i = 0; i < BLOCKS; i += 2)
        free(blocks[i]);

    /* Every freed hole is exactly one chunk, so these allocations must fit
     * without growing the heap. */
    for (int i = 0; i < BLOCKS / 2; i++) {
        fillers[i] = malloc(CHUNK);
        check(fillers[i] != NULL, "hole reuse");
    }

    for (int i = 1; i < BLOCKS; i += 2) {
        unsigned char pattern = (unsigned char)(i & 0xFF);
        int intact = 1;

        for (size_t j = 0; j < CHUNK; j++) {
            if (blocks[i][j] != pattern) {
                intact = 0;
                break;
            }
        }

        check(intact, "survivor intact");
    }

    for (int i = 0; i < BLOCKS / 2; i++)
        free(fillers[i]);

    for (int i = 1; i < BLOCKS; i += 2)
        free(blocks[i]);

    /* With every block released, the free list must have collapsed into one
     * region large enough for this allocation. */
    size_t big_size = (size_t)BLOCKS * CHUNK - 65536u;
    unsigned char *big = malloc(big_size);

    check(big != NULL, "coalesced heap holds one large block");

    if (big != NULL) {
        memset(big, 0xC3, big_size);
        check(big[0] == 0xC3 && big[big_size - 1] == 0xC3,
              "large block is writable");
        free(big);
    }

    /* Split a large free block and use the remainder. */
    unsigned char *split = malloc(1024u * 1024u);

    check(split != NULL, "one MiB allocation");

    if (split != NULL)
        free(split);

    unsigned char *small = malloc(16);
    unsigned char *half = malloc(512u * 1024u);

    check(small != NULL, "small allocation after split");
    check(half != NULL, "half MiB allocation after split");

    if (small != NULL)
        free(small);

    if (half != NULL)
        free(half);

    printf("HEAPFRAG: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
