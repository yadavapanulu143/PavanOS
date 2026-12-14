/* Host tests for the round-robin scheduler policy (kernel/lib/sched.c). */

#include <sched.h>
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

#define SLICE 3

/* Mirrors what arch/x86_64/thread.c does with a decision, without the CPU. */
static void apply(struct scheduler *sched, struct sched_decision decision)
{
    if (decision.next == NULL)
        return;

    if (decision.next == sched->current) {
        sched->current->state = PROC_RUNNING;
        sched->current->slice_ticks = 0;
        return;
    }

    if (!decision.switch_now)
        return;

    if (sched->current != NULL && sched->current->state == PROC_TERMINATED)
        sched_add_zombie(sched, sched->current);

    decision.next->state = PROC_RUNNING;
    decision.next->slice_ticks = 0;
    decision.next->switches++;
    sched->current = decision.next;
    sched->stats.switches++;
}

static void tick(struct scheduler *sched)
{
    apply(sched, sched_on_tick(sched, true));
}

static void yield(struct scheduler *sched)
{
    apply(sched, sched_on_yield(sched));
}

static struct process *spawn(struct proc_table *table, const char *name)
{
    struct process *p = proc_create(table, name, PROC_FLAG_KERNEL);

    return p;
}

static void test_queue(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct process *a, *b, *c;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    CHECK(sched.slice_ticks == SLICE);
    CHECK(sched.current == NULL);
    CHECK(sched_ready_count(&sched) == 0);
    CHECK(sched_queue_empty(&sched));
    CHECK(sched_pick(&sched) == NULL);

    a = spawn(&table, "A");
    b = spawn(&table, "B");
    c = spawn(&table, "C");
    CHECK(a && b && c);

    sched_enqueue(&sched, a);
    sched_enqueue(&sched, b);
    sched_enqueue(&sched, c);
    CHECK(sched_ready_count(&sched) == 3);

    /* FIFO order. */
    CHECK(sched_pick(&sched) == a);
    CHECK(sched_pick(&sched) == b);
    CHECK(sched_pick(&sched) == c);
    CHECK(sched_pick(&sched) == NULL);

    /* Removing from the middle and the tail keeps the list consistent. */
    sched_enqueue(&sched, a);
    sched_enqueue(&sched, b);
    sched_enqueue(&sched, c);
    CHECK(sched_dequeue(&sched, b));
    CHECK(!sched_dequeue(&sched, b));
    CHECK(sched_dequeue(&sched, c));
    CHECK(sched_ready_count(&sched) == 1);
    CHECK(sched_pick(&sched) == a);
    CHECK(sched_queue_empty(&sched));

    /* Enqueueing the same process twice is ignored, not a second slot. */
    sched_enqueue(&sched, a);
    sched_enqueue(&sched, a);
    CHECK(sched_ready_count(&sched) == 1);
    CHECK(sched_pick(&sched) == a);
    CHECK(sched_queue_empty(&sched));

    /* Idle is used only when nothing else is queued. */
    struct process *idle = proc_create_fixed(&table, PROC_PID_IDLE, "IDLE", PROC_FLAG_IDLE);
    sched_set_idle(&sched, idle);
    CHECK(sched_pick(&sched) == idle);

    idle->state = PROC_TERMINATED;
    CHECK(sched_pick(&sched) == NULL);
}

static void test_round_robin(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct process *tasks[3];
    const char *names[3] = { "A", "B", "C" };

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);

    for (int i = 0; i < 3; i++) {
        tasks[i] = spawn(&table, names[i]);
        CHECK(tasks[i] != NULL);
        sched_enqueue(&sched, tasks[i]);
    }

    /* First tick starts the first queued process. */
    tick(&sched);
    CHECK(sched.current == tasks[0]);
    CHECK(tasks[0]->state == PROC_RUNNING);
    CHECK(sched.stats.switches == 1);

    /* A full slice of ticks keeps it running. */
    tick(&sched);
    tick(&sched);
    CHECK(sched.current == tasks[0]);
    CHECK(sched.current->slice_ticks == SLICE - 1);

    /* The next tick expires the slice and rotates to the next process. */
    tick(&sched);
    CHECK(sched.current == tasks[1]);
    CHECK(sched.stats.preemptions == 1);
    CHECK(sched_ready_count(&sched) == 2);

    tick(&sched);
    tick(&sched);
    tick(&sched);
    CHECK(sched.current == tasks[2]);

    tick(&sched);
    tick(&sched);
    tick(&sched);
    CHECK(sched.current == tasks[0]);

    /* Every process ran once per round: 3 rounds of 4 ticks. */
    for (int round = 0; round < 20; round++) {
        for (int i = 0; i < SLICE; i++)
            tick(&sched);
    }

    CHECK(sched.stats.preemptions > 15);
    CHECK(sched_ready_count(&sched) == 2);
    CHECK(sched.current->state == PROC_RUNNING);
    CHECK(sched.current->cpu_ticks > 20);

    /* CPU time is shared fairly. */
    uint64_t total = 0;

    for (int i = 0; i < 3; i++)
        total += tasks[i]->cpu_ticks;

    /* The very first tick only starts a process, it charges nobody. */
    CHECK(total == sched.stats.ticks - 1);

    for (int i = 0; i < 3; i++) {
        uint64_t share = tasks[i]->cpu_ticks * 100 / total;

        CHECK(share >= 25 && share <= 42);
    }
}

