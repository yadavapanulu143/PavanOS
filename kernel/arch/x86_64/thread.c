/*
 * Kernel threads: stacks, initial frames and the context switch.
 *
 * The switch itself is performed by the interrupt return path. This file
 * decides who runs next (with the policy in kernel/lib/sched.c), saves the
 * outgoing stack pointer in its PCB and returns the incoming one, which
 * isr_common loads before restoring the registers and executing iretq.
 */

#include <thread.h>

#include <io.h>
#include <kstring.h>
#include <keyboard.h>
#include <pmm.h>
#include <user.h>
#include <ipc.h>
#include <user_fs.h>
#include <wait_queue.h>

#define RFLAGS_IF 0x200ull

extern void thread_entry_stub(void);

static struct proc_table procs;
static struct scheduler sched;
static bool scheduler_ready;
static uint32_t overflow_count;

static void idle_main(void *arg);
static void thread_return(void);
static void thread_reap(void);
static void thread_finish(struct process *process, int status);
static void thread_deliver_exit(struct process *child);

static void idle_main(void *arg)
{
    (void)arg;

    for (;;)
        __asm__ volatile("sti; hlt");
}

/* Safety net: a thread whose entry point returns terminates itself. */
static void thread_return(void)
{
    thread_exit(0);
}

static uint64_t build_initial_frame(struct process *process)
{
    uint64_t top = process->stack_base + process->stack_size;
    uint64_t frame_addr = top - sizeof(struct interrupt_frame) - 8;
    struct interrupt_frame *frame = (struct interrupt_frame *)(uintptr_t)frame_addr;
    uint64_t entry_rsp = top - 8;

    memset(frame, 0, sizeof(*frame));

    /* The ABI expects RSP % 16 == 8 at a function entry, with the return
     * address in place, so the stub starts at the top of the stack. The frame
     * carries that value in its rsp slot and a matching ss slot: iretq uses
     * them when it returns through a privilege level frame, and ignores them
     * otherwise, so the thread starts at a valid stack either way. */
    *(uint64_t *)(uintptr_t)entry_rsp = (uint64_t)(uintptr_t)thread_return;

    frame->rip = (uint64_t)(uintptr_t)thread_entry_stub;
    frame->cs = THREAD_KERNEL_CS;
    frame->rflags = RFLAGS_IF | 0x2ull;
    frame->rsp = entry_rsp;
    frame->ss = THREAD_KERNEL_SS;
    frame->rdi = (uint64_t)(uintptr_t)&process->start;

    return frame_addr;
}

static struct process *create_thread(const char *name, void (*entry)(void *),
                                     void *arg, uint32_t flags, uint32_t pid,
                                     bool fixed_pid)
{
    struct process *process;

    if (fixed_pid)
        process = proc_create_fixed(&procs, pid, name, flags);
    else
        process = proc_create(&procs, name, flags);

    if (process == NULL)
        return NULL;

    void *stack = pmm_alloc_pages(PROC_STACK_PAGES);

    if (stack == NULL) {
        proc_release(&procs, process);
        return NULL;
    }

    process->stack_base = (uint64_t)(uintptr_t)stack;
    process->stack_size = PROC_STACK_SIZE;
    process->start.entry = entry;
    process->start.arg = arg;
    process->exit_code = 0;
    process->stdin_fd = -1;
    process->stdout_fd = -1;
    *(volatile uint64_t *)stack = PROC_STACK_CANARY;

    process->rsp = build_initial_frame(process);
    process->state = PROC_READY;

    return process;
}

int thread_init(void)
{
    proc_table_init(&procs);
    sched_reset(&sched, &procs, SCHED_SLICE_TICKS);

    struct process *idle = create_thread("IDLE", idle_main, NULL,
                                         PROC_FLAG_IDLE | PROC_FLAG_KERNEL,
                                         PROC_PID_IDLE, true);

    if (idle == NULL)
        return THREAD_ENOMEM;

    idle->state = PROC_READY;
    sched_set_idle(&sched, idle);

    isr_set_scheduler_hook(thread_schedule_from_isr);
    return THREAD_OK;
}

