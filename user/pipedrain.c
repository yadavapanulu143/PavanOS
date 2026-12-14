/* PIPEDRAIN: drain stdin and report the total number of bytes. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    char buffer[256];
    long total = 0;

    for (;;) {
        long got = sys_read(buffer, sizeof(buffer));

        if (got < 0) {
            printf("PIPEDRAIN: error %ld\n", got);
            return 1;
        }

        if (got == 0)
            break;

        total += got;
    }

    printf("PIPEDRAIN: %ld bytes\n", total);
    return 0;
}
