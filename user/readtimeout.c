/* READTIMEOUT: timed reads, repeated timeouts and an event wake. */

#include <uapp.h>

static int expect_timeout(int which, unsigned long milliseconds)
{
    int got = getchar_timeout(milliseconds);

    if (got == -SYS_EAGAIN) {
        printf("READTIMEOUT: timeout %d after %lu ms\n", which,
               milliseconds);
        return 0;
    }

    if (got >= 0)
        printf("READTIMEOUT: timeout %d got '%c'\n", which, got);
    else
        printf("READTIMEOUT: timeout %d failed: %s\n", which, uerrstr(got));

    return 1;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    puts("READTIMEOUT: starting");

    int failures = expect_timeout(1, 300);

    failures += expect_timeout(2, 300);

    printf("READTIMEOUT: waiting up to 2000 ms for a key\n");

    int key = getchar_timeout(2000);

    if (key >= 0)
        printf("READTIMEOUT: got key '%c'\n", key);
    else {
        printf("READTIMEOUT: key read failed: %s\n", uerrstr(key));
        failures++;
    }

    puts("READTIMEOUT: waiting for a line");

    char line[64];
    long got = ugets(line, sizeof(line));

    if (got < 0) {
        printf("READTIMEOUT: line failed: %s\n", uerrstr(got));
        failures++;
    } else {
        printf("READTIMEOUT: line is '%s'\n", line);
    }

    printf("READTIMEOUT: %d failed\n", failures);
    return failures != 0;
}
