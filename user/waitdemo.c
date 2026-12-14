/* WAITDEMO: repeated blocking reads plus zero-length and bad-buffer probes. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    char c = 0;
    long zero = sys_read(&c, 0);

    printf("WAITDEMO: zero-length read returned %ld\n", zero);

    long bad = sys_read((char *)0x1000, 1);

    printf("WAITDEMO: bad buffer returned %ld (%s)\n", bad, uerrstr(bad));

    for (int i = 1; i <= 2; i++) {
        printf("WAITDEMO: waiting for line %d\n", i);

        char line[48];
        long got = ugets(line, sizeof(line));

        if (got < 0) {
            printf("WAITDEMO: read failed: %s\n", uerrstr(got));
            return 1;
        }

        printf("WAITDEMO: line %d is '%s'\n", i, line);
    }

    puts("WAITDEMO: done");
    return 0;
}
