/* Host tests for bounded pipes and message queues (kernel/lib/ipc.c). */

#include <ipc.h>

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

static void test_pipe(void)
{
    char buffer[IPC_PIPE_CAPACITY + 64];

    ipc_init();

    int pipe = ipc_pipe_create();
    CHECK(pipe >= 0);
    CHECK(ipc_pipe_valid(pipe));
    CHECK(ipc_pipe_read_refs(pipe) == 0);
    CHECK(ipc_pipe_write_refs(pipe) == 0);
    CHECK(ipc_pipe_available(pipe) == 0);
    CHECK(ipc_pipe_space(pipe) == IPC_PIPE_CAPACITY);

    ipc_pipe_retain(pipe, false);
    ipc_pipe_retain(pipe, true);
    CHECK(ipc_pipe_read_refs(pipe) == 1);
    CHECK(ipc_pipe_write_refs(pipe) == 1);

    const char *text = "hello pipe";
    CHECK(ipc_pipe_write(pipe, text, 10) == 10);
    CHECK(ipc_pipe_available(pipe) == 10);

    char small[5];
    CHECK(ipc_pipe_read(pipe, small, sizeof(small)) == 5);
    CHECK(memcmp(small, "hello", 5) == 0);
    CHECK(ipc_pipe_available(pipe) == 5);

    CHECK(ipc_pipe_read(pipe, buffer, sizeof(buffer)) == 5);
    CHECK(memcmp(buffer, " pipe", 5) == 0);
    CHECK(ipc_pipe_available(pipe) == 0);

    /* Fill the ring, wrap it and drain it without losing a byte. */
    for (uint32_t i = 0; i < IPC_PIPE_CAPACITY; i++)
        buffer[i] = (char)(i & 0xFF);

    CHECK(ipc_pipe_write(pipe, buffer, IPC_PIPE_CAPACITY) ==
          IPC_PIPE_CAPACITY);
    CHECK(ipc_pipe_space(pipe) == 0);
    CHECK(ipc_pipe_write(pipe, "x", 1) == 0);

    char drain[IPC_PIPE_CAPACITY];
    CHECK(ipc_pipe_read(pipe, drain, 100) == 100);
    CHECK(ipc_pipe_write(pipe, buffer, 100) == 100);
    CHECK(ipc_pipe_read(pipe, drain, IPC_PIPE_CAPACITY) ==
          IPC_PIPE_CAPACITY);

    for (uint32_t i = 0; i < IPC_PIPE_CAPACITY; i++)
        CHECK(drain[i] == (char)((i + 100u) & 0xFF));

    /* Closing the last writer wakes readers; the reader still sees EOF. */
    uint32_t flags = ipc_pipe_release(pipe, true);
    CHECK((flags & IPC_WAKE_READERS) != 0);
    CHECK(ipc_pipe_write_refs(pipe) == 0);
    CHECK(ipc_pipe_available(pipe) == 0);

    flags = ipc_pipe_release(pipe, false);
    CHECK((flags & IPC_WAKE_WRITERS) != 0);
    CHECK(!ipc_pipe_valid(pipe));

    /* Exhaustion is reported, not silently wrapped. */
    int pipes[IPC_MAX_PIPES];

    for (int i = 0; i < IPC_MAX_PIPES; i++) {
        pipes[i] = ipc_pipe_create();
        CHECK(pipes[i] >= 0);
    }

    CHECK(ipc_pipe_create() < 0);

    for (int i = 0; i < IPC_MAX_PIPES; i++) {
        ipc_pipe_retain(pipes[i], false);
        ipc_pipe_retain(pipes[i], true);
        (void)ipc_pipe_release(pipes[i], false);
        (void)ipc_pipe_release(pipes[i], true);
    }
}

static void test_queue(void)
{
    ipc_init();

    int queue = ipc_queue_create();
    CHECK(queue >= 0);
    CHECK(ipc_queue_valid(queue));
    CHECK(ipc_queue_refs(queue) == 0);
    ipc_queue_retain(queue);
    CHECK(ipc_queue_refs(queue) == 1);

    char message[IPC_MESSAGE_MAX];
    memset(message, 'A', sizeof(message));

    CHECK(ipc_queue_send(queue, message, 0) == -SYS_EMSGSIZE);
    CHECK(ipc_queue_send(queue, message, IPC_MESSAGE_MAX + 1) ==
          -SYS_EMSGSIZE);
    CHECK(ipc_queue_send(queue, message, 5) == 0);
    CHECK(ipc_queue_count(queue) == 1);

    char out[IPC_MESSAGE_MAX];
    CHECK(ipc_queue_receive(queue, out, 4) == -SYS_EMSGSIZE);
    CHECK(ipc_queue_receive(queue, out, sizeof(out)) == 5);
    CHECK(memcmp(out, "AAAAA", 5) == 0);
    CHECK(ipc_queue_count(queue) == 0);
    CHECK(ipc_queue_receive(queue, out, sizeof(out)) == -SYS_EAGAIN);

    for (int i = 0; i < IPC_QUEUE_MAX_MESSAGES; i++) {
        message[0] = (char)('0' + i);
        CHECK(ipc_queue_send(queue, message, 2) == 0);
    }

    CHECK(ipc_queue_send(queue, message, 1) == -SYS_EAGAIN);

    for (int i = 0; i < IPC_QUEUE_MAX_MESSAGES; i++) {
        CHECK(ipc_queue_receive(queue, out, sizeof(out)) == 2);
        CHECK(out[0] == (char)('0' + i));
    }

    ipc_queue_release(queue);
    CHECK(!ipc_queue_valid(queue));

    int queues[IPC_MAX_QUEUES];

    for (int i = 0; i < IPC_MAX_QUEUES; i++) {
        queues[i] = ipc_queue_create();
        CHECK(queues[i] >= 0);
        ipc_queue_retain(queues[i]);
    }

    CHECK(ipc_queue_create() < 0);

    for (int i = 0; i < IPC_MAX_QUEUES; i++)
        ipc_queue_release(queues[i]);
}

static void test_pipe_stats(void)
{
    const struct ipc_stats *stats = ipc_stats_get();

    CHECK(stats != NULL);
    CHECK(stats->pipes_created >= IPC_MAX_PIPES);
    CHECK(stats->pipes_destroyed >= IPC_MAX_PIPES);
    CHECK(stats->pipe_bytes_written > 0);
    CHECK(stats->pipe_bytes_read > 0);
}

static void test_queue_stats(void)
{
    const struct ipc_stats *stats = ipc_stats_get();

    CHECK(stats != NULL);
    CHECK(stats->queues_created >= IPC_MAX_QUEUES);
    CHECK(stats->queues_destroyed >= IPC_MAX_QUEUES);
    CHECK(stats->messages_sent > 0);
    CHECK(stats->messages_received > 0);
}

int main(void)
{
    test_pipe();
    test_pipe_stats();
    test_queue();
    test_queue_stats();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
