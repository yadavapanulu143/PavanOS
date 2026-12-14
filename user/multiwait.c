/* MULTIWAIT: two blocked readers, one console owner at a time. */

#include <uapp.h>

static int wait_child(long pid)
{
    int status = -1;
    long got = uwaitpid(pid, &status, 0);

    if (got != pid) {
        printf("MULTIWAIT: wait %ld returned %ld (%s)\n", pid, got,
               uerrstr(got));
        return 1;
    }

    printf("MULTIWAIT: child %ld exited %d\n", pid, status);
    return status != 0;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    puts("MULTIWAIT: starting two readers");

    long first = uspawn("BLOCKREAD", NULL);
    long second = uspawn("BLOCKREAD", NULL);

    if (first < 0 || second < 0) {
        printf("MULTIWAIT: spawn failed (%ld, %ld)\n", first, second);
        return 1;
    }

    printf("MULTIWAIT: children %ld and %ld\n", first, second);

    int failures = wait_child(first);

    failures += wait_child(second);
    puts("MULTIWAIT: done");
    return failures != 0;
}
