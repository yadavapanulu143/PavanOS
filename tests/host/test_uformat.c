/* Host tests for the ring 3 formatter (user/lib/format.c). */

#include <ustdio.h>
#include <ustring.h>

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

static const char *null_string(void)
{
    volatile long zero = 0;

    return (const char *)zero;
}

static int same(const char *left, const char *right)
{
    return strcmp(left, right) == 0;
}

static void test_basic(void)
{
    char buffer[128];

    CHECK(snprintf(buffer, sizeof(buffer), "%s", "text") == 4);
    CHECK(same(buffer, "text"));

    CHECK(snprintf(buffer, sizeof(buffer), "%c%c", 'o', 'k') == 2);
    CHECK(same(buffer, "ok"));

    CHECK(snprintf(buffer, sizeof(buffer), "%d %i", -7, 42) == 5);
    CHECK(same(buffer, "-7 42"));

    CHECK(snprintf(buffer, sizeof(buffer), "%u", 4000000000u) == 10);
    CHECK(same(buffer, "4000000000"));

    CHECK(snprintf(buffer, sizeof(buffer), "%x %X", 0xBEEFu, 0xBEEFu) == 9);
    CHECK(same(buffer, "beef BEEF"));

    CHECK(snprintf(buffer, sizeof(buffer), "%p", (void *)0) == 3);
    CHECK(same(buffer, "0x0"));

    CHECK(snprintf(buffer, sizeof(buffer), "100%%") == 4);
    CHECK(same(buffer, "100%"));

    CHECK(snprintf(buffer, sizeof(buffer), "%s", null_string()) == 6);
    CHECK(same(buffer, "(null)"));
}

static void test_width(void)
{
    char buffer[128];

    CHECK(snprintf(buffer, sizeof(buffer), "[%5d][%-5d][%05d]", 42, 42, 42)
          == 21);
    CHECK(same(buffer, "[   42][42   ][00042]"));

    CHECK(snprintf(buffer, sizeof(buffer), "[%8s][%-8s]", "ab", "ab") == 20);
    CHECK(same(buffer, "[      ab][ab      ]"));

    CHECK(snprintf(buffer, sizeof(buffer), "[%*d]", 6, 7) == 8);
    CHECK(same(buffer, "[     7]"));

    CHECK(snprintf(buffer, sizeof(buffer), "[%*d]", -6, 7) == 8);
    CHECK(same(buffer, "[7     ]"));

    CHECK(snprintf(buffer, sizeof(buffer), "[%.3s][%6.3s]", "abcdef",
                   "abcdef") == 13);
    CHECK(same(buffer, "[abc][   abc]"));

    CHECK(snprintf(buffer, sizeof(buffer), "[%.3d][%.0d]", 7, 0) == 7);
    CHECK(same(buffer, "[007][]"));

    CHECK(snprintf(buffer, sizeof(buffer), "[%5c]", 'x') == 7);
    CHECK(same(buffer, "[    x]"));

    char wide[64];

    CHECK(snprintf(wide, sizeof(wide), "%.20d", 7) == 20);
    CHECK(same(wide, "00000000000000000007"));

    const char *mixed = "%012.5d";

    CHECK(snprintf(wide, sizeof(wide), mixed, 42) == 12);
    CHECK(same(wide, "       00042"));
}

static void test_bounds(void)
{
    char buffer[64];

    for (int i = 0; i < 64; i++)
        buffer[i] = 0x7F;

    CHECK(snprintf(buffer, 4, "%s", "abcdef") == 6);
    CHECK(same(buffer, "abc"));
    CHECK(buffer[4] == 0x7F);

    for (int i = 0; i < 64; i++)
        buffer[i] = 0x7F;

    CHECK(snprintf(buffer, 1, "%s", "abcdef") == 6);
    CHECK(buffer[0] == '\0');
    CHECK(buffer[1] == 0x7F);

    CHECK(snprintf(NULL, 0, "%d", 12345) == 5);

    CHECK(snprintf(buffer, sizeof(buffer), "%ld", -2147483648L) == 11);
    CHECK(same(buffer, "-2147483648"));

    CHECK(snprintf(buffer, sizeof(buffer), "%llu", 18446744073709551615ull)
          == 20);
    CHECK(same(buffer, "18446744073709551615"));

    CHECK(snprintf(buffer, sizeof(buffer), "%zu", (size_t)42) == 2);
    CHECK(same(buffer, "42"));
}

static void test_invalid(void)
{
    char buffer[32];
    const char *unknown = "%q";
    const char *trailing = "tail%";

    CHECK(snprintf(buffer, sizeof(buffer), unknown) == 2);
    CHECK(same(buffer, "%q"));

    CHECK(snprintf(buffer, sizeof(buffer), trailing) == 5);
    CHECK(same(buffer, "tail%"));

    const char *lone = "%";

    CHECK(snprintf(buffer, sizeof(buffer), lone) == 1);
    CHECK(same(buffer, "%"));
}

int main(void)
{
    test_basic();
    test_width();
    test_bounds();
    test_invalid();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