static void test_single_process(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct process *only;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    only = spawn(&table, "ONLY");
    sched_enqueue(&sched, only);

    /* With nobody else to run the slice is renewed instead of preempting. */
    for (int i = 0; i < 20; i++)
        tick(&sched);

    CHECK(sched.current == only);
    CHECK(sched.stats.preemptions == 0);
    CHECK(only->state == PROC_RUNNING);
    CHECK(only->cpu_ticks == 19);   /* the first tick only starts it */
}

static void test_yield_and_block(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct process *a, *b, *idle;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    idle = proc_create_fixed(&table, PROC_PID_IDLE, "IDLE", PROC_FLAG_IDLE);
    sched_set_idle(&sched, idle);

    a = spawn(&table, "A");
    b = spawn(&table, "B");
    sched_enqueue(&sched, a);
    sched_enqueue(&sched, b);

    tick(&sched);
    CHECK(sched.current == a);

    /* Voluntary yield hands the CPU to the next process immediately. */
    yield(&sched);
    CHECK(sched.current == b);
    CHECK(sched.stats.yields == 1);
    CHECK(sched_ready_count(&sched) == 1);

    /* Blocking removes the caller from the ready queue. */
    CHECK(sched_block_ticks(&sched, 5, sched.tick_count) == SCHED_OK);
    CHECK(sched.current->state == PROC_BLOCKED);
    yield(&sched);
    CHECK(sched.current == a);
    CHECK(sched.stats.blocks == 1);

    /* The sleeper wakes when its tick arrives, not before. */
    uint64_t wake = b->wake_tick;

    while (sched.tick_count + 1 < wake)
        tick(&sched);

    CHECK(proc_lookup(&table, b->pid)->state == PROC_BLOCKED);
    tick(&sched);
    CHECK(b->state == PROC_READY || b->state == PROC_RUNNING);
    CHECK(sched.stats.wakes == 1);

    /* Nothing runnable: idle covers the gap and its ticks are counted. */
    a->state = PROC_BLOCKED;
    a->wake_tick = 0;
    sched_dequeue(&sched, a);
    b->state = PROC_BLOCKED;
    b->wake_tick = 0;
    sched_dequeue(&sched, b);

    tick(&sched);
    CHECK(sched.current == idle);
    tick(&sched);
    CHECK(sched.stats.idle_ticks >= 1);

    /* A manual wake (wake_tick == 0) never fires on its own. */
    sched_wake_sleepers(&sched, 10000);
    CHECK(a->state == PROC_BLOCKED);

    a->state = PROC_READY;
    sched_enqueue(&sched, a);

    /* The idle process only gives up the CPU when its slice expires. */
    for (int i = 0; i < SLICE; i++)
        tick(&sched);

    CHECK(sched.current == a);
}

static void test_kill(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct process *a, *b, *idle, *main_thread;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    idle = proc_create_fixed(&table, PROC_PID_IDLE, "IDLE", PROC_FLAG_IDLE);
    main_thread = proc_create_fixed(&table, PROC_PID_KERNEL, "KERNEL", PROC_FLAG_MAIN);
    sched_set_idle(&sched, idle);
    sched.current = main_thread;
    main_thread->state = PROC_RUNNING;

    a = spawn(&table, "A");
    b = spawn(&table, "B");
    sched_enqueue(&sched, a);
    sched_enqueue(&sched, b);

    CHECK(sched_kill(&sched, 99) == SCHED_ENOENT);
    CHECK(sched_kill(&sched, PROC_PID_IDLE) == SCHED_EPERM);
    CHECK(sched_kill(&sched, PROC_PID_KERNEL) == SCHED_EPERM);

    CHECK(sched_kill(&sched, a->pid) == SCHED_OK);
    CHECK(a->state == PROC_TERMINATED);
    CHECK(sched_ready_count(&sched) == 1);
    CHECK(sched.zombie_count == 1);
    CHECK(sched.stats.kills == 1);

    /* The reaper hands the slot back. */
    uint32_t killed_pid = a->pid;
    struct process *zombie = sched_take_zombie(&sched, 0);

    CHECK(zombie == a);
    CHECK(sched.zombie_count == 0);
    CHECK(proc_release(&table, zombie) == PROC_OK);
    CHECK(proc_lookup(&table, killed_pid) == NULL);
    CHECK(proc_live_count(&table) == 3);

    /* A queued process that is killed is never scheduled. */
    CHECK(sched_kill(&sched, b->pid) == SCHED_OK);
    main_thread->state = PROC_TERMINATED;
    tick(&sched);
    CHECK(sched.current == idle);
    CHECK(sched.zombie_count == 2);   /* the killed task and the main thread */
}

