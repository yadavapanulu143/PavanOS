/* PIPESTRESS: push more bytes than the pipe buffer through a child. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    int fds[2];

    if (upipe(fds) != 0) {
        printf("PIPESTRESS: upipe failed\n");
        return 1;
    }

    const char *child_argv[] = { "PIPEDRAIN", NULL };
    int seed = fds[0];
    long pid = uspawn_fds("PIPEDRAIN", child_argv, &seed, 1, fds[0], -1);

    if (pid < 0) {
        printf("PIPESTRESS: spawn failed %ld\n", pid);
        pipe_close(fds[0]);
        pipe_close(fds[1]);
        return 1;
    }

    pipe_close(fds[0]);

    char block[1024];
    for (size_t i = 0; i < sizeof(block); i++)
        block[i] = (char)('A' + (i % 26u));

    long total = 0;

    for (int round = 0; round < 16; round++) {
        long wrote = pipe_write(fds[1], block, sizeof(block));

        if (wrote != (long)sizeof(block)) {
            printf("PIPESTRESS: write failed %ld\n", wrote);
            pipe_close(fds[1]);
            (void)uwaitpid(pid, NULL, 0);
            return 1;
        }

        total += wrote;
    }

    pipe_close(fds[1]);

    int status = -1;
    long waited = uwaitpid(pid, &status, 0);

    printf("PIPESTRESS: wrote %ld bytes, child status %d\n", total, status);

    if (waited != pid || status != 0 || total != 16 * 1024) {
        printf("PIPESTRESS: FAIL\n");
        return 1;
    }

    printf("PIPESTRESS: PASS\n");
    return 0;
}