void thread_start(void)
{
    if (scheduler_ready)
        return;

    struct process *main_thread =
        proc_create_fixed(&procs, PROC_PID_KERNEL, "KERNEL",
                          PROC_FLAG_KERNEL | PROC_FLAG_MAIN);

    if (main_thread == NULL)
        return;

    main_thread->state = PROC_RUNNING;
    main_thread->entry_align = 8;   /* kmain was entered by a call */
    sched.current = main_thread;
    scheduler_ready = true;

    /* Capture the boot context as a thread: the first yield stores our RSP. */
    thread_yield();
}

bool thread_active(void)
{
    return scheduler_ready;
}

struct process *thread_current(void)
{
    return sched.current;
}

const struct scheduler *thread_scheduler(void)
{
    return &sched;
}

struct proc_table *thread_table(void)
{
    return &procs;
}

int thread_spawn(const char *name, void (*entry)(void *), void *arg)
{
    if (!scheduler_ready || entry == NULL || !proc_name_valid(name))
        return THREAD_EINVAL;

    uint64_t flags = irq_save();
    struct process *process = create_thread(name, entry, arg, PROC_FLAG_KERNEL, 0,
                                            false);

    if (process == NULL) {
        irq_restore(flags);
        return proc_live_count(&procs) >= PROC_MAX ? THREAD_ENOSPC : THREAD_ENOMEM;
    }

    sched_enqueue(&sched, process);
    irq_restore(flags);

    return (int)process->pid;
}

static int apply_seeds(struct process *process, const struct fd_seed *seeds,
                       int seed_count, int stdin_fd, int stdout_fd)
{
    if (seed_count < 0 || seed_count > FD_MAX)
        return -1;

    for (int i = 0; i < seed_count; i++) {
        if (seeds == NULL || seeds[i].fd < 0 || seeds[i].fd >= FD_MAX ||
            seeds[i].entry.kind == FD_KIND_NONE)
            return -1;

        if (fd_install(&process->fds, seeds[i].fd, &seeds[i].entry) != FD_OK)
            return -1;

        ipc_fd_retain(&seeds[i].entry);
    }

    if (stdin_fd >= 0 && fd_get(&process->fds, stdin_fd) == NULL)
        return -1;

    if (stdout_fd >= 0 && fd_get(&process->fds, stdout_fd) == NULL)
        return -1;

    process->stdin_fd = stdin_fd;
    process->stdout_fd = stdout_fd;
    return 0;
}

static void discard_process(struct process *process)
{
    user_fs_release(process);
    user_release(process);
    pmm_free_pages((void *)(uintptr_t)process->stack_base, PROC_STACK_PAGES);
    proc_release(&procs, process);
}

int thread_spawn_user_seeded(const char *name, const struct user_image *image,
                             const struct fd_seed *seeds, int seed_count,
                             int stdin_fd, int stdout_fd, int *image_status)
{
    if (!scheduler_ready || image == NULL || !proc_name_valid(name))
        return USER_EINVAL;

    uint64_t flags = irq_save();
    struct process *process =
        create_thread(name, NULL, NULL, PROC_FLAG_USER, 0, false);

    if (process == NULL) {
        irq_restore(flags);
        return proc_live_count(&procs) >= PROC_MAX ? USER_ENOSPC
                                                   : USER_ENOMEM;
    }

    int rc = user_setup(process, image, image_status);

    if (rc == USER_OK && apply_seeds(process, seeds, seed_count, stdin_fd,
                                     stdout_fd) != 0)
        rc = USER_EINVAL;

    if (rc != USER_OK) {
        discard_process(process);
        irq_restore(flags);
        return rc;
    }

    keyboard_reset_reader();
    sched_enqueue(&sched, process);
    irq_restore(flags);

    return (int)process->pid;
}

int thread_spawn_user(const char *name, const struct user_image *image,
                      int *image_status)
{
    return thread_spawn_user_seeded(name, image, NULL, 0, -1, -1,
                                    image_status);
}

