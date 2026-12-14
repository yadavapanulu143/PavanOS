/* REALLOCTEST: growth, shrink, preservation and failure handling. */

#include <uapp.h>

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("REALLOCTEST: FAIL %s\n", name);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    unsigned char *block = malloc(64);

    check(block != NULL, "malloc(64)");

    for (int i = 0; i < 64; i++)
        block[i] = (unsigned char)(i + 1);

    unsigned char *grown = realloc(block, 4096);

    check(grown != NULL, "realloc grows");
    check(((uintptr_t)grown % 16u) == 0, "grown block aligned");

    int preserved = 1;

    for (int i = 0; i < 64; i++) {
        if (grown[i] != (unsigned char)(i + 1))
            preserved = 0;
    }

    check(preserved, "realloc preserves the old contents");

    for (int i = 64; i < 4096; i++)
        grown[i] = (unsigned char)(i & 0xFF);

    unsigned char *shrunk = realloc(grown, 32);

    check(shrunk != NULL, "realloc shrinks");

    preserved = 1;

    for (int i = 0; i < 32; i++) {
        if (shrunk[i] != (unsigned char)(i + 1))
            preserved = 0;
    }

    check(preserved, "shrink preserves the prefix");

    unsigned char *fresh = realloc(NULL, 128);

    check(fresh != NULL, "realloc(NULL, n) allocates");
    memset(fresh, 0x3C, 128);
    check(fresh[0] == 0x3C && fresh[127] == 0x3C, "fresh block writable");

    check(realloc(fresh, 0) == NULL, "realloc(ptr, 0) returns NULL");

    unsigned char *after_zero = malloc(128);

    check(after_zero != NULL, "heap still works after realloc(ptr, 0)");
    free(after_zero);

    unsigned char *guard = malloc(64);

    check(guard != NULL, "guard allocation");
    memset(guard, 0x7E, 64);

    unsigned char *failed = realloc(guard, (size_t)-1);

    check(failed == NULL, "oversized realloc fails");
    check(guard[0] == 0x7E && guard[63] == 0x7E,
          "failed realloc leaves the block intact");

    free(guard);

    printf("REALLOCTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
