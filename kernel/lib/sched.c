#include <sched.h>

#include <kstring.h>
#include <wait_queue.h>

static uint32_t preempt_depth;

void sched_reset(struct scheduler *sched, struct proc_table *table,
                 uint32_t slice_ticks)
{
    if (sched == NULL)
        return;

    memset(sched, 0, sizeof(*sched));

    sched->table = table;
    sched->slice_ticks = slice_ticks != 0 ? slice_ticks : SCHED_SLICE_TICKS;
    preempt_depth = 0;
}

void sched_set_idle(struct scheduler *sched, struct process *idle)
{
    if (sched != NULL)
        sched->idle = idle;
}

struct process *sched_current(const struct scheduler *sched)
{
    return sched != NULL ? sched->current : NULL;
}

uint32_t sched_ready_count(const struct scheduler *sched)
{
    uint32_t count = 0;

    if (sched == NULL)
        return 0;

    for (const struct process *p = sched->ready_head; p != NULL; p = p->next)
        count++;

    return count;
}

bool sched_queue_empty(const struct scheduler *sched)
{
    return sched == NULL || sched->ready_head == NULL;
}

void sched_enqueue(struct scheduler *sched, struct process *process)
{
    if (sched == NULL || process == NULL)
        return;

    /* A thread may sit in the ready queue only once, otherwise a double
     * enqueue would fork the list and schedule it twice. */
    for (const struct process *queued = sched->ready_head; queued != NULL;
         queued = queued->next) {
        if (queued == process)
            return;
    }

    process->next = NULL;

    if (sched->ready_tail != NULL)
        sched->ready_tail->next = process;
    else
        sched->ready_head = process;

    sched->ready_tail = process;
}

bool sched_dequeue(struct scheduler *sched, struct process *process)
{
    if (sched == NULL || process == NULL)
        return false;

    struct process *previous = NULL;

    for (struct process *p = sched->ready_head; p != NULL; p = p->next) {
        if (p != process) {
            previous = p;
            continue;
        }

        if (previous != NULL)
            previous->next = p->next;
        else
            sched->ready_head = p->next;

        if (sched->ready_tail == p)
            sched->ready_tail = previous;

        p->next = NULL;
        return true;
    }

    return false;
}

struct process *sched_pick(struct scheduler *sched)
{
    if (sched == NULL)
        return NULL;

    while (sched->ready_head != NULL) {
        struct process *p = sched->ready_head;

        sched->ready_head = p->next;
        if (sched->ready_head == NULL)
            sched->ready_tail = NULL;
        p->next = NULL;

        /* Skip entries that were killed while queued. */
        if (p->state != PROC_READY)
            continue;

        return p;
    }

    /* Nothing runnable: the idle process covers the gap. */
    if (sched->idle != NULL && sched->idle->state != PROC_TERMINATED)
        return sched->idle;

    return NULL;
}

void sched_wake_sleepers(struct scheduler *sched, uint64_t now)
{
    if (sched == NULL || sched->table == NULL)
        return;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *p = &sched->table->slots[i];

        if (p->state != PROC_BLOCKED || p->wake_tick == 0)
            continue;

        if (p->wake_tick > now)
            continue;

        /* A timed read is on a wait queue as well: detach it before the
         * process becomes runnable so a later event cannot wake it twice. */
        bool timed_out = p->wait_queue != NULL;

        if (p->wait_queue != NULL)
            wait_queue_remove(p->wait_queue, p);

        p->wake_tick = 0;
        p->wait_timed_out = timed_out;

        if (timed_out)
            sched->stats.timeouts++;

        p->state = PROC_READY;
        p->slice_ticks = 0;
        sched_enqueue(sched, p);
        sched->stats.wakes++;
    }
}

struct sched_decision sched_on_tick(struct scheduler *sched, bool may_preempt)
{
    struct sched_decision decision = { NULL, false };

    if (sched == NULL)
        return decision;

