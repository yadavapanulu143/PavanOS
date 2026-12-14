/*
 * int 0x80 system call dispatch.
 *
 * The caller is always a user process: interrupt_dispatch() only routes the
 * vector here, and this file rejects anything that is not ring 3.  Arguments
 * arrive in the saved interrupt frame, so returning a value is a single store
 * to frame->rax and the iretq at the end of isr_common delivers it.
 *
 * Calls that must give up the CPU (SYS_EXIT, SYS_YIELD, SYS_SLEEP) return the
 * scheduler's decision instead of a value: the frame is the state that gets
 * saved, and the return value is already stored in frame->rax.
 */

#include <syscall.h>

#include <console.h>
#include <gdt.h>
#include <keyboard.h>
#include <pit.h>
#include <thread.h>
#include <user.h>
#include <user_exec.h>
#include <user_fs.h>
#include <uspace.h>
#include <vmm.h>
#include <wait_queue.h>

/* Hand a result back to user mode without rescheduling. */
static uint64_t sys_return(struct interrupt_frame *frame, int64_t value)
{
    frame->rax = (uint64_t)value;
    return 0;
}

static uint64_t sys_write(struct process *process, struct interrupt_frame *frame)
{
    uint64_t buffer = frame->rdi;
    uint64_t length = frame->rsi;

    if (length > SYS_IO_MAX)
        length = SYS_IO_MAX;

    if (!uspace_user_range((const struct uspace *)process->space, buffer,
                           length, false))
        return sys_return(frame, -SYS_EFAULT);

    const char *text = (const char *)(uintptr_t)buffer;

    for (uint64_t i = 0; i < length; i++)
        console_putc(text[i]);

    return sys_return(frame, (int64_t)length);
}

static bool user_byte(const struct uspace *space, uint64_t address,
                      uint8_t *out)
{
    uint64_t phys = 0;

    if (!uspace_translate(space, address, &phys, NULL))
        return false;

    *out = *(const uint8_t *)phys_to_virt(phys);
    return true;
}

/* A blocking read is restarted by rewinding RIP to the int 0x80 opcode.  Only
 * accept the two-byte instruction the ABI defines, so a malformed call cannot
 * make the process resume in the middle of something else. */
static bool syscall_restartable(const struct process *process,
                                const struct interrupt_frame *frame)
{
    uint8_t first = 0;
    uint8_t second = 0;

    if (process->space == NULL || frame->rip < 2)
        return false;

    if (!user_byte((const struct uspace *)process->space, frame->rip - 2,
                   &first))
        return false;

    if (!user_byte((const struct uspace *)process->space, frame->rip - 1,
                   &second))
        return false;

    return first == 0xCD && second == 0x80;
}

/* SYS_READ / SYS_READ_TIMEOUT.
 *
 * If data is queued the call returns it immediately (possibly a partial read).
 * Otherwise the caller is placed on the keyboard wait queue, its RIP is rewound
 * to the int 0x80 instruction and the scheduler runs somebody else.  A wake-up
 * re-enters this function: an event wake reads the queued bytes, a timeout
 * returns -SYS_EAGAIN, and a spurious wake simply blocks again. */
static uint64_t sys_read_common(struct process *process,
                                struct interrupt_frame *frame, bool timed)
{
    uint64_t buffer = frame->rdi;
    uint64_t length = frame->rsi;
    uint64_t milliseconds = timed ? frame->rdx : 0;
    struct uspace *space = (struct uspace *)process->space;

    if (length == 0)
        return sys_return(frame, 0);

    if (length > SYS_IO_MAX)
        length = SYS_IO_MAX;

    if (!uspace_user_range(space, buffer, length, true))
        return sys_return(frame, -SYS_EFAULT);

    /* A timed wait that expired is reported by the re-entered syscall. */
    if (process->wait_timed_out) {
        process->wait_timed_out = false;
        process->wait_deadline = 0;
        keyboard_release_reader((int)process->pid);
        return sys_return(frame, -SYS_EAGAIN);
    }

    if (!timed) {
        process->wait_deadline = 0;
        process->wait_timed_out = false;
    }

