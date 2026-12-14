/* IPCDEMO: pipe and message queue self-test, including child inheritance. */

#include <uapp.h>

static int failures;

static void check(const char *name, int ok)
{
    printf("IPCDEMO: %s %s\n", name, ok ? "ok" : "FAILED");

    if (!ok)
        failures++;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    int fds[2];

    if (upipe(fds) != 0) {
        printf("IPCDEMO: upipe failed\n");
        return 1;
    }

    const char *child_argv[] = { "PIPECHILD", NULL };
    int seed = fds[0];
    long pid = uspawn_fds("PIPECHILD", child_argv, &seed, 1, fds[0], -1);

    check("spawn pipe child", pid > 0);

    if (pid > 0) {
        pipe_close(fds[0]);
        check("write to child", pipe_write(fds[1], "abc", 3) == 3);
        pipe_close(fds[1]);

        int status = -1;
        check("wait pipe child", uwaitpid(pid, &status, 0) == pid);
        check("pipe child exit", status == 0);
    } else {
        pipe_close(fds[0]);
        pipe_close(fds[1]);
    }

    int queue = mq_create();

    check("mq create", queue >= 0);

    if (queue >= 0) {
        check("mq send", mq_send(queue, "hello", 5) == 0);

        char message[16];
        long got = mq_receive(queue, message, sizeof(message));

        check("mq receive", got == 5 && memcmp(message, "hello", 5) == 0);
        check("mq close", mq_close(queue) == 0);
    }

    printf("IPCDEMO: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