    sched->stats.ticks++;
    sched->tick_count++;
    sched_wake_sleepers(sched, sched->tick_count);

    struct process *current = sched->current;

    if (current == NULL) {
        decision.next = may_preempt ? sched_pick(sched) : NULL;
        decision.switch_now = decision.next != NULL;
        return decision;
    }

    current->cpu_ticks++;
    current->slice_ticks++;

    if (current->state == PROC_TERMINATED) {
        /* Killed from another context while it was running. */
        decision.next = may_preempt ? sched_pick(sched) : NULL;
        decision.switch_now = decision.next != NULL && decision.next != current;
        return decision;
    }

    if (current->state == PROC_BLOCKED) {
        /* A blocked process must not keep the CPU. This only happens when a
         * yield was deferred, so recover on the next tick. */
        decision.next = may_preempt ? sched_pick(sched) : NULL;
        decision.switch_now = decision.next != NULL && decision.next != current;
        return decision;
    }

    if (may_preempt && current->state == PROC_RUNNING &&
        current->slice_ticks >= sched->slice_ticks && sched_ready_count(sched) > 0) {
        sched->stats.preemptions++;
        current->state = PROC_READY;
        current->slice_ticks = 0;
        sched_enqueue(sched, current);

        struct process *next = sched_pick(sched);

        if (next != NULL) {
            decision.next = next;
            decision.switch_now = next != current;
        }

        return decision;
    }

    if ((current->flags & PROC_FLAG_IDLE) != 0)
        sched->stats.idle_ticks++;

    return decision;
}

struct sched_decision sched_on_yield(struct scheduler *sched)
{
    struct sched_decision decision = { NULL, false };

    if (sched == NULL)
        return decision;

    struct process *current = sched->current;

    if (current == NULL) {
        decision.next = sched_pick(sched);
        decision.switch_now = decision.next != NULL;
        return decision;
    }

    if (current->state == PROC_RUNNING) {
        sched->stats.yields++;
        current->state = PROC_READY;
        current->slice_ticks = 0;
        sched_enqueue(sched, current);
    } else if (current->state == PROC_BLOCKED) {
        sched->stats.blocks++;
    }

    struct process *next = sched_pick(sched);

    if (next == NULL)
        next = sched->idle;

    if (next == NULL)
        return decision;

    decision.next = next;
    decision.switch_now = next != current;
    return decision;
}

int sched_block_ticks(struct scheduler *sched, uint64_t ticks, uint64_t now)
{
    if (sched == NULL || sched->current == NULL)
        return SCHED_ENOENT;

    if (ticks == 0)
        return SCHED_OK;

    uint64_t deadline = now + ticks;

    /* A sleep longer than the tick counter can express must not wrap and
     * wake immediately.  UINT64_MAX is the "no timer wake" sentinel. */
    if (deadline < now)
        deadline = UINT64_MAX;

    sched->current->wake_tick = deadline;
    sched->current->wait_timed_out = false;
    sched->current->state = PROC_BLOCKED;
    return SCHED_OK;
}

int sched_kill(struct scheduler *sched, uint32_t pid)
{
    if (sched == NULL || sched->table == NULL)
        return SCHED_ENOENT;

    struct process *victim = proc_lookup(sched->table, pid);

    if (victim == NULL)
        return SCHED_ENOENT;

    if ((victim->flags & (PROC_FLAG_IDLE | PROC_FLAG_MAIN)) != 0)
        return SCHED_EPERM;

    if (victim->state == PROC_TERMINATED)
        return SCHED_OK;

    if (victim != sched->current) {
        sched_dequeue(sched, victim);
        victim->state = PROC_TERMINATED;
        sched_add_zombie(sched, victim);
    } else {
        /* The caller yields; the ISR queues it for the reaper. */
        victim->state = PROC_TERMINATED;
    }

    victim->exit_code = PROC_KILL_STATUS;
    victim->wait_pid = 0;
    victim->wait_status_ptr = 0;

    if (victim->wait_queue != NULL)
        wait_queue_remove(victim->wait_queue, victim);

    victim->wake_tick = 0;
    victim->wait_deadline = 0;
    victim->wait_progress = 0;
    victim->wait_timed_out = false;
    victim->stdin_fd = -1;
    victim->stdout_fd = -1;

    sched->stats.kills++;
    return SCHED_OK;
}

