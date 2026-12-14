/* IPCFAIL: invalid descriptors, pointers, sizes and broken pipes. */

#include <uapp.h>

static int failures;

static void check(const char *name, int ok, long value)
{
    printf("IPCFAIL: %-22s %ld %s\n", name, value, ok ? "ok" : "FAILED");

    if (!ok)
        failures++;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    char buffer[8];

    check("upipe NULL", upipe(NULL) == -SYS_EINVAL, upipe(NULL));
    check("read bad fd", pipe_read(-1, buffer, sizeof(buffer)) ==
          -SYS_EBADF, pipe_read(-1, buffer, sizeof(buffer)));
    check("write bad fd", pipe_write_some(-1, buffer, 1) == -SYS_EBADF,
          pipe_write_some(-1, buffer, 1));
    check("mq bad fd", mq_send(-1, buffer, 1) == -SYS_EBADF,
          mq_send(-1, buffer, 1));
    check("mq zero length", mq_send(-1, buffer, 0) == -SYS_EBADF,
          mq_send(-1, buffer, 0));

    int fds[2];

    if (upipe(fds) != 0) {
        printf("IPCFAIL: upipe failed\n");
        return 1;
    }

    check("read zero", pipe_read(fds[0], buffer, 0) == 0,
          pipe_read(fds[0], buffer, 0));
    check("read bad pointer", pipe_read(fds[0], (void *)0x1000, 4) ==
          -SYS_EFAULT, pipe_read(fds[0], (void *)0x1000, 4));
    check("write wrong end", pipe_write_some(fds[0], "x", 1) == -SYS_EBADF,
          pipe_write_some(fds[0], "x", 1));
    check("read wrong end", pipe_read(fds[1], buffer, 1) == -SYS_EBADF,
          pipe_read(fds[1], buffer, 1));
    check("dup2 negative", pipe_dup2(fds[0], -1) == -SYS_EINVAL,
          pipe_dup2(fds[0], -1));

    pipe_close(fds[0]);
    check("write broken pipe", pipe_write_some(fds[1], "x", 1) == -SYS_EPIPE,
          pipe_write_some(fds[1], "x", 1));
    pipe_close(fds[1]);

    int queue = mq_create();

    if (queue >= 0) {
        char big[UIPC_MESSAGE_MAX + 1];
        check("mq oversized", mq_send(queue, big, sizeof(big)) ==
              -SYS_EMSGSIZE, mq_send(queue, big, sizeof(big)));
        check("mq zero length", mq_send(queue, big, 0) == -SYS_EMSGSIZE,
              mq_send(queue, big, 0));
        check("mq zero capacity", mq_receive(queue, big, 0) ==
              -SYS_EMSGSIZE, mq_receive(queue, big, 0));
        mq_close(queue);
    }

    int bad_fd = 15;
    const char *child_argv[] = { "PIPECHILD", NULL };
    long spawn_rc = uspawn_fds("PIPECHILD", child_argv, &bad_fd, 1, -1, -1);
    check("spawn bad fd", spawn_rc == -SYS_EBADF, spawn_rc);

    spawn_rc = uspawn_fds("PIPECHILD", child_argv, NULL, 0, 0, -1);
    check("spawn bad stdin", spawn_rc == -SYS_EINVAL, spawn_rc);

    printf("IPCFAIL: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
