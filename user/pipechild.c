/* PIPECHILD: read stdin until EOF and report the byte count. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    char buffer[128];
    long total = 0;

    for (;;) {
        long got = sys_read(buffer, sizeof(buffer));

        if (got < 0) {
            printf("PIPECHILD: read error %ld\n", got);
            return 1;
        }

        if (got == 0)
            break;

        total += got;
    }

    printf("PIPECHILD: read %ld bytes\n", total);
    return 0;
}
