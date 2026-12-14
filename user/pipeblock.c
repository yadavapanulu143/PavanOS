/* PIPEBLOCK: prove a full pipe blocks a writer until the reader drains it. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    int fds[2];

    if (upipe(fds) != 0) {
        printf("PIPEBLOCK: upipe failed\n");
        return 1;
    }

    const char *child_argv[] = { "PIPEDRAIN", NULL };
    int seed = fds[0];
    long pid = uspawn_fds("PIPEDRAIN", child_argv, &seed, 1, fds[0], -1);

    if (pid < 0) {
        printf("PIPEBLOCK: spawn failed %ld\n", pid);
        pipe_close(fds[0]);
        pipe_close(fds[1]);
        return 1;
    }

    pipe_close(fds[0]);

    /* Two full buffers: the second write can only finish after the child has
     * drained the first, so the kernel must block the writer. */
    char block[4096];
    for (size_t i = 0; i < sizeof(block); i++)
        block[i] = 'z';

    long first = pipe_write(fds[1], block, sizeof(block));
    long second = pipe_write(fds[1], block, sizeof(block));

    pipe_close(fds[1]);

    int status = -1;
    long waited = uwaitpid(pid, &status, 0);

    printf("PIPEBLOCK: writes %ld and %ld, child status %d\n", first, second,
           status);

    if (first != (long)sizeof(block) || second != (long)sizeof(block) ||
        waited != pid || status != 0) {
        printf("PIPEBLOCK: FAIL\n");
        return 1;
    }

    printf("PIPEBLOCK: PASS\n");
    return 0;
}
