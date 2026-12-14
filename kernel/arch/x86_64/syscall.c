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
#include <user_fs.h>
#include <uspace.h>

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

static uint64_t sys_read(struct process *process, struct interrupt_frame *frame)
{
    uint64_t buffer = frame->rdi;
    uint64_t length = frame->rsi;

    if (length > SYS_IO_MAX)
        length = SYS_IO_MAX;

    if (!uspace_user_range((const struct uspace *)process->space, buffer,
                           length, true))
        return sys_return(frame, -SYS_EFAULT);

    size_t copied = keyboard_read_for((int)process->pid,
                                      (char *)(uintptr_t)buffer,
                                      (size_t)length);

    return sys_return(frame, (int64_t)copied);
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

uint64_t syscall_dispatch(struct interrupt_frame *frame)
{
    struct process *process = thread_current();

    if ((frame->cs & 3u) != 3u || process == NULL ||
        (process->flags & PROC_FLAG_USER) == 0)
        return sys_return(frame, -SYS_EPERM);

    /* File system calls share one dispatcher so the descriptor checks and the
     * user-pointer rules live in a single place. */
    if (frame->rax >= SYS_OPEN && frame->rax <= SYS_MAX_NUMBER)
        return sys_return(frame, user_fs_dispatch(process, frame->rax,
                                                  frame->rdi, frame->rsi,
                                                  frame->rdx));

    switch (frame->rax) {
    case SYS_WRITE:
        return sys_write(process, frame);

    case SYS_READ:
        return sys_read(process, frame);

    case SYS_GETPID:
        return sys_return(frame, (int64_t)process->pid);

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
