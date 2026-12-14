#ifndef PAVANOS_IPC_H
#define PAVANOS_IPC_H

#include <fdtable.h>
#include <stdbool.h>
#include <stdint.h>
#include <wait_queue.h>

/*
 * Kernel-managed inter-process communication.
 *
 * Pipes are bounded byte streams with one read and one write side.  Message
 * queues are bounded arrays of fixed-size messages.  Both live in fixed
 * tables and are named only by a per-process descriptor; the kernel never
 * exposes a buffer address to ring 3.
 *
 * A descriptor owns one reference.  pipe_create() returns an object with no
 * references so the caller can install endpoints with the right access mode;
 * SYS_PIPE retains both sides when it installs the two descriptors.  Closing
 * the last writer wakes every reader (EOF), closing the last reader wakes
 * every writer (EPIPE on retry), and the object is released when both sides
 * reach zero.
 */

#define IPC_MAX_PIPES          16
#define IPC_PIPE_CAPACITY      4096u

#define IPC_MAX_QUEUES         8
#define IPC_QUEUE_MAX_MESSAGES 8
#define IPC_MESSAGE_MAX        256u

struct ipc_pipe {
    bool used;
    uint32_t read_refs;
    uint32_t write_refs;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    uint8_t buffer[IPC_PIPE_CAPACITY];
    struct wait_queue readers;
    struct wait_queue writers;
};

struct ipc_message {
    uint16_t length;
    uint8_t data[IPC_MESSAGE_MAX];
};

struct ipc_queue {
    bool used;
    uint32_t refs;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    struct ipc_message messages[IPC_QUEUE_MAX_MESSAGES];
    struct wait_queue senders;
    struct wait_queue receivers;
};

struct ipc_stats {
    uint64_t pipes_created;
    uint64_t pipes_destroyed;
    uint64_t pipe_bytes_read;
    uint64_t pipe_bytes_written;
    uint64_t queues_created;
    uint64_t queues_destroyed;
    uint64_t messages_sent;
    uint64_t messages_received;
};

void ipc_init(void);

/* Pipe objects.  The index is internal; descriptors carry it. */
int ipc_pipe_create(void);
bool ipc_pipe_valid(int index);
void ipc_pipe_retain(int index, bool write_end);

/* Release one endpoint reference.  Returns IPC_WAKE_* flags describing which
 * blocked side must be woken by the caller; the object is freed when both
 * reference counts reach zero. */
#define IPC_WAKE_READERS 0x1u
#define IPC_WAKE_WRITERS 0x2u
uint32_t ipc_pipe_release(int index, bool write_end);
uint32_t ipc_pipe_read(int index, void *dst, uint32_t max);
uint32_t ipc_pipe_write(int index, const void *src, uint32_t length);
uint32_t ipc_pipe_available(int index);
uint32_t ipc_pipe_space(int index);
uint32_t ipc_pipe_read_refs(int index);
uint32_t ipc_pipe_write_refs(int index);
struct wait_queue *ipc_pipe_read_queue(int index);
struct wait_queue *ipc_pipe_write_queue(int index);

/* Message queue objects. */
int ipc_queue_create(void);
bool ipc_queue_valid(int index);
void ipc_queue_retain(int index);
void ipc_queue_release(int index);
int ipc_queue_send(int index, const void *data, uint32_t length);
int ipc_queue_receive(int index, void *data, uint32_t capacity);
uint32_t ipc_queue_count(int index);
uint32_t ipc_queue_refs(int index);
struct wait_queue *ipc_queue_send_queue(int index);
struct wait_queue *ipc_queue_receive_queue(int index);

/* Descriptor reference accounting for dup and spawn inheritance. */
void ipc_fd_retain(const struct fd_entry *entry);

const struct ipc_stats *ipc_stats_get(void);

#endif
