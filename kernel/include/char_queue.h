#ifndef PAVANOS_CHAR_QUEUE_H
#define PAVANOS_CHAR_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CHAR_QUEUE_CAPACITY 256

/*
 * Single-producer/single-consumer character ring buffer. The producer runs in
 * interrupt context, so head/tail are volatile and one slot is kept free to
 * distinguish full from empty.
 */
struct char_queue {
    volatile uint16_t head;
    volatile uint16_t tail;
    char data[CHAR_QUEUE_CAPACITY];
};

void char_queue_init(struct char_queue *queue);
bool char_queue_push(struct char_queue *queue, char c);
bool char_queue_pop(struct char_queue *queue, char *out);
bool char_queue_empty(const struct char_queue *queue);
size_t char_queue_count(const struct char_queue *queue);

#endif
