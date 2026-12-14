/* MEMTEST: exercise the user-space memory library. */

#include <uapp.h>

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("MEMTEST-APP: FAIL %s\n", name);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    unsigned char source[1024];
    unsigned char target[1040];

    for (int i = 0; i < 1024; i++)
        source[i] = (unsigned char)(i * 7 + 3);

    memset(target, 0xA5, sizeof(target));
    memcpy(target, source, sizeof(source));
    check(memcmp(target, source, sizeof(source)) == 0, "memcpy contents");
    check(target[1024] == 0xA5 && target[1039] == 0xA5, "memcpy canary");

    memset(target, 0, sizeof(target));
    check(target[0] == 0 && target[512] == 0 && target[1039] == 0,
          "memset fills");

    memset(target, 0x5A, 17);
    check(target[0] == 0x5A && target[16] == 0x5A && target[17] == 0,
          "memset bound");

    memcpy(target, "abcdef", 6);
    memmove(target + 2, target, 4);
    check(memcmp(target, "ababcd", 6) == 0, "memmove forward overlap");

    memcpy(target, "abcdef", 6);
    memmove(target, target + 2, 4);
    check(memcmp(target, "cdefef", 6) == 0, "memmove backward overlap");

    memcpy(target, "abcdef", 6);
    memmove(target, target, 6);
    check(memcmp(target, "abcdef", 6) == 0, "memmove same pointer");

    check(memcpy(NULL, NULL, 0) == NULL, "memcpy zero length");
    check(memset(NULL, 0, 0) == NULL, "memset zero length");
    check(memcmp("abc", "abc", 3) == 0, "memcmp equal");
    check(memcmp("abc", "abd", 3) < 0, "memcmp less");
    check(memcmp("abd", "abc", 3) > 0, "memcmp greater");
    check(memcmp("abc", "abd", 2) == 0, "memcmp prefix");

    const char *text = "the needle is here";
    check(memchr(text, 'n', 17) == text + 4, "memchr first");
    check(memchr(text, 'e', 17) == text + 2, "memchr early");
    check(memchr(text, 'z', 17) == NULL, "memchr missing");
    check(memchr(text, 'n', 4) == NULL, "memchr bound");

    printf("MEMTEST-APP: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
