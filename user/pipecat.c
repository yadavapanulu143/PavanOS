/* PIPECAT: copy stdin to stdout, one chunk at a time. */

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
            printf("PIPECAT: error %ld\n", got);
            return 1;
        }

        if (got == 0)
            break;

        for (long i = 0; i < got; i++)
            putchar((unsigned char)buffer[i]);

        total += got;
    }

    printf("PIPECAT: %ld bytes\n", total);
    return 0;
}
