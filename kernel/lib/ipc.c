/* Bounded IPC objects: byte-stream pipes and fixed-size message queues.
 *
 * This module owns only the object state and ring arithmetic.  Wait-queue
 * wake-ups are the caller's job, so the same code can be exercised on the host
 * without a scheduler. */

#include <ipc.h>

#include <kstring.h>

static struct ipc_pipe pipes[IPC_MAX_PIPES];
static struct ipc_queue queues[IPC_MAX_QUEUES];
static struct ipc_stats stats;

void ipc_init(void)
{
    memset(pipes, 0, sizeof(pipes));
    memset(queues, 0, sizeof(queues));
    memset(&stats, 0, sizeof(stats));

    for (int i = 0; i < IPC_MAX_PIPES; i++) {
        wait_queue_init(&pipes[i].readers);
        wait_queue_init(&pipes[i].writers);
    }

    for (int i = 0; i < IPC_MAX_QUEUES; i++) {
        wait_queue_init(&queues[i].senders);
        wait_queue_init(&queues[i].receivers);
    }
}

/* ---------------------------------------------------------------- pipes --- */

int ipc_pipe_create(void)
{
    for (int i = 0; i < IPC_MAX_PIPES; i++) {
        if (pipes[i].used)
            continue;

        memset(&pipes[i], 0, sizeof(pipes[i]));
        pipes[i].used = true;
        wait_queue_init(&pipes[i].readers);
        wait_queue_init(&pipes[i].writers);
        stats.pipes_created++;
        return i;
    }

    return -1;
}

bool ipc_pipe_valid(int index)
{
    return index >= 0 && index < IPC_MAX_PIPES && pipes[index].used;
}

void ipc_pipe_retain(int index, bool write_end)
{
    if (!ipc_pipe_valid(index))
        return;

    if (write_end)
        pipes[index].write_refs++;
    else
        pipes[index].read_refs++;
}

uint32_t ipc_pipe_release(int index, bool write_end)
{
    uint32_t flags = 0;

    if (!ipc_pipe_valid(index))
        return 0;

    struct ipc_pipe *pipe = &pipes[index];

    if (write_end) {
        if (pipe->write_refs > 0)
            pipe->write_refs--;

        if (pipe->write_refs == 0)
            flags |= IPC_WAKE_READERS;
    } else {
        if (pipe->read_refs > 0)
            pipe->read_refs--;

        if (pipe->read_refs == 0)
            flags |= IPC_WAKE_WRITERS;
    }

    if (pipe->read_refs == 0 && pipe->write_refs == 0) {
        wait_queue_init(&pipe->readers);
        wait_queue_init(&pipe->writers);
        memset(pipe, 0, sizeof(*pipe));
        stats.pipes_destroyed++;
    }

    return flags;
}

uint32_t ipc_pipe_available(int index)
{
    return ipc_pipe_valid(index) ? pipes[index].count : 0;
}

uint32_t ipc_pipe_space(int index)
{
    return ipc_pipe_valid(index) ? IPC_PIPE_CAPACITY - pipes[index].count : 0;
}

uint32_t ipc_pipe_read_refs(int index)
{
    return ipc_pipe_valid(index) ? pipes[index].read_refs : 0;
}

uint32_t ipc_pipe_write_refs(int index)
{
    return ipc_pipe_valid(index) ? pipes[index].write_refs : 0;
}

struct wait_queue *ipc_pipe_read_queue(int index)
{
    return ipc_pipe_valid(index) ? &pipes[index].readers : NULL;
}

struct wait_queue *ipc_pipe_write_queue(int index)
{
    return ipc_pipe_valid(index) ? &pipes[index].writers : NULL;
}

uint32_t ipc_pipe_read(int index, void *dst, uint32_t max)
{
    if (!ipc_pipe_valid(index) || dst == NULL || max == 0)
        return 0;

    struct ipc_pipe *pipe = &pipes[index];
    uint32_t copied = 0;

    while (copied < max && pipe->count > 0) {
        ((uint8_t *)dst)[copied++] = pipe->buffer[pipe->head];
        pipe->head = (pipe->head + 1u) % IPC_PIPE_CAPACITY;
        pipe->count--;
    }

    stats.pipe_bytes_read += copied;
    return copied;
}

