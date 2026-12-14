/* PIPEIDLE: block forever on an empty pipe so KILL can prove cleanup. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    int fds[2];

    if (upipe(fds) != 0) {
        printf("PIPEIDLE: upipe failed\n");
        return 1;
    }

    printf("PIPEIDLE: pid %ld waiting\n", ugetpid());

    char byte;
    long got = pipe_read(fds[0], &byte, 1);

    printf("PIPEIDLE: unexpectedly woke with %ld\n", got);
    pipe_close(fds[0]);
    pipe_close(fds[1]);
    return 1;
}
