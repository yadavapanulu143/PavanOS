#include <char_queue.h>

void char_queue_init(struct char_queue *queue)
{
    queue->head = 0;
    queue->tail = 0;
}

bool char_queue_push(struct char_queue *queue, char c)
{
    uint16_t head = queue->head;
    uint16_t next = (uint16_t)((head + 1u) % CHAR_QUEUE_CAPACITY);

    if (next == queue->tail)
        return false;                       /* queue full: drop the character */

    queue->data[head] = c;
    queue->head = next;
    return true;
}

bool char_queue_pop(struct char_queue *queue, char *out)
{
    uint16_t tail = queue->tail;

    if (tail == queue->head)
        return false;                       /* queue empty */

    *out = queue->data[tail];
    queue->tail = (uint16_t)((tail + 1u) % CHAR_QUEUE_CAPACITY);
    return true;
}

bool char_queue_empty(const struct char_queue *queue)
{
    return queue->head == queue->tail;
}

size_t char_queue_count(const struct char_queue *queue)
{
    uint16_t head = queue->head;
    uint16_t tail = queue->tail;

    return (size_t)((head + CHAR_QUEUE_CAPACITY - tail) % CHAR_QUEUE_CAPACITY);
}
