/* User-space IPC wrappers over the descriptor system calls. */

#include <uipc.h>

#include <usys.h>

int upipe(int fds[2])
{
    if (fds == NULL)
        return -SYS_EINVAL;

    long rc = sys_pipe(fds);

    return rc < 0 ? (int)rc : 0;
}

long pipe_read(int fd, void *buffer, size_t length)
{
    if (buffer == NULL && length != 0)
        return -SYS_EINVAL;

    return sys_pipe_read(fd, buffer, (unsigned long)length);
}

long pipe_write_some(int fd, const void *buffer, size_t length)
{
    if (buffer == NULL && length != 0)
        return -SYS_EINVAL;

    return sys_pipe_write(fd, buffer, (unsigned long)length);
}

long pipe_write(int fd, const void *buffer, size_t length)
{
    if (buffer == NULL && length != 0)
        return -SYS_EINVAL;

    const char *bytes = buffer;
    size_t written = 0;

    while (written < length) {
        long rc = sys_pipe_write(fd, bytes + written,
                                 (unsigned long)(length - written));

        if (rc < 0)
            return written > 0 ? (long)written : rc;

        if (rc == 0)
            return written > 0 ? (long)written : -SYS_EPIPE;

        written += (size_t)rc;
    }

    return (long)written;
}

int pipe_close(int fd)
{
    long rc = sys_close(fd);

    return rc < 0 ? (int)rc : 0;
}

int pipe_dup(int fd)
{
    return (int)sys_dup(fd);
}

int pipe_dup2(int fd, int newfd)
{
    return (int)sys_dup2(fd, newfd);
}

int mq_create(void)
{
    return (int)sys_mq_create();
}

int mq_send(int fd, const void *message, size_t length)
{
    if (message == NULL)
        return -SYS_EINVAL;

    long rc = sys_mq_send(fd, message, (unsigned long)length);

    return rc < 0 ? (int)rc : 0;
}

long mq_receive(int fd, void *message, size_t capacity)
{
    if (message == NULL)
        return -SYS_EINVAL;

    return sys_mq_recv(fd, message, (unsigned long)capacity);
}

int mq_close(int fd)
{
    long rc = sys_close(fd);

    return rc < 0 ? (int)rc : 0;
}

long uspawn_fds(const char *program, const char *const *argv,
                const int *fds, int fd_count, int stdin_fd, int stdout_fd)
{
    if (program == NULL || fd_count < 0 ||
        fd_count > (int)USER_SPAWN_FD_MAX ||
        (fd_count > 0 && fds == NULL))
        return -SYS_EINVAL;

    struct user_spawn_fds request;

    request.count = (uint32_t)fd_count;
    request.stdin_fd = stdin_fd;
    request.stdout_fd = stdout_fd;

    for (int i = 0; i < fd_count; i++)
        request.fds[i] = fds[i];

    long argc = 0;

    if (argv != NULL) {
        while (argv[argc] != NULL && argc < 16)
            argc++;
    }

    return sys_spawn_fds(program, argv, argc, &request);
}
