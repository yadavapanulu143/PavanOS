#ifndef PAVANOS_SCHED_H
#define PAVANOS_SCHED_H

#include <proc.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Round-robin scheduler policy.
 *
 * This file knows nothing about the CPU: it owns the ready queue, the tick
 * accounting and the decision "who runs next". arch/x86_64/thread.c applies
 * the decision by switching stacks, which keeps the policy unit testable on
 * the host.
 *
 * Every runnable process is queued once. A process that is running is *not*
 * in the queue; it is re-queued when its slice expires or when it yields.
 * The idle process is never queued: sched_pick() falls back to it when the
 * queue is empty, so it only runs when nothing else can.
 */

#define SCHED_SLICE_TICKS 3
#define SCHED_MAX_ZOMBIES PROC_MAX

enum {
    SCHED_OK = 0,
    SCHED_ENOENT = -1,
    SCHED_EPERM = -2,        /* idle or main process, cannot be killed */
    SCHED_ENOSPC = -3,
};

struct sched_stats {
    uint64_t ticks;            /* timer ticks seen                     */
    uint64_t switches;         /* stack switches performed             */
    uint64_t yields;           /* voluntary yields                     */
    uint64_t preemptions;      /* slice expiries                       */
    uint64_t blocks;           /* blocking calls                       */
    uint64_t wakes;            /* sleepers made runnable               */
    uint64_t timeouts;         /* timed wait queues that expired       */
    uint64_t kills;            /* processes terminated by request      */
    uint64_t reaps;            /* terminated processes reclaimed       */
    uint64_t idle_ticks;       /* ticks spent in the idle process      */
    uint64_t aligned_entries;  /* threads entered with RSP % 16 == 8   */
    uint64_t misaligned_entries;
    uint64_t stack_overflows;  /* canary corruption detected           */
};

struct scheduler {
    struct proc_table *table;
    struct process *current;
    struct process *idle;
    struct process *ready_head;
    struct process *ready_tail;
    struct process *zombies[SCHED_MAX_ZOMBIES];
    uint32_t zombie_count;
    uint32_t slice_ticks;
    uint64_t tick_count;
    struct sched_stats stats;
};

struct sched_decision {
    struct process *next;   /* NULL: nobody to run           */
    bool switch_now;
};

void sched_reset(struct scheduler *sched, struct proc_table *table,
                 uint32_t slice_ticks);
void sched_set_idle(struct scheduler *sched, struct process *idle);

struct process *sched_current(const struct scheduler *sched);
uint32_t sched_ready_count(const struct scheduler *sched);
bool sched_queue_empty(const struct scheduler *sched);

void sched_enqueue(struct scheduler *sched, struct process *process);
bool sched_dequeue(struct scheduler *sched, struct process *process);
struct process *sched_pick(struct scheduler *sched);

/* One timer tick: accounts the current process, wakes sleepers and decides
 * whether the slice expired. `may_preempt` is false inside a critical section
 * or before the scheduler starts: the clock still advances, the slice still
 * grows, but no process is moved to the ready queue. */
struct sched_decision sched_on_tick(struct scheduler *sched, bool may_preempt);

/* Voluntary give-up: the caller has already set the state to READY, BLOCKED
 * or TERMINATED. */
struct sched_decision sched_on_yield(struct scheduler *sched);

void sched_wake_sleepers(struct scheduler *sched, uint64_t now);
int sched_block_ticks(struct scheduler *sched, uint64_t ticks, uint64_t now);

int sched_kill(struct scheduler *sched, uint32_t pid);
void sched_add_zombie(struct scheduler *sched, struct process *process);
struct process *sched_take_zombie(struct scheduler *sched, uint32_t index);
bool sched_remove_zombie(struct scheduler *sched, struct process *process);

/* The blocked parent waiting for `child` (specific pid or any child), or
 * NULL. Used by the exit path to hand the result to a blocked WAIT. */
struct process *sched_waiter_for(const struct scheduler *sched,
                                 const struct process *child);

/* Make a blocked process runnable again (WAIT wake-up, not a timer wake). */
void sched_wake(struct scheduler *sched, struct process *process);

/* Wake the oldest blocked waiter on `queue`; false when the queue is empty or
 * every entry was stale.  The event wake clears the timer deadline. */
bool sched_wake_one(struct scheduler *sched, struct wait_queue *queue);

/* Wake every blocked waiter on `queue`; returns how many were woken. */
uint32_t sched_wake_all(struct scheduler *sched, struct wait_queue *queue);

/* Asynchronous preemption is suppressed while the depth is non zero; a
 * voluntary yield is always honoured. */
void sched_preempt_disable(void);
void sched_preempt_enable(void);
bool sched_preempt_allowed(void);
uint32_t sched_preempt_depth(void);

#endif
