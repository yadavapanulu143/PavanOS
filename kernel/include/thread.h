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

void thread_yield(void);
void thread_sleep(uint64_t ticks);
void thread_exit(int status) __attribute__((noreturn));

/* Terminate a process by pid. Killing the caller never returns. */
int thread_kill(uint32_t pid);

struct process *thread_current(void);
const struct scheduler *thread_scheduler(void);
const struct proc_table *thread_table(void);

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
