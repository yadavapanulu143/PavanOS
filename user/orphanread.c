/* ORPHANREAD: the parent exits while its child is blocked in SYS_READ. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    long child = uspawn("BLOCKREAD", NULL);

    if (child < 0) {
        printf("ORPHANREAD: spawn failed: %s\n", uerrstr(child));
        return 1;
    }

    printf("ORPHANREAD: child %ld started, parent exiting\n", child);
    return 0;
}
