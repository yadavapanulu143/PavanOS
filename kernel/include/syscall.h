#ifndef PAVANOS_SYSCALL_H
#define PAVANOS_SYSCALL_H

#include <isr.h>
#include <stdint.h>

/*
 * System call ABI (int 0x80).
 *
 * int 0x80 is used instead of SYSCALL/SYSRET because it reuses the interrupt
 * path the kernel already trusts: the CPU switches to the kernel stack from
 * TSS.RSP0, the stub saves every register, and iretq returns to ring 3 with
 * the frame the scheduler restores.  One code path, no MSR state to keep in
 * sync, no SYSRET canonical-address pitfalls.
 *
 *   rax  number
 *   rdi  arg0     rsi  arg1     rdx  arg2
 *   rax  result (negative errno) on return
 *
 * Every pointer argument is validated against the caller's page tables before
 * it is used; the kernel never dereferences an unchecked user address.
 */

#define SYS_WRITE     1   /* rdi=buffer rsi=length -> bytes written      */
#define SYS_READ      2   /* rdi=buffer rsi=length -> bytes read (0 none) */
#define SYS_EXIT      3   /* rdi=status, never returns                    */
#define SYS_YIELD     4   /* reschedule                                   */
#define SYS_SLEEP     5   /* rdi=milliseconds -> 0                        */
#define SYS_GETPID    6   /* -> pid                                       */
#define SYS_OPEN      7   /* reserved: returns -ENOSYS in 0.9.0           */
#define SYS_READ_FILE 8   /* reserved: returns -ENOSYS in 0.9.0           */

#define SYS_MAX_NUMBER SYS_READ_FILE

/* Errors (negative). */
#define SYS_EPERM   1
#define SYS_EFAULT  14
#define SYS_EINVAL  22
#define SYS_ENOSYS  38

/* Maximum bytes accepted by one SYS_WRITE / SYS_READ call. */
#define SYS_IO_MAX 4096u

/* Called from interrupt_dispatch(). Returns the RSP to switch to, or 0. */
uint64_t syscall_dispatch(struct interrupt_frame *frame);

#endif
