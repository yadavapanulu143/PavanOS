/* Host tests for the ring 3 memory library (user/lib/memory.c). */

#include <umemory.h>

#include <stdio.h>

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

static void test_copy(void)
{
    unsigned char source[1024];
    unsigned char target[1040];

    for (int i = 0; i < 1024; i++)
        source[i] = (unsigned char)(i * 7 + 3);

    for (int i = 0; i < 1040; i++)
        target[i] = 0xA5;

    CHECK(memcpy(target, source, sizeof(source)) == target);
    CHECK(memcmp(target, source, sizeof(source)) == 0);
    CHECK(target[1024] == 0xA5);
    CHECK(target[1039] == 0xA5);

    CHECK(memcpy(NULL, NULL, 0) == NULL);
    CHECK(memcpy(target, source, 0) == target);
    CHECK(memcmp(target, source, 0) == 0);

    CHECK(memcmp(NULL, NULL, 0) == 0);
    CHECK(memcmp(NULL, source, 4) < 0);
    CHECK(memcmp(source, NULL, 4) > 0);
}

static void test_move(void)
{
    unsigned char buffer[16];

    for (int i = 0; i < 16; i++)
        buffer[i] = (unsigned char)i;

    memmove(buffer + 2, buffer, 4);
    CHECK(buffer[0] == 0 && buffer[1] == 1);
    CHECK(buffer[2] == 0 && buffer[3] == 1 && buffer[4] == 2 &&
          buffer[5] == 3);
    CHECK(buffer[6] == 6);

    for (int i = 0; i < 16; i++)
        buffer[i] = (unsigned char)i;

    memmove(buffer, buffer + 2, 4);
    CHECK(buffer[0] == 2 && buffer[1] == 3 && buffer[2] == 4 &&
          buffer[3] == 5);
    CHECK(buffer[4] == 4);
    CHECK(buffer[5] == 5);

    for (int i = 0; i < 16; i++)
        buffer[i] = (unsigned char)i;

    CHECK(memmove(buffer, buffer, 8) == buffer);
    CHECK(buffer[0] == 0 && buffer[7] == 7);

    CHECK(memmove(NULL, NULL, 0) == NULL);
    CHECK(memmove(buffer, buffer, 0) == buffer);
}

static void test_fill(void)
{
    unsigned char buffer[64];

    for (int i = 0; i < 64; i++)
        buffer[i] = 0x11;

    CHECK(memset(buffer, 0, 16) == buffer);

    for (int i = 0; i < 16; i++)
        CHECK(buffer[i] == 0);

    CHECK(buffer[16] == 0x11);
    CHECK(buffer[63] == 0x11);

    memset(buffer, 0x5A, 64);

    for (int i = 0; i < 64; i++)
        CHECK(buffer[i] == 0x5A);

    CHECK(memset(NULL, 0, 0) == NULL);
    CHECK(memset(buffer, 0x7F, 0) == buffer);
    CHECK(buffer[0] == 0x5A);
}

static void test_search(void)
{
    const char *text = "the needle is here";

    CHECK(memchr(text, 'n', 17) == text + 4);
    CHECK(memchr(text, 'e', 17) == text + 2);
    CHECK(memchr(text, 'h', 17) == text + 1);
    CHECK(memchr(text, 'z', 17) == NULL);
    CHECK(memchr(text, 'n', 4) == NULL);
    CHECK(memchr(text, 'e', 0) == NULL);
    CHECK(memchr(NULL, 'a', 4) == NULL);
    CHECK(memchr("abc", '\0', 4) != NULL);
}

int main(void)
{
    test_copy();
    test_move();
    test_fill();
    test_search();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
