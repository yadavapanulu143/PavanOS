/* FORMATTEST: exercise snprintf formatting, width and truncation. */

#include <uapp.h>

static int checks;
static int failures;

/* Defeat compile-time format checking for the deliberate error cases. */
static const char *null_string(void)
{
    volatile long zero = 0;

    return (const char *)zero;
}

static void expect(const char *name, const char *got, const char *want)
{
    checks++;

    if (strcmp(got, want) != 0) {
        failures++;
        printf("FORMATTEST: FAIL %s got '%s' want '%s'\n", name, got, want);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    char buffer[64];
    int length;

    snprintf(buffer, sizeof(buffer), "%s", "text");
    expect("string", buffer, "text");

    snprintf(buffer, sizeof(buffer), "%c%c", 'o', 'k');
    expect("char", buffer, "ok");

    snprintf(buffer, sizeof(buffer), "%d %i", -7, 42);
    expect("signed", buffer, "-7 42");

    snprintf(buffer, sizeof(buffer), "%u", 4000000000u);
    expect("unsigned", buffer, "4000000000");

    snprintf(buffer, sizeof(buffer), "%x %X", 0xBEEFu, 0xBEEFu);
    expect("hex", buffer, "beef BEEF");

    snprintf(buffer, sizeof(buffer), "%p", (void *)0);
    expect("null pointer", buffer, "0x0");

    snprintf(buffer, sizeof(buffer), "100%%");
    expect("percent", buffer, "100%");

    snprintf(buffer, sizeof(buffer), "[%5d][%-5d][%05d]", 42, 42, 42);
    expect("width", buffer, "[   42][42   ][00042]");

    snprintf(buffer, sizeof(buffer), "[%.3s][%6.3s]", "abcdef", "abcdef");
    expect("precision", buffer, "[abc][   abc]");

    snprintf(buffer, sizeof(buffer), "[%*d]", 6, 7);
    expect("star width", buffer, "[     7]");

    snprintf(buffer, sizeof(buffer), "%s", null_string());
    expect("null string", buffer, "(null)");

    const char *unknown = "%q";
    snprintf(buffer, sizeof(buffer), unknown);
    expect("unknown conversion", buffer, "%q");

    const char *trailing = "tail%";
    snprintf(buffer, sizeof(buffer), trailing);
    expect("lone percent", buffer, "tail%");

    length = snprintf(buffer, 4, "%s", "abcdef");
    checks++;
    if (length != 6 || strcmp(buffer, "abc") != 0) {
        failures++;
        printf("FORMATTEST: FAIL truncation len %d text '%s'\n", length,
               buffer);
    }

    length = snprintf(buffer, 1, "%s", "abcdef");

    checks++;
    if (length != 6 || buffer[0] != '\0') {
        failures++;
        printf("FORMATTEST: FAIL size 1 len %d\n", length);
    }

    length = snprintf(NULL, 0, "%d", 12345);

    checks++;
    if (length != 5) {
        failures++;
        printf("FORMATTEST: FAIL null buffer len %d\n", length);
    }

    snprintf(buffer, sizeof(buffer), "%ld", -2147483648L);
    expect("long", buffer, "-2147483648");

    char big[600];
    char fill[513];

    memset(fill, 'x', 512);
    fill[512] = '\0';
    snprintf(big, sizeof(big), "%s", fill);
    expect("long string", big, fill);

    printf("FORMATTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
