/* FILETEST: exercise the file API against the mounted volume. */

#include <uapp.h>

static int checks;
static int failures;

static void check(int condition, const char *name)
{
    checks++;

    if (!condition) {
        failures++;
        printf("FILETEST: FAIL %s\n", name);
    }
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    const char *path = "LIBTEST.TXT";
    struct user_stat status;

    remove(path);   /* a file left by an earlier boot */

    FILE *file = fopen(path, "w");

    if (file == NULL) {
        printf("FILETEST: cannot create %s: %s\n", path,
               uerrstr(ufile_errno()));
        return 1;
    }

    check(fputs("first line\n", file) == 0, "fputs first");
    check(fputc('X', file) == 'X', "fputc");
    check(fputs("second line\n", file) == 0, "fputs second");
    check(ftell(file) == 24, "ftell after writes");
    check(fclose(file) == 0, "fclose write");

    check(ustat(path, &status) == 0, "stat");
    check(status.size == 24, "stat size");
    check(status.type == USER_TYPE_FILE, "stat type");

    file = fopen(path, "r");
    check(file != NULL, "fopen read");
    check(ufile_errno() == 0, "errno cleared");

    char line[64];

    check(fgets(line, sizeof(line), file) != NULL &&
          strcmp(line, "first line\n") == 0, "fgets first");
    check(fgets(line, sizeof(line), file) != NULL &&
          strcmp(line, "Xsecond line\n") == 0, "fgets second");
    check(fgets(line, sizeof(line), file) == NULL && feof(file), "fgets eof");
    check(ftell(file) == 24, "ftell after reads");
    check(fclose(file) == 0, "fclose read");

    file = fopen(path, "a");
    check(file != NULL, "fopen append");
    check(ftell(file) == 24, "append starts at end");
    check(fputs("third line\n", file) == 0, "append write");
    fclose(file);
    check(ustat(path, &status) == 0 && status.size == 35, "append size");

    file = fopen(path, "w");
    check(file != NULL, "fopen truncate");
    check(fputs("short\n", file) == 0, "truncate write");
    fclose(file);
    check(ustat(path, &status) == 0 && status.size == 6, "truncate size");

    file = fopen(path, "r");
    int count = 0;

    while (fgetc(file) != EOF)
        count++;

    check(count == 6, "fgetc count");
    check(feof(file), "feof after read");
    check(ferror(file) == 0, "ferror clean");
    check(fputc('z', file) == EOF && ufile_errno() == -SYS_EBADF,
          "write on a read stream");
    fclose(file);

    check(fopen("NOSUCH.TXT", "r") == NULL, "missing open");
    check(ufile_errno() == -SYS_ENOENT, "missing errno");
    check(fopen(path, "q") == NULL && ufile_errno() == -SYS_EINVAL,
          "bad mode");
    check(remove("NOSUCH.TXT") != 0 && ufile_errno() == -SYS_ENOENT,
          "remove missing");

    UDIR *dir = opendir("\\");
    check(dir != NULL, "opendir root");

    int found = 0;
    struct user_dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (strcasecmp(entry->name, "LIBTEST.TXT") == 0)
            found = 1;
    }

    check(found, "readdir finds the file");
    check(closedir(dir) == 0, "closedir");

    check(remove(path) == 0, "remove");
    check(ustat(path, &status) != 0 && ufile_errno() == -SYS_ENOENT,
          "stat after remove");

    printf("FILETEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
