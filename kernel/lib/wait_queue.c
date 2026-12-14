#include <wait_queue.h>

void wait_queue_init(struct wait_queue *queue)
{
    if (queue == NULL)
        return;

    queue->head = NULL;
    queue->tail = NULL;
    queue->count = 0;
}

uint32_t wait_queue_destroy(struct wait_queue *queue)
{
    if (queue == NULL)
        return 0;

    uint32_t count = 0;
    struct process *process = queue->head;

    while (process != NULL) {
        struct process *next = process->wait_next;

        process->wait_queue = NULL;
        process->wait_next = NULL;
        process->wait_prev = NULL;
        count++;
        process = next;
    }

    queue->head = NULL;
    queue->tail = NULL;
    queue->count = 0;
    return count;
}

bool wait_queue_add(struct wait_queue *queue, struct process *process)
{
    if (queue == NULL || process == NULL)
        return false;

    if (process->wait_queue != NULL)
        return false;

    process->wait_queue = queue;
    process->wait_next = NULL;
    process->wait_prev = queue->tail;

    if (queue->tail != NULL)
        queue->tail->wait_next = process;
    else
        queue->head = process;

    queue->tail = process;
    queue->count++;
    return true;
}

bool wait_queue_remove(struct wait_queue *queue, struct process *process)
{
    if (queue == NULL || process == NULL)
        return false;

    if (process->wait_queue != queue)
        return false;

    if (process->wait_prev != NULL)
        process->wait_prev->wait_next = process->wait_next;
    else
        queue->head = process->wait_next;

    if (process->wait_next != NULL)
        process->wait_next->wait_prev = process->wait_prev;
    else
        queue->tail = process->wait_prev;

    process->wait_queue = NULL;
    process->wait_next = NULL;
    process->wait_prev = NULL;

    if (queue->count > 0)
        queue->count--;

    return true;
}

struct process *wait_queue_pop(struct wait_queue *queue)
{
    if (queue == NULL || queue->head == NULL)
        return NULL;

    struct process *process = queue->head;

    (void)wait_queue_remove(queue, process);
    return process;
}

struct process *wait_queue_peek(const struct wait_queue *queue)
{
    return queue != NULL ? queue->head : NULL;
}

bool wait_queue_contains(const struct wait_queue *queue,
                         const struct process *process)
{
    if (queue == NULL || process == NULL)
        return false;

    for (const struct process *p = queue->head; p != NULL; p = p->wait_next) {
        if (p == process)
            return true;
    }

    return false;
}

uint32_t wait_queue_count(const struct wait_queue *queue)
{
    return queue != NULL ? queue->count : 0;
}

bool wait_queue_empty(const struct wait_queue *queue)
{
    return queue == NULL || queue->head == NULL;
}
