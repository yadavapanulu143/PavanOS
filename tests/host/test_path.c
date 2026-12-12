/* Host-side unit tests for path resolution (CD .., CD \, relative paths). */

#include <path.h>

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

static void expect_path(const char *name, const char *cwd, const char *path,
                        const char *expected)
{
    char resolved[PATH_MAX_LEN];

    checks++;
    if (!path_resolve(cwd, path, resolved, sizeof(resolved))) {
        printf("FAIL %-40s resolve failed\n", name);
        failures++;
        return;
    }

    if (strcmp(resolved, expected) != 0) {
        printf("FAIL %-40s got '%s', expected '%s'\n", name, resolved, expected);
        failures++;
    }
}

static void expect_failure(const char *name, const char *cwd, const char *path,
                           size_t out_size)
{
    char resolved[PATH_MAX_LEN];

    checks++;
    if (path_resolve(cwd, path, resolved, out_size)) {
        printf("FAIL %-40s unexpectedly resolved to '%s'\n", name, resolved);
        failures++;
    }
}

static void test_root(void)
{
    expect_path("root stays root", "\\", "..", "\\");
    expect_path("root absolute", "\\", "\\", "\\");
    expect_path("root dot", "\\", ".", "\\");
    expect_path("root empty", "\\", "", "\\");
    expect_path("root slash", "\\", "/", "\\");
}

static void test_relative(void)
{
    expect_path("child of root", "\\", "WINDOWS", "\\WINDOWS");
    expect_path("nested child", "\\WINDOWS", "SYSTEM32", "\\WINDOWS\\SYSTEM32");
    expect_path("parent from nested", "\\WINDOWS\\SYSTEM32", "..", "\\WINDOWS");
    expect_path("parent twice", "\\WINDOWS\\SYSTEM32", "..\\..", "\\");
    expect_path("parent stops at root", "\\WINDOWS", "..\\..\\..", "\\");
    expect_path("dot then child", "\\DOCS", ".\\SUB", "\\DOCS\\SUB");
    expect_path("mixed separators", "\\DOCS", "SUB/INNER", "\\DOCS\\SUB\\INNER");
    expect_path("trailing separator", "\\DOCS", "SUB\\", "\\DOCS\\SUB");
    expect_path("repeated separators", "\\DOCS", "SUB\\\\INNER", "\\DOCS\\SUB\\INNER");
}

static void test_absolute(void)
{
    expect_path("absolute overrides cwd", "\\DOCS", "\\WINDOWS", "\\WINDOWS");
    expect_path("drive prefix", "\\DOCS", "C:\\TEMP", "\\TEMP");
    expect_path("drive prefix relative", "\\DOCS", "C:TEMP", "\\DOCS\\TEMP");
    expect_path("lowercase upper-cased", "\\", "docs", "\\DOCS");
    expect_path("dot-dot absolute", "\\", "\\DOCS\\..\\WINDOWS", "\\WINDOWS");
}

static void test_bounds(void)
{
    char long_path[PATH_MAX_LEN * 2];
    size_t length = 0;

    expect_failure("small output buffer", "\\", "WINDOWS", 4);

    while (length + 2 < sizeof(long_path)) {
        long_path[length++] = 'A';
    }
    long_path[length] = '\0';

    expect_failure("path longer than work buffer", "\\", long_path, PATH_MAX_LEN);
    expect_failure("cwd longer than work buffer", long_path, "X", PATH_MAX_LEN);
}

int main(void)
{
    test_root();
    test_relative();
    test_absolute();
    test_bounds();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
