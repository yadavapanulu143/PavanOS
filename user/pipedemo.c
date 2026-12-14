/* PIPEDEMO: basic pipe creation, duplication, EOF and error handling. */

#include <uapp.h>

static int failures;

static void check(const char *name, int ok)
{
    printf("PIPEDEMO: %s %s\n", name, ok ? "ok" : "FAILED");

    if (!ok)
        failures++;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    int fds[2];

    if (upipe(fds) != 0) {
        printf("PIPEDEMO: upipe failed\n");
        return 1;
    }

    check("read descriptor", fds[0] >= 0);
    check("write descriptor", fds[1] >= 0);
    check("distinct descriptors", fds[0] != fds[1]);

    char text[] = "hello pipe";
    long wrote = pipe_write(fds[1], text, sizeof(text) - 1);

    check("write", wrote == (long)(sizeof(text) - 1));

    char buffer[32];
    long got = pipe_read(fds[0], buffer, sizeof(buffer));

    check("read", got == (long)(sizeof(text) - 1));
    check("data", memcmp(buffer, text, sizeof(text) - 1) == 0);

    int duplicate = pipe_dup(fds[1]);

    check("dup", duplicate >= 0);
    check("close original writer", pipe_close(fds[1]) == 0);
    check("write through duplicate",
          pipe_write(duplicate, "X", 1) == 1);
    check("read duplicate data",
          pipe_read(fds[0], buffer, 1) == 1 && buffer[0] == 'X');
    check("close duplicate", pipe_close(duplicate) == 0);

    check("EOF after last writer", pipe_read(fds[0], buffer, 1) == 0);
    check("close reader", pipe_close(fds[0]) == 0);

    printf("PIPEDEMO: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
