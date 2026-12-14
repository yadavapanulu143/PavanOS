/* BLOCKREAD: block in SYS_READ until a line arrives. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    printf("BLOCKREAD: pid %ld waiting for a line\n", ugetpid());

    char line[64];
    long got = ugets(line, sizeof(line));

    if (got < 0) {
        printf("BLOCKREAD: read failed: %s\n", uerrstr(got));
        return 1;
    }

    printf("BLOCKREAD: woke with '%s' (%ld bytes)\n", line, got);
    return 0;
}
