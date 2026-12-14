/* CALLOCTEST: zero initialisation, including a recycled block. */

#include <uapp.h>

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("CALLOCTEST: FAIL %s\n", name);
    }
}

static int all_zero(const unsigned char *memory, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        if (memory[i] != 0)
            return 0;
    }

    return 1;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    check(calloc(0, 8) == NULL, "calloc(0, n) returns NULL");
    check(calloc(8, 0) == NULL, "calloc(n, 0) returns NULL");

    unsigned char *block = calloc(64, 8);

    check(block != NULL, "calloc(64, 8)");
    check(((uintptr_t)block % 16u) == 0, "calloc alignment");
    check(all_zero(block, 512), "calloc zeroes the block");

    memset(block, 0xFF, 512);
    free(block);

    unsigned char *again = calloc(64, 8);

    check(again != NULL, "calloc reuses a block");
    check(all_zero(again, 512), "recycled calloc block is zeroed");
    free(again);

    unsigned char *page = calloc(1, 4096);

    check(page != NULL, "calloc one page");
    check(all_zero(page, 4096), "page is zeroed");
    page[0] = 1;
    page[4095] = 2;
    check(page[0] == 1 && page[4095] == 2, "page is writable");
    free(page);

    check(calloc((size_t)-1, 2) == NULL, "calloc overflow is refused");

    printf("CALLOCTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