int thread_spawn_elf_seeded(const char *name, const void *image, uint64_t size,
                            int argc, const char *const *argv,
                            const struct fd_seed *seeds, int seed_count,
                            int stdin_fd, int stdout_fd, int *elf_status)
{
    if (!scheduler_ready || image == NULL || !proc_name_valid(name))
        return USER_EINVAL;

    uint64_t flags = irq_save();
    struct process *process =
        create_thread(name, NULL, NULL, PROC_FLAG_USER, 0, false);

    if (process == NULL) {
        irq_restore(flags);
        return proc_live_count(&procs) >= PROC_MAX ? USER_ENOSPC
                                                   : USER_ENOMEM;
    }

    int rc = user_setup_elf(process, image, size, argc, argv, elf_status);

    if (rc == USER_OK && apply_seeds(process, seeds, seed_count, stdin_fd,
                                     stdout_fd) != 0)
        rc = USER_EINVAL;

    if (rc != USER_OK) {
        discard_process(process);
        irq_restore(flags);
        return rc;
    }

    keyboard_reset_reader();
    sched_enqueue(&sched, process);
    irq_restore(flags);

    return (int)process->pid;
}

int thread_spawn_elf(const char *name, const void *image, uint64_t size,
                     int argc, const char *const *argv, int *elf_status)
{
    return thread_spawn_elf_seeded(name, image, size, argc, argv, NULL, 0,
                                   -1, -1, elf_status);
}

uint64_t thread_exit_current(struct interrupt_frame *frame, int status)
{
    if (!scheduler_ready || sched.current == NULL)
        return 0;

    thread_finish(sched.current, status);

    return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
}

void thread_block_ticks(uint64_t ticks)
{
    if (!scheduler_ready)
        return;

    sched_block_ticks(&sched, ticks, sched.tick_count);
}

void thread_yield(void)
{
    __asm__ volatile("int $48" : : : "memory");
}

void thread_sleep(uint64_t ticks)
{
    if (!scheduler_ready) {
        for (uint64_t i = 0; i < ticks; i++)
            __asm__ volatile("sti; hlt");
        return;
    }

    uint64_t flags = irq_save();

    sched_block_ticks(&sched, ticks, sched.tick_count);
    irq_restore(flags);

    __asm__ volatile("int $48" : : : "memory");
}

bool thread_block_on_queue(struct wait_queue *queue, uint64_t deadline)
{
    if (!scheduler_ready || sched.current == NULL || queue == NULL)
        return false;

    uint64_t flags = irq_save();
    struct process *process = sched.current;
    bool added = false;

    if (process->state == PROC_RUNNING &&
        wait_queue_add(queue, process)) {
        process->wake_tick = deadline;
        process->wait_deadline = deadline;
        process->wait_timed_out = false;
        process->state = PROC_BLOCKED;
        process->slice_ticks = 0;
        added = true;
    }

    irq_restore(flags);
    return added;
}

bool thread_wake_queue_one(struct wait_queue *queue)
{
    if (!scheduler_ready)
        return false;

    uint64_t flags = irq_save();
    bool woken = sched_wake_one(&sched, queue);

    irq_restore(flags);
    return woken;
}

uint32_t thread_wake_queue_all(struct wait_queue *queue)
{
    if (!scheduler_ready)
        return 0;

    uint64_t flags = irq_save();
    uint32_t woken = sched_wake_all(&sched, queue);

    irq_restore(flags);
    return woken;
}

void thread_wake_process(struct process *process)
{
    if (!scheduler_ready || process == NULL)
        return;

    uint64_t flags = irq_save();

    sched_wake(&sched, process);
    irq_restore(flags);
}

uint64_t thread_now_ticks(void)
{
    return scheduler_ready ? sched.tick_count : 0;
}

int thread_kill_from_irq(uint32_t pid)
{
    if (!scheduler_ready)
        return THREAD_ENOTREADY;

    uint64_t flags = irq_save();
    struct process *victim = proc_lookup(&procs, pid);
    int rc = sched_kill(&sched, pid);

    if (rc == SCHED_OK && victim != NULL) {
        proc_orphan_children(&procs, victim->pid);
        thread_deliver_exit(victim);
    }

    irq_restore(flags);

    /* A terminated current process keeps running until the next timer tick
     * switches away from it; the IRQ handler must not change stacks. */
    switch (rc) {
    case SCHED_OK:
        return THREAD_OK;
    case SCHED_ENOENT:
        return THREAD_ENOENT;
    case SCHED_EPERM:
        return THREAD_EPERM;
    default:
        return THREAD_EINVAL;
    }
}

