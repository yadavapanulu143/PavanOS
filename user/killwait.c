/* KILLWAIT: hold heap pages while blocked in SYS_READ.  The console owner is
 * terminated by the foreground interrupt (Ctrl+C). */

#include <uapp.h>

#define KILLWAIT_BYTES (64u * 1024u)

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    unsigned char *block = malloc(KILLWAIT_BYTES);

    if (block == NULL) {
        puts("KILLWAIT: allocation failed");
        return 1;
    }

    memset(block, 0xA5, KILLWAIT_BYTES);
    printf("KILLWAIT: pid %ld allocated %u bytes and is blocking\n",
           ugetpid(), KILLWAIT_BYTES);

    char line[16];
    long got = ugets(line, sizeof(line));

    printf("KILLWAIT: unexpected read %ld '%s'\n", got, line);
    free(block);
    return 1;
}
