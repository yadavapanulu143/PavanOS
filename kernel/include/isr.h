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

typedef void (*irq_handler_fn)(void);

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

/* Called from assembly for every exception and IRQ. */
void interrupt_dispatch(struct interrupt_frame *frame);

#endif
