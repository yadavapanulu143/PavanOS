/* Host tests for the ring 3 conversion helpers (user/lib/stdlib.c). */

#include <ustdlib.h>
#include <ustring.h>
#include <user_abi.h>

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

static void test_atoi(void)
{
    CHECK(atoi("0") == 0);
    CHECK(atoi("42") == 42);
    CHECK(atoi("  -42") == -42);
    CHECK(atoi("+7") == 7);
    CHECK(atoi("12abc") == 12);
    CHECK(atoi("abc") == 0);
    CHECK(atoi(NULL) == 0);
    CHECK(atoi("") == 0);
    CHECK(atoi("2147483647") == 2147483647);
    CHECK(atoi("2147483648") == 2147483647);
    CHECK(atoi("-2147483648") == (-2147483647 - 1));
    CHECK(atoi("-99999999999999999999") == (-2147483647 - 1));
}

static void test_strtol(void)
{
    char *end = NULL;

    CHECK(strtol("123", &end, 10) == 123);
    CHECK(end != NULL && *end == '\0');

    CHECK(strtol("  -0x1F", &end, 0) == -31);
    CHECK(strtol("0x10", &end, 16) == 16);
    CHECK(strtol("010", &end, 0) == 8);
    CHECK(strtol("101", &end, 2) == 5);
    CHECK(strtol("z", &end, 36) == 35);
    CHECK(strtol("123abc", &end, 10) == 123);
    CHECK(end != NULL && *end == 'a');

    end = (char *)"unchanged";
    CHECK(strtol("xyz", &end, 10) == 0);
    CHECK(*end == 'x');

    CHECK(strtol("9223372036854775807", &end, 10) == 9223372036854775807L);
    CHECK(strtol("9223372036854775808", &end, 10) == 9223372036854775807L);
    CHECK(strtol("-9223372036854775808", &end, 10)
          == (-9223372036854775807L - 1));

    CHECK(strtol(NULL, &end, 10) == 0);
    CHECK(strtol("10", &end, 1) == 0);
    CHECK(strtol("10", &end, 37) == 0);
}

static void test_strtoul(void)
{
    char *end = NULL;

    CHECK(strtoul("4294967295", &end, 10) == 4294967295ul);
    CHECK(strtoul("ff", &end, 16) == 255);
    CHECK(strtoul("0x20", &end, 0) == 32);
    CHECK(strtoul("-1", &end, 10) == 18446744073709551615ul);
    CHECK(strtoul("", &end, 10) == 0);
}

static void test_itoa(void)
{
    char buffer[24];

    CHECK(strcmp(itoa(0, buffer), "0") == 0);
    CHECK(strcmp(itoa(1234, buffer), "1234") == 0);
    CHECK(strcmp(itoa(-1234, buffer), "-1234") == 0);
    CHECK(strcmp(itoa(9223372036854775807L, buffer),
                 "9223372036854775807") == 0);
    CHECK(strcmp(itoa(-9223372036854775807L - 1, buffer),
                 "-9223372036854775808") == 0);
    CHECK(itoa(1, NULL) == NULL);

    CHECK(strcmp(utoa(0, buffer), "0") == 0);
    CHECK(strcmp(utoa(4294967295ul, buffer), "4294967295") == 0);
    CHECK(strcmp(utoa(18446744073709551615ul, buffer),
                 "18446744073709551615") == 0);
    CHECK(utoa(1, NULL) == NULL);
}

static void test_misc(void)
{
    CHECK(abs(0) == 0);
    CHECK(abs(-7) == 7);
    CHECK(abs(7) == 7);

    CHECK(strcmp(uerrstr(0), "ok") == 0);
    CHECK(strcmp(uerrstr(-SYS_ENOENT), "no such file or directory") == 0);
    CHECK(strcmp(uerrstr(-SYS_EBADF), "bad file descriptor") == 0);
    CHECK(strcmp(uerrstr(-SYS_ENOTSUP), "not supported") == 0);
    CHECK(strcmp(uerrstr(-12345), "unknown error") == 0);
}

int main(void)
{
    test_atoi();
    test_strtol();
    test_strtoul();
    test_itoa();
    test_misc();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
