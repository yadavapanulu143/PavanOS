/* Host tests for the process table and state machine (kernel/lib/proc.c). */

#include <proc.h>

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

static void test_table(void)
{
    struct proc_table table;

    proc_table_init(&table);
    CHECK(proc_live_count(&table) == 0);
    CHECK(proc_lookup(&table, 1) == NULL);
    CHECK(proc_count_state(&table, PROC_FREE) == PROC_MAX);

    /* Fixed pids are reserved for the idle and main kernel threads. */
    struct process *idle = proc_create_fixed(&table, PROC_PID_IDLE, "IDLE", PROC_FLAG_IDLE);
    CHECK(idle != NULL);
    CHECK(idle->pid == 0);
    CHECK(idle->state == PROC_READY);
    CHECK(strcmp(idle->name, "IDLE") == 0);
    CHECK(proc_live_count(&table) == 1);

    struct process *main = proc_create_fixed(&table, PROC_PID_KERNEL, "KERNEL", PROC_FLAG_MAIN);
    CHECK(main != NULL);
    CHECK(main->pid == 1);
    CHECK(proc_live_count(&table) == 2);

    /* The same pid cannot be handed out twice. */
    CHECK(proc_create_fixed(&table, PROC_PID_IDLE, "DUP", 0) == NULL);

    /* Automatic pids continue after the reserved ones. */
    struct process *a = proc_create(&table, "A", PROC_FLAG_KERNEL);
    struct process *b = proc_create(&table, "B", PROC_FLAG_KERNEL);
    CHECK(a != NULL && b != NULL);
    CHECK(a->pid == 2);
    CHECK(b->pid == 3);
    CHECK(proc_lookup(&table, 2) == a);
    CHECK(proc_lookup(&table, 3) == b);
    CHECK(proc_lookup(&table, 99) == NULL);
    CHECK(proc_live_count(&table) == 4);
    CHECK(proc_count_state(&table, PROC_READY) == 4);
    CHECK(proc_at(&table, PROC_MAX) == NULL);
    CHECK(proc_at(&table, 0) != NULL);

    /* Invalid names are rejected, long names are truncated. */
    CHECK(proc_create(&table, "", 0) == NULL);
    CHECK(proc_create(&table, NULL, 0) == NULL);

    char long_name[PROC_NAME_MAX + 8];
    memset(long_name, 'X', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    CHECK(!proc_name_valid(long_name));

    struct process *c = proc_create(&table, "ABCDEFGHIJKLMNO", PROC_FLAG_KERNEL);
    CHECK(c != NULL);
    CHECK(strcmp(c->name, "ABCDEFGHIJKLMNO") == 0);

    struct process *d = proc_create(&table, "ABCDEFGHIJKLMNOPQ", PROC_FLAG_KERNEL);
    CHECK(d == NULL);   /* too long, not truncated silently */

    /* Filling the table stops further creation. */
    uint32_t created = 0;
    while (proc_create(&table, "FILL", PROC_FLAG_KERNEL) != NULL)
        created++;

    CHECK(created > 0);
    CHECK(proc_live_count(&table) == PROC_MAX);
    CHECK(proc_count_state(&table, PROC_FREE) == 0);
}

static void test_pid_wraparound(void)
{
    struct proc_table table;

    proc_table_init(&table);
    table.next_pid = 0xFFFFFFFFu;

    struct process *a = proc_create(&table, "A", 0);
    struct process *b = proc_create(&table, "B", 0);

    CHECK(a != NULL && b != NULL);
    CHECK(a->pid == 0xFFFFFFFFu);
    CHECK(b->pid == 2);   /* wraps back to the first automatic pid */
}

static void test_transitions(void)
{
    CHECK(proc_transition_allowed(PROC_FREE, PROC_READY));
    CHECK(!proc_transition_allowed(PROC_FREE, PROC_RUNNING));
    CHECK(!proc_transition_allowed(PROC_FREE, PROC_BLOCKED));

    CHECK(proc_transition_allowed(PROC_READY, PROC_RUNNING));
    CHECK(proc_transition_allowed(PROC_READY, PROC_TERMINATED));
    CHECK(!proc_transition_allowed(PROC_READY, PROC_BLOCKED));

    CHECK(proc_transition_allowed(PROC_RUNNING, PROC_READY));
    CHECK(proc_transition_allowed(PROC_RUNNING, PROC_BLOCKED));
    CHECK(proc_transition_allowed(PROC_RUNNING, PROC_TERMINATED));
    CHECK(!proc_transition_allowed(PROC_RUNNING, PROC_FREE));

    CHECK(proc_transition_allowed(PROC_BLOCKED, PROC_READY));
    CHECK(proc_transition_allowed(PROC_BLOCKED, PROC_TERMINATED));
    CHECK(!proc_transition_allowed(PROC_BLOCKED, PROC_RUNNING));

    CHECK(proc_transition_allowed(PROC_TERMINATED, PROC_FREE));
    CHECK(!proc_transition_allowed(PROC_TERMINATED, PROC_READY));

    struct proc_table table;
    struct process *process;

    proc_table_init(&table);
    process = proc_create(&table, "T", 0);
    CHECK(process != NULL);

    CHECK(proc_set_state(&table, process, PROC_RUNNING) == PROC_OK);
    CHECK(process->state == PROC_RUNNING);
    CHECK(process->slice_ticks == 0);

    process->slice_ticks = 2;
    CHECK(proc_set_state(&table, process, PROC_RUNNING) == PROC_EBADSTATE);

    CHECK(proc_set_state(&table, process, PROC_BLOCKED) == PROC_OK);
    CHECK(proc_set_state(&table, process, PROC_READY) == PROC_OK);
    CHECK(proc_set_state(&table, process, PROC_RUNNING) == PROC_OK);
    CHECK(proc_set_state(&table, process, PROC_TERMINATED) == PROC_OK);
    CHECK(proc_count_state(&table, PROC_TERMINATED) == 1);

    CHECK(proc_set_state(&table, process, PROC_READY) == PROC_EBADSTATE);
    CHECK(proc_set_state(&table, process, PROC_FREE) == PROC_OK);
    CHECK(process->state == PROC_FREE);
    CHECK(proc_live_count(&table) == 0);

    CHECK(proc_set_state(&table, process, PROC_TERMINATED) == PROC_EBADSTATE);
    CHECK(proc_set_state(&table, NULL, PROC_READY) == PROC_EINVAL);
    CHECK(proc_set_state(&table, process, (enum proc_state)9) == PROC_EINVAL);
}

static void test_lifecycle(void)
{
    struct proc_table table;

    proc_table_init(&table);

    /* Create, run, exit, reap: the slot and the pid come back. */
    for (int round = 0; round < 5; round++) {
        struct process *p = proc_create(&table, "LOOP", PROC_FLAG_KERNEL);

        CHECK(p != NULL);
        CHECK(p->state == PROC_READY);
        CHECK(p->pid == (uint32_t)(2 + round));

        CHECK(proc_set_state(&table, p, PROC_RUNNING) == PROC_OK);
        p->cpu_ticks += 7;
        p->switches += 3;
        CHECK(proc_set_state(&table, p, PROC_TERMINATED) == PROC_OK);
        CHECK(p->cpu_ticks == 7);

        CHECK(proc_release(&table, p) == PROC_OK);
        CHECK(p->state == PROC_FREE);
        CHECK(p->cpu_ticks == 0);
        CHECK(p->switches == 0);
        CHECK(p->name[0] == '\0');
        CHECK(proc_lookup(&table, (uint32_t)(2 + round)) == NULL);
        CHECK(proc_live_count(&table) == 0);
        CHECK(proc_count_state(&table, PROC_FREE) == PROC_MAX);
    }

    CHECK(proc_release(&table, NULL) == PROC_EINVAL);

    struct process *p = proc_create(&table, "ONCE", 0);
    CHECK(proc_release(&table, p) == PROC_OK);
    CHECK(proc_release(&table, p) == PROC_EBADSTATE);
}

static void test_children(void)
{
    struct proc_table table;

    proc_table_init(&table);

    struct process *parent = proc_create(&table, "PARENT", PROC_FLAG_USER);
    struct process *a = proc_create(&table, "A", PROC_FLAG_USER);
    struct process *b = proc_create(&table, "B", PROC_FLAG_USER);

    CHECK(proc_child_count(&table, parent->pid) == 0);
    CHECK(proc_find_child(&table, parent->pid, PROC_WAIT_ANY, false) == NULL);

    a->parent_pid = parent->pid;
    b->parent_pid = parent->pid;

    CHECK(proc_child_count(&table, parent->pid) == 2);
    CHECK(proc_find_child(&table, parent->pid, a->pid, false) == a);
    CHECK(proc_find_child(&table, parent->pid, b->pid, false) == b);
    CHECK(proc_find_child(&table, parent->pid, PROC_WAIT_ANY, false) == a);
    CHECK(proc_find_child(&table, parent->pid, 999, false) == NULL);
    CHECK(proc_find_child(&table, 999, PROC_WAIT_ANY, false) == NULL);
    CHECK(proc_find_child(&table, 0, PROC_WAIT_ANY, false) == NULL);

    /* Only a terminated child satisfies WAIT. */
    CHECK(proc_find_child(&table, parent->pid, PROC_WAIT_ANY, true) == NULL);
    CHECK(proc_set_state(&table, a, PROC_TERMINATED) == PROC_OK);
    CHECK(proc_find_child(&table, parent->pid, PROC_WAIT_ANY, true) == a);
    CHECK(proc_find_child(&table, parent->pid, b->pid, true) == NULL);

    /* A kernel thread never waits, so it cannot keep a zombie. */
    CHECK(proc_parent_can_wait(&table, a));
    parent->flags &= ~(uint32_t)PROC_FLAG_USER;
    CHECK(!proc_parent_can_wait(&table, a));
    parent->flags |= PROC_FLAG_USER;

    /* Neither can a parent that already died. */
    parent->state = PROC_TERMINATED;
    CHECK(!proc_parent_can_wait(&table, a));
    parent->state = PROC_RUNNING;

    /* Orphaning detaches every child, including the zombie. */
    CHECK(proc_orphan_children(&table, parent->pid) == 2);
    CHECK(a->parent_pid == 0 && b->parent_pid == 0);
    CHECK(proc_child_count(&table, parent->pid) == 0);
    CHECK(proc_orphan_children(&table, 0) == 0);

    /* Releasing a slot resets the new bookkeeping fields. */
    a->wait_pid = PROC_WAIT_ANY;
    a->wait_status_ptr = 0x1234;
    a->resources_freed = true;
    CHECK(proc_release(&table, a) == PROC_OK);
    CHECK(a->wait_pid == 0 && a->wait_status_ptr == 0);
    CHECK(!a->resources_freed && a->parent_pid == 0);
}

static void test_names(void)
{
    CHECK(strcmp(proc_state_name(PROC_FREE), "FREE") == 0);
    CHECK(strcmp(proc_state_name(PROC_READY), "READY") == 0);
    CHECK(strcmp(proc_state_name(PROC_RUNNING), "RUNNING") == 0);
    CHECK(strcmp(proc_state_name(PROC_BLOCKED), "BLOCKED") == 0);
    CHECK(strcmp(proc_state_name(PROC_TERMINATED), "TERMINATED") == 0);
    CHECK(strcmp(proc_state_name((enum proc_state)42), "?") == 0);

    CHECK(proc_name_valid("A"));
    CHECK(proc_name_valid("COUNT"));
    CHECK(!proc_name_valid(NULL));
    CHECK(!proc_name_valid(""));
    CHECK(!proc_name_valid("BAD\nNAME"));
}

int main(void)
{
    test_table();
    test_pid_wraparound();
    test_transitions();
    test_lifecycle();
    test_children();
    test_names();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
