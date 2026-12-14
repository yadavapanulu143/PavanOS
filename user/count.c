/* COUNT: lines, words and bytes of a file (a small wc). */

#include <uapp.h>

static int is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
           c == '\v' || c == '\f';
}

int uapp_main(int argc, char **argv)
{
    if (argc != 2) {
        puts("Usage: COUNT <file>");
        return 2;
    }

    FILE *file = fopen(argv[1], "r");

    if (file == NULL) {
        printf("COUNT: cannot open %s: %s\n", argv[1],
               uerrstr(ufile_errno()));
        return 1;
    }

    unsigned long lines = 0;
    unsigned long words = 0;
    unsigned long chars = 0;
    int in_word = 0;
    int c;

    while ((c = fgetc(file)) != EOF) {
        chars++;

        if (c == '\n')
            lines++;

        if (is_space(c)) {
            in_word = 0;
        } else if (!in_word) {
            in_word = 1;
            words++;
        }
    }

    int failed = ferror(file);

    if (failed)
        printf("COUNT: read failed: %s\n", uerrstr(ufile_errno()));

    fclose(file);

    if (failed)
        return 1;

    printf("COUNT: %lu lines, %lu words, %lu chars\n", lines, words, chars);
    return 0;
}
