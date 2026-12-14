/* Host-side unit tests for the shell command line tokenizer. */

#include <shell_parse.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

static void expect_args(const char *name, const char *input, int count, ...)
{
    char buffer[256];
    struct shell_args args;
    va_list list;

    snprintf(buffer, sizeof(buffer), "%s", input);
    int parsed = shell_parse(buffer, &args);

    checks++;
    if (parsed != count) {
        printf("FAIL %-38s parsed %d args, expected %d\n", name, parsed, count);
        failures++;
        return;
    }

    va_start(list, count);
    for (int i = 0; i < count; i++) {
        const char *expected = va_arg(list, const char *);
        if (strcmp(args.argv[i], expected) != 0) {
            printf("FAIL %-38s argv[%d]='%s', expected '%s'\n", name, i,
                   args.argv[i], expected);
            failures++;
        }
    }
    va_end(list);
}

static void test_basic(void)
{
    expect_args("single command", "DIR", 1, "DIR");
    expect_args("extra whitespace", "  echo   hello   world  ", 3, "echo", "hello", "world");
    expect_args("tab separators", "cd\twindows", 2, "cd", "windows");
    expect_args("empty line", "", 0);
    expect_args("only spaces", "     ", 0);
    expect_args("only tabs", "\t\t", 0);
}

static void test_quotes(void)
{
    expect_args("quoted argument", "echo \"hello world\"", 2, "echo", "hello world");
    expect_args("quoted keeps spaces", "echo \"  padded  \"", 2, "echo", "  padded  ");
    expect_args("quoted concatenation", "echo \"a b\"c", 2, "echo", "a bc");
    expect_args("unterminated quote", "echo \"abc", 2, "echo", "abc");
    expect_args("quoted empty token", "echo \"\"", 2, "echo", "");
    expect_args("multiple quoted args", "cd \"my docs\" \"sub dir\"", 3, "cd", "my docs", "sub dir");
}

static void test_redirection(void)
{
    expect_args("redirect token", "echo hi > OUT.TXT", 4, "echo", "hi", ">", "OUT.TXT");
    expect_args("append token", "echo hi >> OUT.TXT", 4, "echo", "hi", ">>", "OUT.TXT");
    expect_args("redirect without spaces", "echo hi>OUT.TXT", 4, "echo", "hi", ">", "OUT.TXT");
    expect_args("append without spaces", "echo hi>>OUT.TXT", 4, "echo", "hi", ">>", "OUT.TXT");
    expect_args("leading redirect", "> OUT.TXT", 2, ">", "OUT.TXT");
    expect_args("quoted redirect is literal", "echo \"a>b\"", 2, "echo", "a>b");
    expect_args("multiple redirects", "echo a > b > c", 6, "echo", "a", ">", "b", ">", "c");
}

static void test_pipeline(void)
{
    expect_args("pipe token", "DIR | FIND TEST", 4, "DIR", "|", "FIND", "TEST");
    expect_args("pipe without spaces", "DIR|FIND", 3, "DIR", "|", "FIND");
    expect_args("quoted pipe is literal", "echo \"a|b\"", 2, "echo", "a|b");
    expect_args("pipe with redirect", "echo hi | find hi > OUT", 7,
                "echo", "hi", "|", "find", "hi", ">", "OUT");
}

static void test_limits(void)
{
    char buffer[256];
    struct shell_args args;

    snprintf(buffer, sizeof(buffer), "a b c d e f g h i j k l m n o p q r s t");
    int parsed = shell_parse(buffer, &args);

    checks++;
    if (parsed != SHELL_MAX_ARGS) {
        printf("FAIL %-38s parsed %d args, expected %d\n", "argument limit",
               parsed, SHELL_MAX_ARGS);
        failures++;
    }

    checks++;
    if (strcmp(args.argv[0], "a") != 0) {
        printf("FAIL %-38s first argument changed\n", "argument limit");
        failures++;
    }
}

int main(void)
{
    test_basic();
    test_quotes();
    test_redirection();
    test_pipeline();
    test_limits();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
