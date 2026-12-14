/* STRINGTEST: exercise the user-space string library. */

#include <uapp.h>

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("STRINGTEST: FAIL %s\n", name);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    check(strlen("") == 0, "strlen empty");
    check(strlen(NULL) == 0, "strlen null");
    check(strlen("abc") == 3, "strlen text");
    check(strnlen("abcdef", 3) == 3, "strnlen bound");
    check(strnlen("abc", 10) == 3, "strnlen short");

    check(strcmp("abc", "abc") == 0, "strcmp equal");
    check(strcmp("abc", "abd") < 0, "strcmp less");
    check(strcmp("abd", "abc") > 0, "strcmp greater");
    check(strcmp(NULL, "") == 0, "strcmp null");
    check(strncmp("abcdef", "abcxyz", 3) == 0, "strncmp prefix");
    check(strncmp("abcdef", "abcxyz", 4) != 0, "strncmp difference");
    check(strncmp("abc", "abd", 0) == 0, "strncmp zero");
    check(strcasecmp("Hello", "hELLO") == 0, "strcasecmp equal");
    check(strcasecmp("Hello", "hellp") < 0, "strcasecmp less");
    check(strncasecmp("HELLO", "help", 3) == 0, "strncasecmp prefix");

    char buffer[32];

    check(strcpy(buffer, "copy") == buffer && strcmp(buffer, "copy") == 0,
          "strcpy");

    memset(buffer, 0x7F, sizeof(buffer));
    strncpy(buffer, "ab", 5);
    check(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 0 &&
          buffer[3] == 0 && buffer[4] == 0, "strncpy pads");

    strncpy(buffer, "abcdef", 3);
    check(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 'c',
          "strncpy truncates");

    strcpy(buffer, "one");
    strcat(buffer, " two");
    check(strcmp(buffer, "one two") == 0, "strcat");

    strcpy(buffer, "one");
    strncat(buffer, " two three", 4);
    check(strcmp(buffer, "one two") == 0, "strncat bound");

    check(strchr("abcabc", 'b') != NULL && *strchr("abcabc", 'b') == 'b',
          "strchr");
    check(strchr("abc", 'z') == NULL, "strchr missing");
    check(strrchr("abcabc", 'b') == strrchr("abcabc", 'b') &&
          strrchr("abcabc", 'b') > strchr("abcabc", 'b'), "strrchr last");
    check(strchr("abc", '\0') != NULL && *strchr("abc", '\0') == '\0',
          "strchr terminator");

    check(strstr("hello world", "world") != NULL, "strstr");
    check(strstr("hello", "") != NULL, "strstr empty");
    check(strstr("hello", "xyz") == NULL, "strstr missing");

    char text[] = "alpha,beta,,gamma";
    char *save = NULL;
    char *token = strtok_r(text, ",", &save);
    check(token != NULL && strcmp(token, "alpha") == 0, "strtok first");
    token = strtok_r(NULL, ",", &save);
    check(token != NULL && strcmp(token, "beta") == 0, "strtok second");
    token = strtok_r(NULL, ",", &save);
    check(token != NULL && strcmp(token, "gamma") == 0, "strtok skips empty");
    check(strtok_r(NULL, ",", &save) == NULL, "strtok end");

    char left[] = "1 2";
    char right[] = "a-b";
    char *left_save = NULL;
    char *right_save = NULL;
    char *l1 = strtok_r(left, " ", &left_save);
    char *r1 = strtok_r(right, "-", &right_save);
    char *l2 = strtok_r(NULL, " ", &left_save);
    char *r2 = strtok_r(NULL, "-", &right_save);
    check(l1 && l2 && r1 && r2 && strcmp(l1, "1") == 0 &&
          strcmp(l2, "2") == 0 && strcmp(r1, "a") == 0 &&
          strcmp(r2, "b") == 0, "strtok interleaved");

    char digits[24];
    check(strcmp(itoa(-1234, digits), "-1234") == 0, "itoa negative");
    check(strcmp(utoa(4294967295ul, digits), "4294967295") == 0, "utoa");
    check(atoi("  -42xyz") == -42, "atoi");
    check(atoi("999999999999") == 2147483647, "atoi saturates");

    printf("STRINGTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