void thread_exit(int status)
{
    uint64_t flags = irq_save();

    if (sched.current != NULL)
        thread_finish(sched.current, status);

    irq_restore(flags);

    for (;;)
        __asm__ volatile("int $48; hlt" : : : "memory");
}

int thread_kill(uint32_t pid)
{
    uint64_t flags = irq_save();
    struct process *victim = proc_lookup(&procs, pid);
    bool self = victim != NULL && victim == sched.current;
    int rc = sched_kill(&sched, pid);

    if (rc == SCHED_OK && victim != NULL && !self) {
        proc_orphan_children(&procs, victim->pid);
        thread_deliver_exit(victim);
    }

    irq_restore(flags);

    if (rc == SCHED_OK && self)
        thread_exit(PROC_KILL_STATUS);

    switch (rc) {
    case SCHED_OK:
        return THREAD_OK;
    case SCHED_ENOENT:
        return THREAD_ENOENT;
    case SCHED_EPERM:
        return THREAD_EPERM;
    default:
        return THREAD_EINVAL;
    }
}

void thread_note_entry(uint64_t rsp)
{
    uint32_t align = (uint32_t)(rsp & 15u);

    if (sched.current != NULL)
        sched.current->entry_align = align;

    if (align == 8)
        sched.stats.aligned_entries++;
    else
        sched.stats.misaligned_entries++;
}

uint32_t thread_check_stacks(void)
{
    overflow_count = 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        const struct process *p = &procs.slots[i];

        if (p->state == PROC_FREE || p->stack_base == 0 || p->stack_size == 0)
            continue;

        if (*(volatile const uint64_t *)(uintptr_t)p->stack_base != PROC_STACK_CANARY)
            overflow_count++;
    }

    sched.stats.stack_overflows = overflow_count;
    return overflow_count;
}

const char *thread_status_string(int status)
{
    switch (status) {
    case THREAD_OK:
        return "ok";
    case THREAD_EINVAL:
        return "invalid request";
    case THREAD_ENOMEM:
        return "out of memory";
    case THREAD_EPERM:
        return "operation not permitted";
    case THREAD_ENOENT:
        return "no such process";
    case THREAD_ENOTREADY:
        return "scheduler not running";
    case THREAD_ENOSPC:
        return "process table full";
    default:
        return "unknown error";
    }
}

/* Return the address space, file descriptors and kernel stack exactly once.
 * The PCB stays behind as a zombie until the parent waits for it. */
static void thread_release_resources(struct process *process)
{
    if (process == NULL || process->resources_freed)
        return;

    if ((process->flags & PROC_FLAG_USER) != 0) {
        keyboard_release_reader((int)process->pid);
        user_fs_release(process);
        user_release(process);
    }

    if (process->stack_base != 0 && process->stack_size != 0) {
        pmm_free_pages((void *)(uintptr_t)process->stack_base,
                       process->stack_size / PMM_PAGE_SIZE);
        process->stack_base = 0;
        process->stack_size = 0;
    }

    process->resources_freed = true;
}

/* Mark a process terminated, orphan its children and hand its status to a
 * blocked parent. Safe from the exiting process itself: nothing here frees
 * the stack the caller is standing on. */
static void thread_finish(struct process *process, int status)
{
    process->state = PROC_TERMINATED;
    process->exit_code = status;
    process->wait_pid = 0;
    process->wait_status_ptr = 0;

    if (process->wait_queue != NULL)
        wait_queue_remove(process->wait_queue, process);

    process->wake_tick = 0;
    process->wait_deadline = 0;
    process->wait_progress = 0;
    process->wait_timed_out = false;
    process->stdin_fd = -1;
    process->stdout_fd = -1;

    proc_orphan_children(&procs, process->pid);
    sched_add_zombie(&sched, process);
    thread_deliver_exit(process);
}

