#ifndef PAVANOS_UIPC_H
#define PAVANOS_UIPC_H

#include <stddef.h>

#include <user_abi.h>

/*
 * Anonymous pipes and bounded message queues.
 *
 * Pipes are byte streams with a fixed 4 KiB kernel buffer.  `upipe()` returns
 * a read descriptor at fds[0] and a write descriptor at fds[1]; the
 * descriptors are ordinary per-process handles and can be closed with
 * pipe_close(), duplicated with pipe_dup()/pipe_dup2() and inherited by
 * uspawn_fds().
 *
 * A read blocks while the pipe is empty and a writer exists.  It returns 0 at
 * EOF after every writer closed.  A write blocks while the buffer is full and
 * returns -SYS_EPIPE when every reader closed.  pipe_write() loops until the
 * whole buffer is written (or an error occurs); pipe_write_some() returns the
 * first partial count.
 *
 * Message queues are bounded arrays of up to 8 messages of 256 bytes each.
 * mq_create() returns a descriptor that can send and receive.  A send blocks
 * while the queue is full and a receive blocks while it is empty.  There is no
 * POSIX name space: the descriptor is the only handle, so a process can use a
 * queue only if it created it or inherited the descriptor.
 */

#define UIPC_MESSAGE_MAX 256u

int upipe(int fds[2]);
long pipe_read(int fd, void *buffer, size_t length);
long pipe_write_some(int fd, const void *buffer, size_t length);
long pipe_write(int fd, const void *buffer, size_t length);
int pipe_close(int fd);
int pipe_dup(int fd);
int pipe_dup2(int fd, int newfd);

int mq_create(void);
int mq_send(int fd, const void *message, size_t length);
long mq_receive(int fd, void *message, size_t capacity);
int mq_close(int fd);

/* Spawn with inherited descriptors.  fds[] is copied from the caller at the
 * same numbers; stdin_fd/stdout_fd redirect SYS_READ/SYS_WRITE, -1 keeps the
 * console. */
long uspawn_fds(const char *program, const char *const *argv,
                const int *fds, int fd_count, int stdin_fd, int stdout_fd);

#endif