static void test_zombies(void)
{
    struct proc_table table;
    struct scheduler sched;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);

    struct process *p = spawn(&table, "Z");

    sched_add_zombie(&sched, p);
    sched_add_zombie(&sched, p);   /* no duplicates */
    CHECK(sched.zombie_count == 1);

    CHECK(sched_take_zombie(&sched, 5) == NULL);
    CHECK(sched_take_zombie(&sched, 0) == p);
    CHECK(sched_take_zombie(&sched, 0) == NULL);

    /* The zombie array cannot overflow the table size. */
    for (uint32_t i = 0; i < SCHED_MAX_ZOMBIES + 4; i++)
        sched_add_zombie(&sched, p);

    CHECK(sched.zombie_count <= SCHED_MAX_ZOMBIES);
}

static void test_preempt_lock(void)
{
    sched_preempt_enable();
    sched_preempt_enable();
    CHECK(sched_preempt_allowed());
    CHECK(sched_preempt_depth() == 0);

    sched_preempt_disable();
    sched_preempt_disable();
    CHECK(!sched_preempt_allowed());
    CHECK(sched_preempt_depth() == 2);

    sched_preempt_enable();
    CHECK(!sched_preempt_allowed());
    sched_preempt_enable();
    CHECK(sched_preempt_allowed());

    /* A tick with preemption disabled keeps the clock and the slice moving but
     * never rotates the process. */
    struct proc_table table;
    struct scheduler sched;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);

    struct process *a = spawn(&table, "A");
    struct process *b = spawn(&table, "B");

    sched_enqueue(&sched, a);
    sched_enqueue(&sched, b);
    apply(&sched, sched_on_tick(&sched, true));
    CHECK(sched.current == a);

    sched_preempt_disable();

    for (int i = 0; i < 10; i++)
        apply(&sched, sched_on_tick(&sched, false));

    CHECK(sched.current == a);
    CHECK(a->state == PROC_RUNNING);
    CHECK(sched_ready_count(&sched) == 1);
    CHECK(sched.stats.ticks == 11);

    sched_preempt_enable();

    apply(&sched, sched_on_tick(&sched, true));
    CHECK(sched.current == b);
    CHECK(sched.stats.preemptions == 1);
}

static void test_terminated_current(void)
{
    struct proc_table table;
    struct scheduler sched;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);

    struct process *a = spawn(&table, "A");
    struct process *b = spawn(&table, "B");

    sched_enqueue(&sched, a);
    sched_enqueue(&sched, b);
    tick(&sched);
    CHECK(sched.current == a);

    /* A process killed while running is switched away on the next tick. */
    a->state = PROC_TERMINATED;
    tick(&sched);
    CHECK(sched.current == b);
    CHECK(sched.zombie_count == 1);
}

static void test_wait_wake(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct process *parent, *child;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);

    parent = proc_create(&table, "PARENT", PROC_FLAG_USER);
    child = proc_create(&table, "CHILD", PROC_FLAG_USER);
    child->parent_pid = parent->pid;

    CHECK(sched_waiter_for(&sched, child) == NULL);

    parent->state = PROC_BLOCKED;
    parent->wait_pid = child->pid;
    CHECK(sched_waiter_for(&sched, child) == parent);

    parent->wait_pid = PROC_WAIT_ANY;
    CHECK(sched_waiter_for(&sched, child) == parent);

    parent->wait_pid = child->pid + 1;
    CHECK(sched_waiter_for(&sched, child) == NULL);

    /* A sleeper (wait_pid 0) is not waiting for a child. */
    parent->wait_pid = 0;
    CHECK(sched_waiter_for(&sched, child) == NULL);

    child->parent_pid = 0;
    CHECK(sched_waiter_for(&sched, child) == NULL);
    child->parent_pid = parent->pid;

    /* Waking clears the wait state and queues the parent once. */
    parent->wait_pid = child->pid;
    parent->wait_status_ptr = 0x1234;
    sched_wake(&sched, parent);
    CHECK(parent->state == PROC_READY);
    CHECK(parent->wait_pid == 0 && parent->wait_status_ptr == 0);
    CHECK(sched_ready_count(&sched) == 1);
    sched_wake(&sched, parent);
    CHECK(sched_ready_count(&sched) == 1);

    /* A delivered zombie can be removed from the queue. */
    child->state = PROC_TERMINATED;
    sched_add_zombie(&sched, child);
    CHECK(sched.zombie_count == 1);
    CHECK(sched_remove_zombie(&sched, child));
    CHECK(sched.zombie_count == 0);
    CHECK(!sched_remove_zombie(&sched, child));
}

