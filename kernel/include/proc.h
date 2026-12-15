#ifndef PAVANOS_PROC_H
#define PAVANOS_PROC_H

#include <fdtable.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Process control blocks and the process table.
 *
 * Everything here is policy free and architecture free, so the state machine
 * is unit tested on the host: the scheduler (kernel/lib/sched.c) decides when a
 * process runs, the kernel thread layer (arch/x86_64/thread.c) builds the
 * stacks and switches the CPU.
 *
 * A process slot is reused after PROC_TERMINATED -> PROC_FREE, so the table is
 * a fixed array with no dynamic allocation.
 */

#define PROC_MAX          64
#define PROC_NAME_MAX     16
#define PROC_STACK_PAGES  4
#define PROC_STACK_SIZE   (PROC_STACK_PAGES * 4096u)

/* Written at the bottom of every kernel stack to detect overflow. */
#define PROC_STACK_CANARY 0x504156414E4F5321ull

#define PROC_PID_IDLE   0u
#define PROC_PID_KERNEL 1u

/* wait_pid sentinel for "any child". */
#define PROC_WAIT_ANY 0xFFFFFFFFu

/* Exit status reported for a process terminated by KILL (128 + SIGKILL). */
#define PROC_KILL_STATUS 137

enum proc_state {
    PROC_FREE = 0,     /* slot unused                       */
    PROC_READY,        /* runnable, waiting for the CPU     */
    PROC_RUNNING,      /* owns the CPU                      */
    PROC_BLOCKED,      /* waiting for a wake up tick        */
    PROC_TERMINATED,   /* finished or killed, awaiting reap */
};

/* Process flags. */
#define PROC_FLAG_IDLE   0x1u   /* runs only when nothing else is ready */
#define PROC_FLAG_KERNEL 0x2u   /* kernel thread                        */
#define PROC_FLAG_MAIN   0x4u   /* the boot context, never killed       */
#define PROC_FLAG_USER   0x8u   /* user process: ring 3, own address space */

/* First member of struct process: the entry stub receives a pointer to it. */
struct thread_start {
    void (*entry)(void *arg);
    void *arg;
};

struct wait_queue;

struct process {
    struct thread_start start;
    uint32_t pid;
    enum proc_state state;
    uint32_t flags;
    char name[PROC_NAME_MAX];

    uint64_t stack_base;      /* physical == identity virtual, 0 for boot stack */
    uint64_t stack_size;
    uint64_t rsp;             /* saved kernel stack pointer while not running   */
    uint64_t wake_tick;       /* PROC_BLOCKED: scheduler tick to wake at, 0 = manual */
    uint64_t cpu_ticks;       /* timer ticks consumed while running            */
    uint64_t switches;        /* times the process was scheduled in            */
    uint32_t slice_ticks;     /* ticks used in the current slice               */
    uint32_t entry_align;     /* RSP % 16 observed when the thread started     */
    int32_t exit_code;

    /* User processes (PROC_FLAG_USER); zero for kernel threads. */
    uint64_t pml4_phys;       /* CR3 value while the process runs              */
    uint64_t user_entry;      /* first instruction in ring 3                   */
    uint64_t user_image_size; /* flat image size in bytes                      */
    uint64_t user_stack_top;
    uint64_t user_pages;      /* user pages owned (image, stack, heap, mmap)   */
    uint64_t heap_pages;      /* pages committed to the user heap window       */
    uint64_t vm_pages;        /* pages committed to the anonymous mmap window  */
    uint32_t parent_pid;      /* creator pid, 0 when orphaned                  */
    uint32_t wait_pid;        /* BLOCKED in WAIT: target pid or PROC_WAIT_ANY  */
    uint64_t wait_status_ptr; /* user address that receives the exit status    */
    struct wait_queue *wait_queue; /* queue this process is blocked on, or NULL */
    struct process *wait_next;     /* wait queue links                         */
    struct process *wait_prev;
    uint64_t wait_deadline;   /* timed read: absolute tick deadline, 0 = none  */
    uint64_t wait_progress;   /* bytes already moved by a restarted pipe write */
    bool wait_timed_out;      /* the last timed read expired                   */
    int32_t stdin_fd;         /* descriptor for SYS_READ, -1 = console         */
    int32_t stdout_fd;        /* descriptor for SYS_WRITE, -1 = console        */
    bool resources_freed;     /* address space, fds and stack already returned */
    void *space;              /* struct uspace *                               */

    struct fd_table fds;      /* ring 3 file and directory handles             */

    struct process *next;     /* ready queue link                              */
};

struct proc_table {
    struct process slots[PROC_MAX];
    uint32_t live;            /* slots in use (FREE excluded)                  */
    uint32_t next_pid;        /* next pid to hand out                          */
};

enum {
    PROC_OK = 0,
    PROC_EINVAL = -1,
    PROC_ENOSPC = -2,        /* table full            */
    PROC_EBADSTATE = -3,     /* illegal state change  */
    PROC_ENOENT = -4,
};

void proc_table_init(struct proc_table *table);

/* Create a process with the next free pid, in PROC_READY. */
struct process *proc_create(struct proc_table *table, const char *name,
                            uint32_t flags);

/* Create a process with a reserved pid (idle, kernel/main). */
struct process *proc_create_fixed(struct proc_table *table, uint32_t pid,
                                  const char *name, uint32_t flags);

struct process *proc_lookup(struct proc_table *table, uint32_t pid);
struct process *proc_at(struct proc_table *table, uint32_t index);

bool proc_transition_allowed(enum proc_state from, enum proc_state to);

/* Move a process through the state machine. PROC_FREE is only reachable from
 * PROC_TERMINATED and returns the slot to the pool. */
int proc_set_state(struct proc_table *table, struct process *process,
                   enum proc_state next);

/* Destroy a slot from any state (reaper and failed-creation cleanup). */
int proc_release(struct proc_table *table, struct process *process);

uint32_t proc_count_state(const struct proc_table *table, enum proc_state state);
uint32_t proc_live_count(const struct proc_table *table);
const char *proc_state_name(enum proc_state state);
bool proc_name_valid(const char *name);

/* Parent-child bookkeeping. `pid` may be PROC_WAIT_ANY to match any child.
 * proc_find_child() returns the first matching live child, optionally only a
 * terminated (zombie) one. */
struct process *proc_find_child(struct proc_table *table, uint32_t parent_pid,
                                uint32_t pid, bool terminated_only);
uint32_t proc_child_count(const struct proc_table *table, uint32_t parent_pid);

/* Orphan every live child of `parent_pid` (parent_pid := 0) and return how
 * many were changed. Orphans are reaped by the kernel when they exit. */
uint32_t proc_orphan_children(struct proc_table *table, uint32_t parent_pid);

/* True when the child has a live user-mode parent that could still call
 * WAIT. Kernel threads and dead parents never wait. */
bool proc_parent_can_wait(struct proc_table *table,
                          const struct process *child);

#endif
