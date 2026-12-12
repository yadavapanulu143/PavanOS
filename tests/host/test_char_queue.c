/* Host-side unit tests for the character ring buffer. */

#include <char_queue.h>

#include <stdbool.h>
#include <stdio.h>

static int checks;
static int failures;

#define EXPECT(cond, message)                         \
    do {                                              \
        checks++;                                     \
        if (!(cond)) {                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, message); \
            failures++;                               \
        }                                             \
    } while (0)

static void test_fifo_order(void)
{
    struct char_queue queue;
    char out = 0;

    char_queue_init(&queue);
    EXPECT(char_queue_empty(&queue), "new queue is empty");
    EXPECT(char_queue_count(&queue) == 0, "new queue count is 0");
    EXPECT(!char_queue_pop(&queue, &out), "pop on empty queue fails");

    EXPECT(char_queue_push(&queue, 'a'), "push a");
    EXPECT(char_queue_push(&queue, 'b'), "push b");
    EXPECT(char_queue_push(&queue, 'c'), "push c");
    EXPECT(char_queue_count(&queue) == 3, "count is 3");

    EXPECT(char_queue_pop(&queue, &out) && out == 'a', "first pop is a");
    EXPECT(char_queue_pop(&queue, &out) && out == 'b', "second pop is b");
    EXPECT(char_queue_pop(&queue, &out) && out == 'c', "third pop is c");
    EXPECT(char_queue_empty(&queue), "queue empty after drain");
}

static void test_capacity(void)
{
    struct char_queue queue;
    char out = 0;

    char_queue_init(&queue);
    for (int i = 0; i < CHAR_QUEUE_CAPACITY - 1; i++)
        EXPECT(char_queue_push(&queue, (char)('a' + (i % 26))), "push within capacity");

    EXPECT(char_queue_count(&queue) == CHAR_QUEUE_CAPACITY - 1, "queue is full");
    EXPECT(!char_queue_push(&queue, 'x'), "push on full queue is rejected");

    EXPECT(char_queue_pop(&queue, &out), "pop frees a slot");
    EXPECT(char_queue_push(&queue, 'x'), "push succeeds after pop");
    EXPECT(char_queue_count(&queue) == CHAR_QUEUE_CAPACITY - 1, "count back to full");
}

static void test_wraparound(void)
{
    struct char_queue queue;
    char out = 0;
    int value = 0;

    char_queue_init(&queue);

    for (int round = 0; round < 1000; round++) {
        EXPECT(char_queue_push(&queue, (char)('0' + (round % 10))), "wraparound push");
        EXPECT(char_queue_pop(&queue, &out), "wraparound pop");
        EXPECT(out == (char)('0' + (round % 10)), "wraparound value preserved");
        value++;
    }

    EXPECT(value == 1000, "all wraparound values processed");
    EXPECT(char_queue_empty(&queue), "queue empty after wraparound");
}

int main(void)
{
    test_fifo_order();
    test_capacity();
    test_wraparound();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
