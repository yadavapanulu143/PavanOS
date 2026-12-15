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
#include <fdtable.h>
#include <gdt.h>
#include <ipc.h>
#include <keyboard.h>
#include <kstring.h>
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

static uint64_t sys_pipe_write_common(struct process *process,
                                      struct interrupt_frame *frame, int fd,
                                      uint64_t buffer, uint64_t length,
                                      uint64_t restart_number);

static uint64_t sys_write(struct process *process, struct interrupt_frame *frame)
{
    uint64_t buffer = frame->rdi;
    uint64_t length = frame->rsi;

    if (process->stdout_fd >= 0)
        return sys_pipe_write_common(process, frame, process->stdout_fd,
                                     buffer, length, SYS_WRITE);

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

static uint64_t sys_pipe_read_common(struct process *process,
                                     struct interrupt_frame *frame, int fd,
                                     uint64_t buffer, uint64_t length,
                                     bool timed, uint64_t milliseconds,
                                     uint64_t restart_number);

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

    if (process->stdin_fd >= 0)
        return sys_pipe_read_common(process, frame, process->stdin_fd,
                                    frame->rdi, frame->rsi, timed,
                                    timed ? frame->rdx : 0,
                                    timed ? SYS_READ_TIMEOUT : SYS_READ);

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
static uint64_t deadline_after_ms(uint64_t milliseconds)
{
    uint32_t hz = pit_frequency();

    if (hz == 0)
        hz = 100;

    if (milliseconds > 0xFFFFFFFFull)
        milliseconds = 0xFFFFFFFFull;

    uint64_t ticks = (milliseconds * hz + 999u) / 1000u;

    if (ticks == 0)
        ticks = 1;

    uint64_t now = thread_now_ticks();
    uint64_t deadline = now + ticks;

    return deadline < now ? (uint64_t)-1 : deadline;
}

static uint64_t fd_error(int rc)
{
    switch (rc) {
    case FD_EBADF: return -SYS_EBADF;
    case FD_ENOSPC: return -SYS_EMFILE;
    case FD_EINVAL:
    default: return -SYS_EINVAL;
    }
}

/* Shared pipe read path for SYS_PIPE_READ and a SYS_READ redirected to a
 * stdin descriptor.  A zero-byte read succeeds immediately; an empty pipe
 * blocks while a writer exists and returns EOF once every writer closed. */
static uint64_t sys_pipe_read_common(struct process *process,
                                     struct interrupt_frame *frame, int fd,
                                     uint64_t buffer, uint64_t length,
                                     bool timed, uint64_t milliseconds,
                                     uint64_t restart_number)
{
    struct uspace *space = (struct uspace *)process->space;
    struct fd_entry *entry = fd_get(&process->fds, fd);

    if (entry == NULL || entry->kind != FD_KIND_PIPE ||
        (entry->access & FD_ACCESS_READ) == 0)
        return sys_return(frame, -SYS_EBADF);

    if (length == 0)
        return sys_return(frame, 0);

    if (length > SYS_IO_MAX)
        length = SYS_IO_MAX;

    if (!uspace_user_range(space, buffer, length, true))
        return sys_return(frame, -SYS_EFAULT);

    if (process->wait_timed_out) {
        process->wait_timed_out = false;
        process->wait_deadline = 0;
        process->wait_progress = 0;
        return sys_return(frame, -SYS_EAGAIN);
    }

    if (!timed) {
        process->wait_deadline = 0;
        process->wait_timed_out = false;
    }

    uint64_t deadline = process->wait_deadline;

    if (deadline == 0 && timed && milliseconds > 0)
        deadline = process->wait_deadline = deadline_after_ms(milliseconds);

    uint32_t available = ipc_pipe_available(entry->object);

    if (available > 0) {
        if (available > length)
            available = (uint32_t)length;

        uint32_t copied = ipc_pipe_read(entry->object,
                                        (void *)(uintptr_t)buffer, available);

        process->wait_deadline = 0;
        process->wait_timed_out = false;
        process->wait_progress = 0;
        (void)thread_wake_queue_one(ipc_pipe_write_queue(entry->object));
        return sys_return(frame, (int64_t)copied);
    }

    if (ipc_pipe_write_refs(entry->object) == 0) {
        process->wait_deadline = 0;
        process->wait_timed_out = false;
        process->wait_progress = 0;
        return sys_return(frame, 0);
    }

    if (timed && milliseconds == 0 && process->wait_deadline == 0)
        return sys_return(frame, -SYS_EAGAIN);

    if (deadline != 0 && deadline <= thread_now_ticks()) {
        process->wait_deadline = 0;
        process->wait_timed_out = false;
        process->wait_progress = 0;
        return sys_return(frame, -SYS_EAGAIN);
    }

    if (!syscall_restartable(process, frame)) {
        process->wait_deadline = 0;
        process->wait_progress = 0;
        return sys_return(frame, -SYS_EINVAL);
    }

    process->wait_progress = 0;

    if (!thread_block_on_queue(ipc_pipe_read_queue(entry->object), deadline)) {
        process->wait_deadline = 0;
        process->wait_progress = 0;
        return sys_return(frame, -SYS_EINVAL);
    }

    frame->rip -= 2;
    frame->rax = restart_number;
    return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
}

static uint64_t sys_pipe_read(struct process *process,
                              struct interrupt_frame *frame)
{
    return sys_pipe_read_common(process, frame, (int)frame->rdi, frame->rsi,
                                frame->rdx, false, 0, SYS_PIPE_READ);
}

/* Shared pipe write path.  `wait_progress` lets a restarted write continue
 * after the bytes that already fit, so a large write is never duplicated. */
static uint64_t sys_pipe_write_common(struct process *process,
                                      struct interrupt_frame *frame, int fd,
                                      uint64_t buffer, uint64_t length,
                                      uint64_t restart_number)
{
    struct uspace *space = (struct uspace *)process->space;
    struct fd_entry *entry = fd_get(&process->fds, fd);

    if (entry == NULL || entry->kind != FD_KIND_PIPE ||
        (entry->access & FD_ACCESS_WRITE) == 0)
        return sys_return(frame, -SYS_EBADF);

    if (length == 0)
        return sys_return(frame, 0);

    if (length > SYS_IO_MAX)
        length = SYS_IO_MAX;

    if (!uspace_user_range(space, buffer, length, false))
        return sys_return(frame, -SYS_EFAULT);

    uint64_t progress = process->wait_progress;

    if (progress > length)
        progress = 0;

    for (;;) {
        if (ipc_pipe_read_refs(entry->object) == 0) {
            process->wait_progress = 0;
            return sys_return(frame, progress > 0 ? (int64_t)progress
                                                  : -SYS_EPIPE);
        }

        uint32_t space_left = ipc_pipe_space(entry->object);

        if (space_left > 0) {
            uint64_t remaining = length - progress;

            if (remaining > space_left)
                remaining = space_left;

            uint32_t copied = ipc_pipe_write(
                entry->object, (const void *)(uintptr_t)(buffer + progress),
                (uint32_t)remaining);

            progress += copied;
            (void)thread_wake_queue_one(ipc_pipe_read_queue(entry->object));

            if (progress == length) {
                process->wait_progress = 0;
                return sys_return(frame, (int64_t)progress);
            }

            continue;
        }

        if (!syscall_restartable(process, frame)) {
            process->wait_progress = 0;
            return sys_return(frame, -SYS_EINVAL);
        }

        process->wait_progress = progress;

        if (!thread_block_on_queue(ipc_pipe_write_queue(entry->object), 0)) {
            process->wait_progress = 0;
            return sys_return(frame, -SYS_EINVAL);
        }

        frame->rip -= 2;
        frame->rax = restart_number;
        return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
    }
}

static uint64_t sys_pipe_write(struct process *process,
                               struct interrupt_frame *frame)
{
    return sys_pipe_write_common(process, frame, (int)frame->rdi, frame->rsi,
                                 frame->rdx, SYS_PIPE_WRITE);
}

static uint64_t sys_pipe_create(struct process *process,
                                struct interrupt_frame *frame)
{
    uint64_t upointer = frame->rdi;

    if (!uspace_user_range((const struct uspace *)process->space, upointer,
                           2u * sizeof(int32_t), true))
        return sys_return(frame, -SYS_EFAULT);

    int object = ipc_pipe_create();

    if (object < 0)
        return sys_return(frame, -SYS_ENOSPC);

    int read_fd = fd_alloc_object(&process->fds, object, FD_KIND_PIPE,
                                  FD_ACCESS_READ, 0);

    if (read_fd < 0) {
        (void)ipc_pipe_release(object, false);
        return sys_return(frame, fd_error(read_fd));
    }

    ipc_pipe_retain(object, false);

    int write_fd = fd_alloc_object(&process->fds, object, FD_KIND_PIPE,
                                   FD_ACCESS_WRITE, 0);

    if (write_fd < 0) {
        (void)user_fs_close_fd(process, read_fd);
        return sys_return(frame, fd_error(write_fd));
    }

    ipc_pipe_retain(object, true);

    int32_t result[2] = { read_fd, write_fd };
    memcpy((void *)(uintptr_t)upointer, result, sizeof(result));
    return sys_return(frame, 0);
}

static uint64_t sys_dup(struct process *process, struct interrupt_frame *frame)
{
    int rc = user_fs_dup(process, (int)frame->rdi, -1);

    return sys_return(frame, rc >= 0 ? rc : (int64_t)fd_error(rc));
}

static uint64_t sys_dup2(struct process *process, struct interrupt_frame *frame)
{
    int64_t newfd = (int64_t)frame->rsi;

    if (newfd < 0 || newfd >= FD_MAX)
        return sys_return(frame, -SYS_EINVAL);

    int rc = user_fs_dup(process, (int)frame->rdi, (int)newfd);

    return sys_return(frame, rc >= 0 ? rc : (int64_t)fd_error(rc));
}

static uint64_t sys_mq_create(struct process *process,
                              struct interrupt_frame *frame)
{
    int object = ipc_queue_create();

    if (object < 0)
        return sys_return(frame, -SYS_ENOSPC);

    int fd = fd_alloc_object(&process->fds, object, FD_KIND_MQ,
                             FD_ACCESS_READ | FD_ACCESS_WRITE, 0);

    if (fd < 0) {
        ipc_queue_release(object);
        return sys_return(frame, fd_error(fd));
    }

    ipc_queue_retain(object);
    return sys_return(frame, fd);
}

static uint64_t sys_mq_send(struct process *process,
                            struct interrupt_frame *frame)
{
    int fd = (int)frame->rdi;
    uint64_t buffer = frame->rsi;
    uint64_t length = frame->rdx;
    struct fd_entry *entry = fd_get(&process->fds, fd);

    if (entry == NULL || entry->kind != FD_KIND_MQ ||
        (entry->access & FD_ACCESS_WRITE) == 0)
        return sys_return(frame, -SYS_EBADF);

    if (length == 0 || length > IPC_MESSAGE_MAX)
        return sys_return(frame, -SYS_EMSGSIZE);

    if (!uspace_user_range((const struct uspace *)process->space, buffer,
                           length, false))
        return sys_return(frame, -SYS_EFAULT);

    for (;;) {
        int rc = ipc_queue_send(entry->object,
                                (const void *)(uintptr_t)buffer,
                                (uint32_t)length);

        if (rc == 0) {
            (void)thread_wake_queue_one(ipc_queue_receive_queue(entry->object));
            return sys_return(frame, 0);
        }

        if (rc != -SYS_EAGAIN)
            return sys_return(frame, rc);

        if (!syscall_restartable(process, frame))
            return sys_return(frame, -SYS_EINVAL);

        if (!thread_block_on_queue(ipc_queue_send_queue(entry->object), 0))
            return sys_return(frame, -SYS_EINVAL);

        frame->rip -= 2;
        frame->rax = SYS_MQ_SEND;
        return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
    }
}

static uint64_t sys_mq_receive(struct process *process,
                               struct interrupt_frame *frame)
{
    int fd = (int)frame->rdi;
    uint64_t buffer = frame->rsi;
    uint64_t capacity = frame->rdx;
    struct fd_entry *entry = fd_get(&process->fds, fd);

    if (entry == NULL || entry->kind != FD_KIND_MQ ||
        (entry->access & FD_ACCESS_READ) == 0)
        return sys_return(frame, -SYS_EBADF);

    if (capacity == 0)
        return sys_return(frame, -SYS_EMSGSIZE);

    if (capacity > SYS_IO_MAX)
        capacity = SYS_IO_MAX;

    if (!uspace_user_range((const struct uspace *)process->space, buffer,
                           capacity, true))
        return sys_return(frame, -SYS_EFAULT);

    for (;;) {
        int rc = ipc_queue_receive(entry->object, (void *)(uintptr_t)buffer,
                                   (uint32_t)capacity);

        if (rc >= 0) {
            (void)thread_wake_queue_one(ipc_queue_send_queue(entry->object));
            return sys_return(frame, rc);
        }

        if (rc != -SYS_EAGAIN)
            return sys_return(frame, rc);

        if (!syscall_restartable(process, frame))
            return sys_return(frame, -SYS_EINVAL);

        if (!thread_block_on_queue(ipc_queue_receive_queue(entry->object), 0))
            return sys_return(frame, -SYS_EINVAL);

        frame->rip -= 2;
        frame->rax = SYS_MQ_RECV;
        return thread_schedule_from_isr(frame, ISR_VECTOR_YIELD);
    }
}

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

static int vm_syscall_error(int status)
{
    switch (status) {
    case USPACE_OK:
        return 0;
    case USPACE_ENOMEM:
        return -SYS_ENOMEM;
    case USPACE_EPERM:
        return -SYS_EPERM;
    case USPACE_EEXIST:
        return -SYS_EEXIST;
    case USPACE_EINVAL:
    case USPACE_ENOTMAPPED:
    default:
        return -SYS_EINVAL;
    }
}

static bool copy_to_user(struct process *process, uint64_t pointer,
                         const void *source, uint64_t length)
{
    struct uspace *space = (struct uspace *)process->space;
    const unsigned char *input = source;

    if (length == 0)
        return true;

    if (!uspace_user_range(space, pointer, length, true))
        return false;

    while (length > 0) {
        uint64_t phys = 0;

        if (!uspace_translate(space, pointer, &phys, NULL))
            return false;

        uint64_t chunk = USPACE_PAGE_SIZE -
                         (pointer & (USPACE_PAGE_SIZE - 1u));

        if (chunk > length)
            chunk = length;

        memcpy(phys_to_virt(phys), input, chunk);
        pointer += chunk;
        input += chunk;
        length -= chunk;
    }

    return true;
}

/* SYS_MMAP: map zeroed anonymous pages in the per-process mmap window.
 * A non-zero address is an exact fixed request; zero lets the kernel choose.
 * The kernel never accepts an arbitrary physical address or a kernel virtual
 * address here. */
static uint64_t sys_mmap(struct process *process, struct interrupt_frame *frame)
{
    struct uspace *space = (struct uspace *)process->space;
    uint64_t address = frame->rdi;
    uint64_t length = frame->rsi;
    uint64_t raw_prot = frame->rdx;
    uint32_t prot = (uint32_t)raw_prot;
    uint64_t flags = frame->r10;

    if (space == NULL || flags != 0 || length == 0 || raw_prot > UINT32_MAX)
        return sys_return(frame, -SYS_EINVAL);

    uint64_t out = 0;
    int rc = uspace_map_anon(space, address, length, prot, address != 0, &out);

    if (rc != USPACE_OK)
        return sys_return(frame, vm_syscall_error(rc));

    process->user_pages = space->user_pages;
    process->vm_pages = space->mmap_pages;
    return sys_return(frame, (int64_t)out);
}

static uint64_t sys_munmap(struct process *process,
                           struct interrupt_frame *frame)
{
    struct uspace *space = (struct uspace *)process->space;
    uint64_t address = frame->rdi;
    uint64_t length = frame->rsi;

    if (space == NULL || length == 0)
        return sys_return(frame, -SYS_EINVAL);

    int rc = uspace_unmap_anon(space, address, length);

    if (rc != USPACE_OK)
        return sys_return(frame, vm_syscall_error(rc));

    process->user_pages = space->user_pages;
    process->vm_pages = space->mmap_pages;
    return sys_return(frame, 0);
}

static uint64_t sys_mprotect(struct process *process,
                             struct interrupt_frame *frame)
{
    struct uspace *space = (struct uspace *)process->space;
    uint64_t address = frame->rdi;
    uint64_t length = frame->rsi;
    uint64_t raw_prot = frame->rdx;
    uint32_t prot = (uint32_t)raw_prot;

    if (space == NULL || length == 0 || raw_prot > UINT32_MAX)
        return sys_return(frame, -SYS_EINVAL);

    int rc = uspace_protect_anon(space, address, length, prot);

    if (rc != USPACE_OK)
        return sys_return(frame, vm_syscall_error(rc));

    process->user_pages = space->user_pages;
    return sys_return(frame, 0);
}

static uint64_t sys_vm_info(struct process *process,
                            struct interrupt_frame *frame)
{
    struct uspace *space = (struct uspace *)process->space;
    uint64_t pointer = frame->rdi;

    if (space == NULL)
        return sys_return(frame, -SYS_EINVAL);

    struct user_vm_info info;

    memset(&info, 0, sizeof(info));
    info.page_size = USPACE_PAGE_SIZE;
    info.heap_base = USPACE_HEAP_BASE;
    info.heap_pages = process->heap_pages;
    info.heap_max_pages = USPACE_HEAP_MAX_PAGES;
    info.mmap_base = USPACE_MMAP_BASE;
    info.mmap_pages = space->mmap_pages;
    info.mmap_max_pages = USPACE_MMAP_MAX_PAGES;
    info.mmap_free_bytes = vrange_free_bytes(&space->mmap);
    info.mmap_largest_free = vrange_largest_free(&space->mmap);
    info.mmap_mappings = space->mmap_mappings;
    info.stack_base = USPACE_STACK_BASE;
    info.stack_top = USPACE_STACK_TOP;
    info.stack_guard = USPACE_STACK_GUARD;
    info.user_pages = space->user_pages;
    info.table_pages = space->table_pages;
    info.map_calls = space->map_calls;
    info.unmap_calls = space->unmap_calls;
    info.protect_calls = space->protect_calls;

    if (!copy_to_user(process, pointer, &info, sizeof(info)))
        return sys_return(frame, -SYS_EFAULT);

    return sys_return(frame, 0);
}

static uint64_t sys_sleep(struct interrupt_frame *frame)
{
    uint64_t milliseconds = frame->rdi;
    uint32_t hz = pit_frequency();

    if (hz == 0)
        hz = 100;

    uint64_t ticks;

    if (milliseconds > (UINT64_MAX - 999u) / hz)
        ticks = UINT64_MAX;
    else
        ticks = (milliseconds * hz + 999u) / 1000u;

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

    case SYS_SPAWN_FDS:
        return sys_return(frame, user_exec_dispatch_fds(process, frame->rdi,
                                                        frame->rsi, frame->rdx,
                                                        frame->r10));

    case SYS_PIPE:
        return sys_pipe_create(process, frame);

    case SYS_PIPE_READ:
        return sys_pipe_read(process, frame);

    case SYS_PIPE_WRITE:
        return sys_pipe_write(process, frame);

    case SYS_DUP:
        return sys_dup(process, frame);

    case SYS_DUP2:
        return sys_dup2(process, frame);

    case SYS_MQ_CREATE:
        return sys_mq_create(process, frame);

    case SYS_MQ_SEND:
        return sys_mq_send(process, frame);

    case SYS_MQ_RECV:
        return sys_mq_receive(process, frame);

    case SYS_WAIT:
        return sys_wait(process, frame);

    case SYS_HEAP_GROW:
        return sys_heap_grow(process, frame);

    case SYS_MMAP:
        return sys_mmap(process, frame);

    case SYS_MUNMAP:
        return sys_munmap(process, frame);

    case SYS_MPROTECT:
        return sys_mprotect(process, frame);

    case SYS_VM_INFO:
        return sys_vm_info(process, frame);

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