uint32_t ipc_pipe_write(int index, const void *src, uint32_t length)
{
    if (!ipc_pipe_valid(index) || src == NULL || length == 0)
        return 0;

    struct ipc_pipe *pipe = &pipes[index];
    uint32_t copied = 0;

    while (copied < length && pipe->count < IPC_PIPE_CAPACITY) {
        pipe->buffer[pipe->tail] = ((const uint8_t *)src)[copied++];
        pipe->tail = (pipe->tail + 1u) % IPC_PIPE_CAPACITY;
        pipe->count++;
    }

    stats.pipe_bytes_written += copied;
    return copied;
}

/* ------------------------------------------------------------- messages --- */

int ipc_queue_create(void)
{
    for (int i = 0; i < IPC_MAX_QUEUES; i++) {
        if (queues[i].used)
            continue;

        memset(&queues[i], 0, sizeof(queues[i]));
        queues[i].used = true;
        wait_queue_init(&queues[i].senders);
        wait_queue_init(&queues[i].receivers);
        stats.queues_created++;
        return i;
    }

    return -1;
}

bool ipc_queue_valid(int index)
{
    return index >= 0 && index < IPC_MAX_QUEUES && queues[index].used;
}

void ipc_queue_retain(int index)
{
    if (ipc_queue_valid(index))
        queues[index].refs++;
}

void ipc_queue_release(int index)
{
    if (!ipc_queue_valid(index))
        return;

    if (queues[index].refs > 0)
        queues[index].refs--;

    if (queues[index].refs == 0) {
        wait_queue_init(&queues[index].senders);
        wait_queue_init(&queues[index].receivers);
        memset(&queues[index], 0, sizeof(queues[index]));
        stats.queues_destroyed++;
    }
}

uint32_t ipc_queue_count(int index)
{
    return ipc_queue_valid(index) ? queues[index].count : 0;
}

uint32_t ipc_queue_refs(int index)
{
    return ipc_queue_valid(index) ? queues[index].refs : 0;
}

struct wait_queue *ipc_queue_send_queue(int index)
{
    return ipc_queue_valid(index) ? &queues[index].senders : NULL;
}

struct wait_queue *ipc_queue_receive_queue(int index)
{
    return ipc_queue_valid(index) ? &queues[index].receivers : NULL;
}

int ipc_queue_send(int index, const void *data, uint32_t length)
{
    if (!ipc_queue_valid(index) || data == NULL)
        return -SYS_EINVAL;

    if (length == 0 || length > IPC_MESSAGE_MAX)
        return -SYS_EMSGSIZE;

    struct ipc_queue *queue = &queues[index];

    if (queue->count >= IPC_QUEUE_MAX_MESSAGES)
        return -SYS_EAGAIN;

    struct ipc_message *message = &queue->messages[queue->tail];

    message->length = (uint16_t)length;
    memcpy(message->data, data, length);
    queue->tail = (queue->tail + 1u) % IPC_QUEUE_MAX_MESSAGES;
    queue->count++;
    stats.messages_sent++;
    return 0;
}

int ipc_queue_receive(int index, void *data, uint32_t capacity)
{
    if (!ipc_queue_valid(index) || data == NULL)
        return -SYS_EINVAL;

    struct ipc_queue *queue = &queues[index];

    if (queue->count == 0)
        return -SYS_EAGAIN;

    struct ipc_message *message = &queue->messages[queue->head];

    if (capacity < message->length)
        return -SYS_EMSGSIZE;

    memcpy(data, message->data, message->length);
    uint32_t length = message->length;

    queue->head = (queue->head + 1u) % IPC_QUEUE_MAX_MESSAGES;
    queue->count--;
    stats.messages_received++;
    return (int)length;
}

/* --------------------------------------------------------------- shared --- */

void ipc_fd_retain(const struct fd_entry *entry)
{
    if (entry == NULL)
        return;

    if (entry->kind == FD_KIND_PIPE) {
        if ((entry->access & FD_ACCESS_READ) != 0)
            ipc_pipe_retain(entry->object, false);

        if ((entry->access & FD_ACCESS_WRITE) != 0)
            ipc_pipe_retain(entry->object, true);
    } else if (entry->kind == FD_KIND_MQ) {
        ipc_queue_retain(entry->object);
    }
}

const struct ipc_stats *ipc_stats_get(void)
{
    return &stats;
}
