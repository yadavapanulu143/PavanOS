#ifndef PAVANOS_ISR_H
#define PAVANOS_ISR_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Layout of the stack frame built by isr_common in arch/x86_64/isr.S.
 * Field order matches the push order: the CPU pushes rip/cs/rflags first,
 * the stub pushes vector/error_code, then the common code pushes registers
 * in reverse order (r15 first), so r15 sits at the lowest address.
 */
struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
};

/* Vector used by thread_yield(): a software interrupt with its own gate.
 * Only ring 0 may raise it: its gate has DPL 0. */
#define ISR_VECTOR_YIELD 48

/* System call vector. Its gate is the only one with DPL 3, so user code can
 * raise exactly this one interrupt and nothing else. */
#define ISR_VECTOR_SYSCALL 128
#define ISR_VECTOR_COUNT 129

typedef void (*irq_handler_fn)(void);

/*
 * Scheduler hook. Called for IRQ0 (the timer) and for the yield vector. It
 * returns the stack pointer of the thread that must run next, or 0 when the
 * interrupted thread continues.
 */
typedef uint64_t (*scheduler_hook_fn)(struct interrupt_frame *frame,
                                      uint64_t vector);

/*
 * Page fault hook. Return true when the handler resolved the fault (for
 * example by backing a demand-paged page), in which case the faulting
 * instruction is retried. Return false to let the kernel panic.
 */
typedef bool (*page_fault_hook_fn)(uint64_t address, uint64_t error_code);

/* Install the IDT with all exception and IRQ gates, then load it. */
void isr_init(void);

/* Register a handler for a hardware IRQ line (0-15). */
void irq_register(uint8_t irq, irq_handler_fn handler);

/* Install the handler consulted before a page fault panics the kernel. */
void isr_set_page_fault_hook(page_fault_hook_fn hook);

/* Install the scheduler hook (timer and yield vector). */
void isr_set_scheduler_hook(scheduler_hook_fn hook);

/* System call hook (int 0x80). Returns the RSP to switch to, or 0. */
typedef uint64_t (*syscall_hook_fn)(struct interrupt_frame *frame);
void isr_set_syscall_hook(syscall_hook_fn hook);

/* Exception raised while CS says ring 3. Returning a non-zero RSP switches
 * to another task; returning 0 keeps the frame (used only if the hook is
 * missing, in which case the kernel panics as before). */
typedef uint64_t (*user_fault_hook_fn)(struct interrupt_frame *frame,
                                       uint64_t vector);
void isr_set_user_fault_hook(user_fault_hook_fn hook);

/* Called from assembly for every exception and IRQ. Returns the stack pointer
 * of the thread to switch to, or 0 to return to the interrupted context. */
uint64_t interrupt_dispatch(struct interrupt_frame *frame);

#endif
