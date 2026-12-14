/* Host tests for the intrusive FIFO wait queue (kernel/lib/wait_queue.c). */

#include <wait_queue.h>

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

int main(void)
{
    struct wait_queue queue;
    struct wait_queue other;
    struct process procs[5];

    memset(procs, 0, sizeof(procs));
    wait_queue_init(&queue);
    wait_queue_init(&other);

    CHECK(wait_queue_empty(&queue));
    CHECK(wait_queue_count(&queue) == 0);
    CHECK(wait_queue_peek(&queue) == NULL);
    CHECK(wait_queue_pop(&queue) == NULL);

    CHECK(wait_queue_add(&queue, &procs[0]));
    CHECK(wait_queue_add(&queue, &procs[1]));
    CHECK(wait_queue_add(&queue, &procs[2]));
    CHECK(wait_queue_count(&queue) == 3);
    CHECK(wait_queue_peek(&queue) == &procs[0]);
    CHECK(wait_queue_contains(&queue, &procs[1]));
    CHECK(!wait_queue_contains(&queue, &procs[4]));

    /* One membership per process. */
    CHECK(!wait_queue_add(&queue, &procs[0]));
    CHECK(!wait_queue_add(&other, &procs[0]));
    CHECK(wait_queue_count(&queue) == 3);
    CHECK(wait_queue_count(&other) == 0);

    /* Removing from the middle and the tail. */
    CHECK(wait_queue_remove(&queue, &procs[1]));
    CHECK(!wait_queue_remove(&queue, &procs[1]));
    CHECK(wait_queue_count(&queue) == 2);
    CHECK(!wait_queue_contains(&queue, &procs[1]));
    CHECK(wait_queue_remove(&queue, &procs[2]));
    CHECK(wait_queue_count(&queue) == 1);

    /* A removed process may join another queue. */
    CHECK(wait_queue_add(&other, &procs[1]));
    CHECK(wait_queue_count(&other) == 1);

    /* FIFO pop and pointer clearing. */
    CHECK(wait_queue_pop(&queue) == &procs[0]);
    CHECK(wait_queue_empty(&queue));
    CHECK(procs[0].wait_queue == NULL);
    CHECK(wait_queue_pop(&other) == &procs[1]);
    CHECK(wait_queue_empty(&other));

    /* Destroy detaches everybody and reports the count. */
    CHECK(wait_queue_add(&queue, &procs[2]));
    CHECK(wait_queue_add(&queue, &procs[3]));
    CHECK(wait_queue_add(&queue, &procs[4]));
    CHECK(wait_queue_destroy(&queue) == 3);
    CHECK(wait_queue_empty(&queue));
    CHECK(wait_queue_count(&queue) == 0);
    CHECK(procs[2].wait_queue == NULL && procs[3].wait_queue == NULL &&
          procs[4].wait_queue == NULL);

    /* NULL arguments are ignored. */
    CHECK(!wait_queue_add(NULL, &procs[0]));
    CHECK(!wait_queue_add(&queue, NULL));
    CHECK(!wait_queue_remove(NULL, &procs[0]));
    CHECK(wait_queue_destroy(NULL) == 0);
    CHECK(wait_queue_count(NULL) == 0);
    CHECK(wait_queue_empty(NULL));

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