void sched_add_zombie(struct scheduler *sched, struct process *process)
{
    if (sched == NULL || process == NULL)
        return;

    if (sched->zombie_count >= SCHED_MAX_ZOMBIES)
        return;

    for (uint32_t i = 0; i < sched->zombie_count; i++) {
        if (sched->zombies[i] == process)
            return;
    }

    sched->zombies[sched->zombie_count++] = process;
}

struct process *sched_take_zombie(struct scheduler *sched, uint32_t index)
{
    if (sched == NULL || index >= sched->zombie_count)
        return NULL;

    struct process *process = sched->zombies[index];

    sched->zombie_count--;
    sched->zombies[index] = sched->zombies[sched->zombie_count];
    sched->zombies[sched->zombie_count] = NULL;

    return process;
}

bool sched_remove_zombie(struct scheduler *sched, struct process *process)
{
    if (sched == NULL || process == NULL)
        return false;

    for (uint32_t i = 0; i < sched->zombie_count; i++) {
        if (sched->zombies[i] != process)
            continue;

        sched_take_zombie(sched, i);
        return true;
    }

    return false;
}

struct process *sched_waiter_for(const struct scheduler *sched,
                                 const struct process *child)
{
    if (sched == NULL || sched->table == NULL || child == NULL ||
        child->parent_pid == 0)
        return NULL;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *parent = &sched->table->slots[i];

        if (parent->state != PROC_BLOCKED || parent->pid != child->parent_pid)
            continue;

        if (parent->wait_pid == child->pid ||
            parent->wait_pid == PROC_WAIT_ANY)
            return parent;
    }

    return NULL;
}

void sched_wake(struct scheduler *sched, struct process *process)
{
    if (sched == NULL || process == NULL)
        return;

    if (process->wait_queue != NULL)
        wait_queue_remove(process->wait_queue, process);

    process->wait_pid = 0;
    process->wait_status_ptr = 0;
    process->wake_tick = 0;
    process->wait_timed_out = false;

    /* An event that races with a timeout may find the process already
     * runnable.  It must not be queued twice. */
    if (process->state == PROC_READY || process->state == PROC_RUNNING)
        return;

    if (process->state != PROC_BLOCKED)
        return;

    process->state = PROC_READY;
    process->slice_ticks = 0;

    sched_enqueue(sched, process);
    sched->stats.wakes++;
}

bool sched_wake_one(struct scheduler *sched, struct wait_queue *queue)
{
    if (sched == NULL || queue == NULL)
        return false;

    while (!wait_queue_empty(queue)) {
        struct process *process = wait_queue_pop(queue);

        if (process == NULL || process->state != PROC_BLOCKED)
            continue;

        sched_wake(sched, process);
        return true;
    }

    return false;
}

uint32_t sched_wake_all(struct scheduler *sched, struct wait_queue *queue)
{
    if (sched == NULL || queue == NULL)
        return 0;

    uint32_t woken = 0;

    while (!wait_queue_empty(queue)) {
        struct process *process = wait_queue_pop(queue);

        if (process == NULL || process->state != PROC_BLOCKED)
            continue;

        sched_wake(sched, process);
        woken++;
    }

    return woken;
}

void sched_preempt_disable(void)
{
    preempt_depth++;
}

void sched_preempt_enable(void)
{
    if (preempt_depth > 0)
        preempt_depth--;
}

bool sched_preempt_allowed(void)
{
    return preempt_depth == 0;
}

uint32_t sched_preempt_depth(void)
{
    return preempt_depth;
}
