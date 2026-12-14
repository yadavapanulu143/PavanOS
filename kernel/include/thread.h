#ifndef PAVANOS_THREAD_H
#define PAVANOS_THREAD_H

#include <isr.h>
#include <proc.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Kernel threads.
 *
 * Every thread has its own kernel stack and a saved stack pointer that points
 * at a struct interrupt_frame. Switching is done by the interrupt return path:
 * interrupt_dispatch() returns the RSP of the next thread and isr_common loads
 * it before restoring the registers and executing iretq. That makes timer
 * preemption and voluntary yields the same code path, and the interrupted
 * register state is preserved for free because it already lives on the
 * thread's own stack.
 *
 * Threads start with a fabricated interrupt frame, so the first switch into a
 * thread is also an iretq. The frame is laid out so that the entry stub sees
 * RSP % 16 == 8, as the System V ABI requires.
 */

#define THREAD_TIMER_HZ 100u
#define THREAD_KERNEL_CS 0x08u
#define THREAD_KERNEL_SS 0x10u

enum {
    THREAD_OK = 0,
    THREAD_EINVAL = -1,
    THREAD_ENOMEM = -2,
    THREAD_EPERM = -3,
    THREAD_ENOENT = -4,
    THREAD_ENOTREADY = -5,
    THREAD_ENOSPC = -6,
};

/* Create the process table, the idle thread and the scheduling hook. */
int thread_init(void);

/* Adopt the boot context as the main kernel thread and start scheduling. */
void thread_start(void);
bool thread_active(void);

/* Create a kernel thread; returns its pid or a negative THREAD_* code. */
int thread_spawn(const char *name, void (*entry)(void *arg), void *arg);

/* Create a user process from an embedded flat image; returns its pid or a
 * negative USER_* code (see user.h). */
struct user_image;
int thread_spawn_user(const char *name, const struct user_image *image,
                      int *image_status);

/* Spawn a user image with inherited descriptors.  `seeds` are installed in
 * the child before it becomes runnable; stdin_fd/stdout_fd select the
 * descriptors used by SYS_READ/SYS_WRITE (-1 keeps the console). */
int thread_spawn_user_seeded(const char *name, const struct user_image *image,
                             const struct fd_seed *seeds, int seed_count,
                             int stdin_fd, int stdout_fd, int *image_status);

/* Create a user process from an ELF64 image; returns its pid or a negative
 * USER_* code (USER_EBADIMAGE with *elf_status set when rejected). */
int thread_spawn_elf(const char *name, const void *image, uint64_t size,
                     int argc, const char *const *argv, int *elf_status);

int thread_spawn_elf_seeded(const char *name, const void *image, uint64_t size,
                            int argc, const char *const *argv,
                            const struct fd_seed *seeds, int seed_count,
                            int stdin_fd, int stdout_fd, int *elf_status);

/* Terminate the calling process with `status`, queue it for the reaper and
 * switch to the next ready task. Returns the next task's stack pointer, or 0
 * when the caller must continue (no scheduler). Called from the syscall ISR. */
uint64_t thread_exit_current(struct interrupt_frame *frame, int status);

/* Block the caller for `ticks` timer ticks. Must be called from an interrupt
 * handler (interrupts disabled): the syscall path uses it and then lets the
 * scheduler switch stacks. */
void thread_block_ticks(uint64_t ticks);

void thread_yield(void);
void thread_sleep(uint64_t ticks);
void thread_exit(int status) __attribute__((noreturn));

/* Block the calling thread on `queue`.  `deadline` is an absolute scheduler
 * tick (0 = no timeout).  Returns false when the thread is not running or is
 * already queued.  Callable with interrupts enabled: the queue insertion and
 * the state change are atomic. */
bool thread_block_on_queue(struct wait_queue *queue, uint64_t deadline);

/* Wake one/all blocked waiters on `queue`.  Safe from interrupt context. */
bool thread_wake_queue_one(struct wait_queue *queue);
uint32_t thread_wake_queue_all(struct wait_queue *queue);
void thread_wake_process(struct process *process);

/* Current scheduler tick, for computing a timed-wait deadline. */
uint64_t thread_now_ticks(void);

/* Terminate a process without switching stacks.  Used by the keyboard IRQ for
 * the foreground interrupt; the timer reaps a terminated current process. */
int thread_kill_from_irq(uint32_t pid);

/* Terminate a process by pid. Killing the caller never returns. */
int thread_kill(uint32_t pid);

/* Reap a terminated child for its parent: copy the exit status and release the
 * PCB. Returns 0 on success, -1 when the child cannot be reaped here. */
int thread_reap_child(struct process *child, int *status);

struct process *thread_current(void);
const struct scheduler *thread_scheduler(void);
struct proc_table *thread_table(void);

/* Re-check the canary page of every live stack; returns the overflow count. */
uint32_t thread_check_stacks(void);
const char *thread_status_string(int status);

/* Entry stub hook: RSP observed at thread entry. */
void thread_note_entry(uint64_t rsp);

/* ISR hook: returns the RSP to switch to, or 0 to return to the interrupted
 * thread. */
uint64_t thread_schedule_from_isr(struct interrupt_frame *frame,
                                  uint64_t vector);

#endif
