/* SCHEDWAIT: a child keeps running while the parent blocks on input. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    long child = uspawn("SLEEPER", NULL);

    if (child < 0) {
        printf("SCHEDWAIT: spawn failed: %s\n", uerrstr(child));
        return 1;
    }

    printf("SCHEDWAIT: child %ld started, blocking on input\n", child);

    char line[32];
    long got = ugets(line, sizeof(line));

    if (got < 0) {
        printf("SCHEDWAIT: read failed: %s\n", uerrstr(got));
        return 1;
    }

    printf("SCHEDWAIT: woke with '%s'\n", line);

    int status = -1;
    long waited = uwaitpid(child, &status, 0);

    if (waited != child)
        printf("SCHEDWAIT: wait returned %ld\n", waited);
    else
        printf("SCHEDWAIT: child %ld exited %d\n", child, status);

    puts("SCHEDWAIT: done");
    return waited == child ? 0 : 1;
}
