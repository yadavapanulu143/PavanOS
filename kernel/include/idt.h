#ifndef PAVANOS_IDT_H
#define PAVANOS_IDT_H

#include <stdint.h>

#define IDT_ENTRIES 256

/* 64-bit interrupt gate, present, DPL 0 */
#define IDT_FLAG_PRESENT  0x80
#define IDT_FLAG_DPL0     0x00
#define IDT_FLAG_DPL3     0x60
#define IDT_FLAG_INTERRUPT_GATE 0x0E

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_pointer {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

void idt_init(void);
void idt_set_gate(uint8_t vector, void (*handler)(void), uint8_t ist,
                  uint8_t type_attr);
void idt_load(void);

#endif
