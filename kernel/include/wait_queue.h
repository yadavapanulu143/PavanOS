#ifndef PAVANOS_WAIT_QUEUE_H
#define PAVANOS_WAIT_QUEUE_H

#include <proc.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Intrusive FIFO wait queue.
 *
 * A process may belong to at most one queue: the membership link lives in the
 * PCB, so adding the same process twice (or to two queues) is rejected instead
 * of corrupting a list.  The queue itself owns no memory and never blocks.
 *
 * The functions are not internally locked.  Callers run either in interrupt
 * context (the keyboard IRQ, the syscall gate with IF clear) or with the
 * scheduler's single-threaded state protected by irq_save(); see
 * thread_block_on_queue() and sched_wake_one() for the policy layer.
 */

struct wait_queue {
    struct process *head;
    struct process *tail;
    uint32_t count;
};

void wait_queue_init(struct wait_queue *queue);

/* Detach every waiter and return how many there were.  The caller must wake
 * or terminate those processes: a destroyed queue cannot wake them later. */
uint32_t wait_queue_destroy(struct wait_queue *queue);

/* Append `process`; false when it is already on a queue. */
bool wait_queue_add(struct wait_queue *queue, struct process *process);

/* Unlink `process` from this queue; false when it is not a member. */
bool wait_queue_remove(struct wait_queue *queue, struct process *process);

/* Remove and return the oldest waiter, or NULL. */
struct process *wait_queue_pop(struct wait_queue *queue);

struct process *wait_queue_peek(const struct wait_queue *queue);
bool wait_queue_contains(const struct wait_queue *queue,
                         const struct process *process);
uint32_t wait_queue_count(const struct wait_queue *queue);
bool wait_queue_empty(const struct wait_queue *queue);

#endif
