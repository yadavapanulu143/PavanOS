/* ECHO: prints its arguments, or echoes one line from the console. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    if (argc > 1) {
        for (int i = 1; i < argc; i++) {
            if (i > 1)
                putchar(' ');

            fputs(argv[i], stdout);
        }

        putchar('\n');
        return 0;
    }

    puts("ECHO: type a line, end with Enter");

    char line[64];
    long got = ugets(line, sizeof(line));

    if (got < 0) {
        printf("ECHO: read failed: %s\n", uerrstr(got));
        return 1;
    }

    printf("%s\n", line);
    puts("ECHO: done");
    return 0;
}