    uint64_t now = thread_now_ticks();
    uint64_t deadline = process->wait_deadline;

    if (deadline == 0 && timed && milliseconds > 0) {
        uint32_t hz = pit_frequency();

        if (hz == 0)
            hz = 100;

        if (milliseconds > 0xFFFFFFFFull)
            milliseconds = 0xFFFFFFFFull;

        uint64_t ticks = (milliseconds * hz + 999u) / 1000u;

        if (ticks == 0)
            ticks = 1;

        deadline = now + ticks;

        if (deadline < now)
            deadline = (uint64_t)-1;

        process->wait_deadline = deadline;
    }

    size_t copied = keyboard_read_for((int)process->pid,
                                      (char *)(uintptr_t)buffer,
                                      (size_t)length);

    if (copied > 0) {
        process->wait_deadline = 0;
        process->wait_timed_out = false;
        return sys_return(frame, (int64_t)copied);
    }

    /* A zero-millisecond timed read is a non-blocking probe. */
    if (timed && milliseconds == 0 && process->wait_deadline == 0) {
        keyboard_release_reader((int)process->pid);
        return sys_return(frame, -SYS_EAGAIN);
    }

    if (deadline != 0 && deadline <= now) {
        process->wait_deadline = 0;
        keyboard_release_reader((int)process->pid);
        return sys_return(frame, -SYS_EAGAIN);
    }

    if (!syscall_restartable(process, frame)) {
        process->wait_deadline = 0;
        keyboard_release_reader((int)process->pid);
        return sys_return(frame, -SYS_EINVAL);
    }

    if (!thread_block_on_queue(keyboard_wait_queue(), deadline)) {
        process->wait_deadline = 0;
        keyboard_release_reader((int)process->pid);
        return sys_return(frame, -SYS_EINVAL);
    }

    frame->rip -= 2;
    frame->rax = timed ? SYS_READ_TIMEOUT : SYS_READ;
    return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
}

static uint64_t sys_read(struct process *process, struct interrupt_frame *frame)
{
    return sys_read_common(process, frame, false);
}

static uint64_t sys_read_timeout(struct process *process,
                                 struct interrupt_frame *frame)
{
    return sys_read_common(process, frame, true);
}

/* SYS_HEAP_GROW: map `pages` more 4 KiB pages at the top of the caller's heap
 * window and return the new total.  The kernel chooses the address; the user
 * never supplies one, so a process cannot ask for an arbitrary mapping. */
static uint64_t sys_heap_grow(struct process *process,
                              struct interrupt_frame *frame)
{
    uint64_t pages = frame->rdi;
    struct uspace *space = (struct uspace *)process->space;

    if (space == NULL)
        return sys_return(frame, -SYS_EINVAL);

    if (pages == 0)
        return sys_return(frame, -SYS_EINVAL);

    uint64_t current = process->heap_pages;

    if (current > USPACE_HEAP_MAX_PAGES)
        return sys_return(frame, -SYS_EINVAL);

    if (pages > (uint64_t)USPACE_HEAP_MAX_PAGES - current)
        return sys_return(frame, -SYS_ENOMEM);

    uint64_t virt = USPACE_HEAP_BASE + current * USPACE_HEAP_PAGE_SIZE;
    int rc = uspace_alloc_pages(space, virt, pages, USPACE_WRITE | USPACE_NX);

    if (rc == USPACE_ENOMEM)
        return sys_return(frame, -SYS_ENOMEM);

    if (rc != USPACE_OK)
        return sys_return(frame, -SYS_EINVAL);

    process->heap_pages = current + pages;
    process->user_pages = space->user_pages;
    return sys_return(frame, (int64_t)process->heap_pages);
}

static uint64_t sys_sleep(struct interrupt_frame *frame)
{
    uint64_t milliseconds = frame->rdi;
    uint32_t hz = pit_frequency();

    if (hz == 0)
        hz = 100;

    uint64_t ticks = (milliseconds * hz + 999u) / 1000u;

    if (milliseconds > 0 && ticks == 0)
        ticks = 1;

    frame->rax = 0;
    thread_block_ticks(ticks);

    return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
}