static void block_on(struct wait_queue *queue, struct process *process)
{
    process->state = PROC_BLOCKED;
    CHECK(wait_queue_add(queue, process));
}

static void test_queue_wake(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct wait_queue queue;
    struct process *a, *b, *c, *d;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    wait_queue_init(&queue);

    a = spawn(&table, "A");
    b = spawn(&table, "B");
    c = spawn(&table, "C");
    d = spawn(&table, "D");
    CHECK(a && b && c && d);

    block_on(&queue, a);
    block_on(&queue, b);
    block_on(&queue, c);
    CHECK(wait_queue_count(&queue) == 3);

    CHECK(sched_wake_one(&sched, &queue));
    CHECK(a->state == PROC_READY);
    CHECK(!wait_queue_contains(&queue, a));
    CHECK(sched_ready_count(&sched) == 1);

    /* Waking an already runnable process must not queue it twice. */
    sched_wake(&sched, a);
    CHECK(sched_ready_count(&sched) == 1);

    CHECK(sched_wake_one(&sched, &queue));
    CHECK(b->state == PROC_READY);
    CHECK(sched_ready_count(&sched) == 2);

    CHECK(sched_wake_all(&sched, &queue) == 1);
    CHECK(c->state == PROC_READY);
    CHECK(wait_queue_empty(&queue));
    CHECK(sched_ready_count(&sched) == 3);

    /* A stale READY entry is skipped without waking it again. */
    a->state = PROC_READY;
    CHECK(wait_queue_add(&queue, a));
    block_on(&queue, d);
    CHECK(sched_wake_one(&sched, &queue));
    CHECK(d->state == PROC_READY);
    CHECK(wait_queue_empty(&queue));
    CHECK(sched_ready_count(&sched) == 4);
}

static void test_queue_timeout(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct wait_queue queue;
    struct process *timed, *event, *sleeper;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    wait_queue_init(&queue);

    timed = spawn(&table, "TIMED");
    event = spawn(&table, "EVENT");
    sleeper = spawn(&table, "SLEEPER");
    CHECK(timed && event && sleeper);

    block_on(&queue, timed);
    timed->wake_tick = 20;
    timed->wait_deadline = 20;

    block_on(&queue, event);
    event->wake_tick = 30;
    event->wait_deadline = 30;

    /* A plain sleeper has no queue membership. */
    sleeper->state = PROC_BLOCKED;
    sleeper->wake_tick = 20;

    sched_wake_sleepers(&sched, 19);
    CHECK(timed->state == PROC_BLOCKED);
    CHECK(event->state == PROC_BLOCKED);

    sched_wake_sleepers(&sched, 20);
    CHECK(timed->state == PROC_READY);
    CHECK(timed->wait_timed_out);
    CHECK(!wait_queue_contains(&queue, timed));
    CHECK(sched.stats.timeouts == 1);

    CHECK(event->state == PROC_BLOCKED);
    CHECK(wait_queue_contains(&queue, event));

    CHECK(sleeper->state == PROC_READY);
    CHECK(!sleeper->wait_timed_out);
    CHECK(sched.stats.timeouts == 1);

    /* An event wake keeps the absolute deadline for a spurious re-block. */
    sched_wake(&sched, event);
    CHECK(event->state == PROC_READY);
    CHECK(event->wake_tick == 0);
    CHECK(event->wait_deadline == 30);
    CHECK(!event->wait_timed_out);
    CHECK(!wait_queue_contains(&queue, event));
}

static void test_kill_queued(void)
{
    struct proc_table table;
    struct scheduler sched;
    struct wait_queue queue;
    struct process *victim;

    proc_table_init(&table);
    sched_reset(&sched, &table, SLICE);
    wait_queue_init(&queue);

    victim = spawn(&table, "VICTIM");
    CHECK(victim != NULL);
    block_on(&queue, victim);
    victim->wake_tick = 50;
    victim->wait_deadline = 50;

    CHECK(sched_kill(&sched, victim->pid) == SCHED_OK);
    CHECK(victim->state == PROC_TERMINATED);
    CHECK(wait_queue_empty(&queue));
    CHECK(victim->wait_queue == NULL);
    CHECK(victim->wake_tick == 0);
    CHECK(victim->wait_deadline == 0);
}

int main(void)
{
    test_queue();
    test_round_robin();
    test_single_process();
    test_yield_and_block();
    test_kill();
    test_zombies();
    test_preempt_lock();
    test_terminated_current();
    test_wait_wake();
    test_queue_wake();
    test_queue_timeout();
    test_kill_queued();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