/* A blocked WAIT cannot resume in kernel mode: the saved frame is a ring 3
 * frame, so the exiting child writes the result into it and wakes the parent.
 * The child is then detached (parent_pid = 0) and released by the reaper. */
static void thread_deliver_exit(struct process *child)
{
    struct process *waiter = sched_waiter_for(&sched, child);

    if (waiter == NULL || waiter->rsp == 0)
        return;

    bool stored = true;

    if (waiter->wait_status_ptr != 0)
        stored = user_store_u32(waiter, waiter->wait_status_ptr,
                                (uint32_t)child->exit_code);

    struct interrupt_frame *frame =
        (struct interrupt_frame *)(uintptr_t)waiter->rsp;

    frame->rax = stored ? (uint64_t)child->pid
                        : (uint64_t)(int64_t)-SYS_EFAULT;

    child->parent_pid = 0;
    sched_wake(&sched, waiter);
}

/* Reap one zombie from another process's context (a successful WAIT). */
int thread_reap_child(struct process *child, int *status)
{
    if (child == NULL || child == sched.current ||
        child->state != PROC_TERMINATED)
        return -1;

    if (status != NULL)
        *status = child->exit_code;

    thread_release_resources(child);
    sched_remove_zombie(&sched, child);
    proc_release(&procs, child);
    sched.stats.reaps++;

    return 0;
}

static void thread_reap(void)
{
    for (uint32_t i = 0; i < sched.zombie_count;) {
        struct process *zombie = sched.zombies[i];

        if (zombie == sched.current) {
            i++;
            continue;
        }

        thread_release_resources(zombie);

        /* A live user-mode parent may still call WAIT, so the PCB stays. */
        if (proc_parent_can_wait(&procs, zombie)) {
            i++;
            continue;
        }

        sched_take_zombie(&sched, i);
        proc_release(&procs, zombie);
        sched.stats.reaps++;
    }
}

/* Apply a scheduling decision: save the outgoing RSP and return the incoming
 * one, or 0 when the interrupted thread keeps the CPU. */
static uint64_t thread_apply(struct scheduler *scheduler,
                             struct sched_decision decision,
                             struct interrupt_frame *frame)
{
    struct process *current = scheduler->current;

    if (decision.next == NULL)
        return 0;

    /* The scheduler may hand the CPU back to the interrupted thread (it was
     * the only runnable one). It is still not queued, so mark it running. */
    if (decision.next == current) {
        decision.next->state = PROC_RUNNING;
        decision.next->slice_ticks = 0;
        return 0;
    }

    if (!decision.switch_now)
        return 0;

    if (current != NULL) {
        if (current->state == PROC_TERMINATED)
            sched_add_zombie(scheduler, current);

        current->rsp = (uint64_t)(uintptr_t)frame;
    }

    decision.next->state = PROC_RUNNING;
    decision.next->slice_ticks = 0;
    decision.next->switches++;
    scheduler->current = decision.next;
    scheduler->stats.switches++;

    /* Ring 3 needs its own page tables and kernel stack (TSS.RSP0); kernel
     * threads get the kernel address space back. */
    user_switch_to(decision.next);

    return decision.next->rsp;
}

uint64_t thread_schedule_from_isr(struct interrupt_frame *frame, uint64_t vector)
{
    if (vector == ISR_VECTOR_YIELD) {
        if (!scheduler_ready)
            return 0;

        /* A thread that yields with interrupts disabled is in a critical
         * section: keep running. */
        if ((frame->rflags & RFLAGS_IF) == 0)
            return 0;

        thread_reap();

        struct sched_decision decision = sched_on_yield(&sched);

        return thread_apply(&sched, decision, frame);
    }

    if (!scheduler_ready) {
        sched.stats.ticks++;
        sched.tick_count++;
        return 0;
    }

    bool may_preempt = (frame->rflags & RFLAGS_IF) != 0 && sched_preempt_allowed();

    thread_reap();

    struct sched_decision decision = sched_on_tick(&sched, may_preempt);

    if (!may_preempt)
        return 0;

    return thread_apply(&sched, decision, frame);
}
