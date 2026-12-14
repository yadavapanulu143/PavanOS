/* HEAPFAIL: refusal paths, heap exhaustion and recovery. */

#include <uapp.h>

#define BLOCK_SIZE (64u * 1024u)
#define MAX_BLOCKS 300

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("HEAPFAIL: FAIL %s\n", name);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    check(malloc((size_t)-1) == NULL, "overflow sized malloc");
    check(malloc((size_t)-1 / 2) == NULL, "impossible malloc");
    check(calloc((size_t)-1 / 2, 4) == NULL, "overflow sized calloc");
    check(aligned_alloc(3, 64) == NULL, "unaligned alignment refused");
    check(aligned_alloc(64, 0) == NULL, "zero sized aligned_alloc");

    void *blocks[MAX_BLOCKS];
    int allocated = 0;

    while (allocated < MAX_BLOCKS) {
        void *block = malloc(BLOCK_SIZE);

        if (block == NULL)
            break;

        memset(block, 0x6B, BLOCK_SIZE);
        blocks[allocated++] = block;
    }

    check(allocated > 0, "some blocks fit");
    check(allocated < MAX_BLOCKS, "heap eventually reports exhaustion");

    for (int i = 0; i < allocated; i++)
        free(blocks[i]);

    void *recovered = malloc(BLOCK_SIZE);

    check(recovered != NULL, "heap recovers after every block is freed");

    if (recovered != NULL)
        free(recovered);

    unsigned char *guard = malloc(128);

    check(guard != NULL, "guard allocation");

    if (guard != NULL) {
        memset(guard, 0x7E, 128);

        void *failed = realloc(guard, (size_t)-1);

        check(failed == NULL, "oversized realloc fails");
        check(guard[0] == 0x7E && guard[127] == 0x7E,
              "failed realloc preserves the block");
        free(guard);
    }

    printf("HEAPFAIL: exhausted after %d blocks, recovered, %d checks, "
           "%d failed\n", allocated, checks, failures);
    return failures != 0;
}
