/* Host tests for the ring 3 string library (user/lib/string.c). */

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

static void test_lengths(void)
{
    char text[4096];

    CHECK(strlen("") == 0);
    CHECK(strlen(NULL) == 0);
    CHECK(strlen("abc") == 3);

    for (int i = 0; i < 4095; i++)
        text[i] = 'x';

    text[4095] = '\0';
    CHECK(strlen(text) == 4095);
    CHECK(strnlen(text, 10) == 10);
    CHECK(strnlen(text, 5000) == 4095);
    CHECK(strnlen(NULL, 10) == 0);
    CHECK(strnlen("abc", 0) == 0);
}

static void test_compare(void)
{
    CHECK(strcmp("abc", "abc") == 0);
    CHECK(strcmp("abc", "abd") < 0);
    CHECK(strcmp("abd", "abc") > 0);
    CHECK(strcmp("ab", "abc") < 0);
    CHECK(strcmp("abc", "ab") > 0);
    CHECK(strcmp("", "") == 0);
    CHECK(strcmp(NULL, "") == 0);
    CHECK(strcmp(NULL, NULL) == 0);
    CHECK(strcmp("\xFF", "\x01") > 0);

    CHECK(strncmp("abcdef", "abcxyz", 3) == 0);
    CHECK(strncmp("abcdef", "abcxyz", 4) < 0);
    CHECK(strncmp("abc", "abd", 0) == 0);
    CHECK(strncmp(NULL, "", 4) == 0);
    CHECK(strncmp("abc", "abc", 10) == 0);

    CHECK(strcasecmp("Hello", "hELLO") == 0);
    CHECK(strcasecmp("abc", "abd") < 0);
    CHECK(strcasecmp(NULL, "") == 0);
    CHECK(strcasecmp("Z", "a") > 0);

    CHECK(strncasecmp("HELLO", "help", 3) == 0);
    CHECK(strncasecmp("HELLO", "help", 4) != 0);
    CHECK(strncasecmp("abc", "abd", 0) == 0);
}

static void test_copy(void)
{
    char buffer[32];

    CHECK(strcpy(buffer, "copy") == buffer);
    CHECK(strcmp(buffer, "copy") == 0);
    CHECK(strcpy(buffer, NULL) == buffer);
    CHECK(buffer[0] == '\0');

    for (int i = 0; i < 32; i++)
        buffer[i] = 0x7F;

    strncpy(buffer, "ab", 5);
    CHECK(buffer[0] == 'a' && buffer[1] == 'b');
    CHECK(buffer[2] == 0 && buffer[3] == 0 && buffer[4] == 0);
    CHECK(buffer[5] == 0x7F);

    buffer[3] = 0x7F;
    strncpy(buffer, "abcdef", 3);
    CHECK(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 'c');
    CHECK(buffer[3] == 0x7F);

    CHECK(strncpy(buffer, "ignored", 0) == buffer);

    CHECK(strcat(strcpy(buffer, "one"), " two") == buffer);
    CHECK(strcmp(buffer, "one two") == 0);

    strcpy(buffer, "one");
    strncat(buffer, " two three", 4);
    CHECK(strcmp(buffer, "one two") == 0);
    CHECK(buffer[7] == '\0');
    CHECK(buffer[8] == 0x7F);

    CHECK(strcat(buffer, NULL) == buffer);
    CHECK(strcmp(buffer, "one two") == 0);
}

static void test_search(void)
{
    CHECK(strchr("abcabc", 'b') != NULL);
    CHECK(*strchr("abcabc", 'b') == 'b');
    CHECK(strchr("abc", 'z') == NULL);
    CHECK(strchr(NULL, 'a') == NULL);
    CHECK(strchr("abc", '\0') != NULL);
    CHECK(*strchr("abc", '\0') == '\0');

    char letters[] = "abcabc";

    CHECK(strrchr(letters, 'b') > strchr(letters, 'b'));
    CHECK(strrchr("abc", 'z') == NULL);
    CHECK(strrchr("abc", '\0') != NULL);

    CHECK(strstr("hello world", "world") != NULL);
    CHECK(strstr("hello world", "hello") != NULL);
    CHECK(strstr("hello", "") != NULL);
    CHECK(strstr("hello", "xyz") == NULL);
    CHECK(strstr(NULL, "x") == NULL);
    CHECK(strstr("hello", NULL) == NULL);
    CHECK(strstr("aaa", "aa") != NULL);
}

static void test_tokens(void)
{
    char text[] = "alpha,beta,,gamma";
    char *save = NULL;

    CHECK(strtok_r(text, ",", &save) != NULL);
    CHECK(strcmp(text, "alpha") == 0);
    CHECK(strtok_r(NULL, ",", &save) != NULL);
    CHECK(strcmp(text + 6, "beta") == 0);
    CHECK(strtok_r(NULL, ",", &save) != NULL);
    CHECK(strcmp(text + 12, "gamma") == 0);
    CHECK(strtok_r(NULL, ",", &save) == NULL);

    char spaces[] = "   ";
    save = NULL;
    CHECK(strtok_r(spaces, " ", &save) == NULL);

    CHECK(strtok_r(NULL, ",", NULL) == NULL);
    CHECK(strtok_r(text, NULL, &save) == NULL);

    char left[] = "1 2";
    char right[] = "a-b";
    char *left_save = NULL;
    char *right_save = NULL;

    char *l1 = strtok_r(left, " ", &left_save);
    char *r1 = strtok_r(right, "-", &right_save);
    char *l2 = strtok_r(NULL, " ", &left_save);
    char *r2 = strtok_r(NULL, "-", &right_save);

    CHECK(l1 != NULL && strcmp(l1, "1") == 0);
    CHECK(l2 != NULL && strcmp(l2, "2") == 0);
    CHECK(r1 != NULL && strcmp(r1, "a") == 0);
    CHECK(r2 != NULL && strcmp(r2, "b") == 0);
    CHECK(strtok_r(NULL, " ", &left_save) == NULL);
    CHECK(strtok_r(NULL, "-", &right_save) == NULL);
}

int main(void)
{
    test_lengths();
    test_compare();
    test_copy();
    test_search();
    test_tokens();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