/* SYS_WAIT: collect one terminated child. The parent blocks with wait_pid
 * set; the exiting child writes the pid and status into the blocked frame
 * (see thread_deliver_exit) and wakes it. */
static uint64_t sys_wait(struct process *process, struct interrupt_frame *frame)
{
    int64_t pid = (int64_t)frame->rdi;
    uint64_t status_ptr = frame->rsi;
    uint64_t flags = frame->rdx;

    if ((flags & ~(uint64_t)USER_WNOHANG) != 0)
        return sys_return(frame, -SYS_EINVAL);

    if (pid != USER_WAIT_ANY && (pid <= 0 || pid > 0xFFFFFFFFll))
        return sys_return(frame, -SYS_EINVAL);

    if (status_ptr != 0 &&
        !uspace_user_range((const struct uspace *)process->space, status_ptr,
                           sizeof(uint32_t), true))
        return sys_return(frame, -SYS_EFAULT);

    uint32_t target = pid == USER_WAIT_ANY ? PROC_WAIT_ANY : (uint32_t)pid;
    struct proc_table *table = thread_table();

    for (;;) {
        struct process *child =
            proc_find_child(table, process->pid, target, true);

        if (child != NULL) {
            uint32_t child_pid = child->pid;
            int status = 0;

            if (thread_reap_child(child, &status) != 0)
                return sys_return(frame, -SYS_ECHILD);

            if (status_ptr != 0 &&
                !user_store_u32(process, status_ptr, (uint32_t)status))
                return sys_return(frame, -SYS_EFAULT);

            return sys_return(frame, (int64_t)child_pid);
        }

        if (proc_find_child(table, process->pid, target, false) == NULL)
            return sys_return(frame, -SYS_ECHILD);

        if ((flags & USER_WNOHANG) != 0)
            return sys_return(frame, 0);

        process->wait_pid = target;
        process->wait_status_ptr = status_ptr;
        process->state = PROC_BLOCKED;
        process->wake_tick = 0;
        frame->rax = 0;

        uint64_t next = thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);

        if (next != 0)
            return next;

        /* Nothing else could run: undo the block instead of spinning. */
        process->wait_pid = 0;
        process->wait_status_ptr = 0;
        process->state = PROC_RUNNING;
        return sys_return(frame, -SYS_EINVAL);
    }
}

uint64_t syscall_dispatch(struct interrupt_frame *frame)
{
    struct process *process = thread_current();

    if ((frame->cs & 3u) != 3u || process == NULL ||
        (process->flags & PROC_FLAG_USER) == 0)
        return sys_return(frame, -SYS_EPERM);

    /* File system calls share one dispatcher so the descriptor checks and the
     * user-pointer rules live in a single place. */
    if (frame->rax >= SYS_OPEN && frame->rax <= SYS_FS_LAST)
        return sys_return(frame, user_fs_dispatch(process, frame->rax,
                                                  frame->rdi, frame->rsi,
                                                  frame->rdx));

    switch (frame->rax) {
    case SYS_WRITE:
        return sys_write(process, frame);

    case SYS_READ:
        return sys_read(process, frame);

    case SYS_READ_TIMEOUT:
        return sys_read_timeout(process, frame);

    case SYS_GETPID:
        return sys_return(frame, (int64_t)process->pid);

    case SYS_GETPPID:
        return sys_return(frame, (int64_t)process->parent_pid);

    case SYS_SPAWN:
        return sys_return(frame, user_exec_dispatch(process, frame->rdi,
                                                    frame->rsi, frame->rdx));

    case SYS_WAIT:
        return sys_wait(process, frame);

    case SYS_HEAP_GROW:
        return sys_heap_grow(process, frame);

    case SYS_YIELD:
        frame->rax = 0;
        return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);

    case SYS_SLEEP:
        return sys_sleep(frame);

    case SYS_EXIT:
        kprintf("\n[%u] %s exited with status %d\n", (unsigned)process->pid,
                process->name, (int)frame->rdi);
        frame->rax = 0;
        return thread_exit_current(frame, (int)frame->rdi);

    default:
        return sys_return(frame, -SYS_EINVAL);
    }
}
