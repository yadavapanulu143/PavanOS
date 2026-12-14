#ifndef PAVANOS_SYSCALL_H
#define PAVANOS_SYSCALL_H

#include <isr.h>
#include <stdint.h>
#include <user_abi.h>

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

#define SYS_IO_MAX 4096u

/* Maximum bytes accepted by one SYS_FREAD / SYS_FWRITE call. */
#define SYS_FILE_IO_MAX 4096u

/* Called from interrupt_dispatch(). Returns the RSP to switch to, or 0. */
uint64_t syscall_dispatch(struct interrupt_frame *frame);

#endif
