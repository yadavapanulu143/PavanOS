#include <isr.h>

#include <console.h>
#include <idt.h>
#include <io.h>
#include <pf.h>
#include <pic.h>
#include <stdint.h>

#define EXCEPTION_COUNT 32
#define IRQ_COUNT       16
#define IRQ_VECTOR_BASE 32

extern void (*isr_stub_table[])(void);

static irq_handler_fn irq_handlers[IRQ_COUNT];
static page_fault_hook_fn page_fault_hook;
static scheduler_hook_fn scheduler_hook;
static syscall_hook_fn syscall_hook;
static user_fault_hook_fn user_fault_hook;

static const char *const exception_names[EXCEPTION_COUNT] = {
    "Divide Error",                    /* 0  */
    "Debug",                           /* 1  */
    "Non-Maskable Interrupt",          /* 2  */
    "Breakpoint",                      /* 3  */
    "Overflow",                        /* 4  */
    "Bound Range Exceeded",            /* 5  */
    "Invalid Opcode",                  /* 6  */
    "Device Not Available",            /* 7  */
    "Double Fault",                    /* 8  */
    "Coprocessor Segment Overrun",     /* 9  */
    "Invalid TSS",                     /* 10 */
    "Segment Not Present",             /* 11 */
    "Stack-Segment Fault",             /* 12 */
    "General Protection Fault",        /* 13 */
    "Page Fault",                      /* 14 */
    "Reserved",                        /* 15 */
    "x87 Floating-Point Exception",    /* 16 */
    "Alignment Check",                 /* 17 */
    "Machine Check",                   /* 18 */
    "SIMD Floating-Point Exception",   /* 19 */
    "Virtualization Exception",        /* 20 */
    "Control Protection Exception",    /* 21 */
    "Reserved",                        /* 22 */
    "Reserved",                        /* 23 */
    "Reserved",                        /* 24 */
    "Reserved",                        /* 25 */
    "Reserved",                        /* 26 */
    "Reserved",                        /* 27 */
    "Hypervisor Injection Exception",  /* 28 */
    "VMM Communication Exception",     /* 29 */
    "Security Exception",              /* 30 */
    "Reserved",                        /* 31 */
};

static uint64_t read_cr2(void)
{
    uint64_t value;
    __asm__ volatile("mov %%cr2, %0" : "=r"(value));
    return value;
}

static void exception_panic(const struct interrupt_frame *frame)
{
    unsigned vector = (unsigned)frame->vector;
    const char *name = vector < EXCEPTION_COUNT ? exception_names[vector] : "Unknown";

    kprintf("\n*** KERNEL EXCEPTION %u: %s (error code 0x%x) ***\n",
            vector, name, (unsigned)frame->error_code);
    kprintf("  RIP=%p CS=0x%x RFLAGS=%p\n",
            (void *)(uintptr_t)frame->rip, (unsigned)frame->cs,
            (void *)(uintptr_t)frame->rflags);
    kprintf("  RSP=%p SS=0x%x\n",
            (void *)(uintptr_t)frame->rsp, (unsigned)frame->ss);

    if (vector == 14) {
        struct pf_info info = pf_decode(frame->error_code);

        kprintf("  CR2=%p (faulting address)\n", (void *)(uintptr_t)read_cr2());
        kprintf("  page fault: %s, %s, %s\n", pf_kind_string(&info),
                pf_access_string(&info),
                info.user ? "user access" : "supervisor access");

        if (info.reserved)
            kprintf("  page fault: reserved bit set\n");
        if (info.instruction)
            kprintf("  page fault: instruction fetch\n");
    }

    kprintf("  System halted. Reset or power off the machine.\n");

    cpu_halt_forever();
}

void isr_init(void)
{
    idt_init();

    for (uint32_t vector = 0; vector < ISR_VECTOR_COUNT; vector++) {
        if (isr_stub_table[vector] == 0)
            continue;

        /* The system call gate is the only one user code may invoke. */
        uint8_t dpl = vector == ISR_VECTOR_SYSCALL ? IDT_FLAG_DPL3
                                                   : IDT_FLAG_DPL0;

        idt_set_gate((uint8_t)vector, isr_stub_table[vector], 0,
                     IDT_FLAG_PRESENT | dpl | IDT_FLAG_INTERRUPT_GATE);
    }

    idt_load();
}

void isr_set_page_fault_hook(page_fault_hook_fn hook)
{
    page_fault_hook = hook;
}

void isr_set_scheduler_hook(scheduler_hook_fn hook)
{
    scheduler_hook = hook;
}

void isr_set_syscall_hook(syscall_hook_fn hook)
{
    syscall_hook = hook;
}

void isr_set_user_fault_hook(user_fault_hook_fn hook)
{
    user_fault_hook = hook;
}

void irq_register(uint8_t irq, irq_handler_fn handler)
{
    if (irq < IRQ_COUNT)
        irq_handlers[irq] = handler;
}

uint64_t interrupt_dispatch(struct interrupt_frame *frame)
{
    if (frame->vector < EXCEPTION_COUNT) {
        /* Ring 3 faults are contained: the process dies, the kernel runs. */
        if ((frame->cs & 3u) == 3u) {
            if (user_fault_hook != 0)
                return user_fault_hook(frame, frame->vector);

            kprintf("\n*** user exception %u without a handler ***\n",
                    (unsigned)frame->vector);
            cpu_halt_forever();
        }

        if (frame->vector == 14 && page_fault_hook != 0 &&
            page_fault_hook(read_cr2(), frame->error_code))
            return 0;

        exception_panic(frame);
        return 0;
    }

    if (frame->vector == ISR_VECTOR_SYSCALL) {
        if (syscall_hook == 0) {
            kprintf("\n*** int 0x80 without a handler ***\n");
            cpu_halt_forever();
        }

        return syscall_hook(frame);
    }

    if (frame->vector == ISR_VECTOR_YIELD) {
        if (scheduler_hook != 0)
            return scheduler_hook(frame, frame->vector);

        return 0;
    }

    if (frame->vector < IRQ_VECTOR_BASE + IRQ_COUNT) {
        uint8_t irq = (uint8_t)(frame->vector - IRQ_VECTOR_BASE);
        irq_handler_fn handler = irq_handlers[irq];

        /* Acknowledge first: the handler may switch to another thread, and the
         * PIC must be free to deliver the next interrupt meanwhile. Interrupt
         * gates keep IF clear, so a new interrupt stays pending until the
         * handler returns (possibly on another thread's stack). */
        pic_send_eoi(irq);

        if (handler != 0)
            handler();

        /* The timer drives preemption; every other IRQ just returns. */
        if (irq == 0 && scheduler_hook != 0)
            return scheduler_hook(frame, frame->vector);

        return 0;
    }

    kprintf("\n*** unexpected interrupt vector %u ***\n", (unsigned)frame->vector);
    return 0;
}
