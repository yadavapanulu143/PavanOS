#include <idt.h>

#include <kstring.h>

static struct idt_entry idt[IDT_ENTRIES];
static struct idt_pointer idt_pointer;

void idt_set_gate(uint8_t vector, void (*handler)(void), uint8_t ist,
                  uint8_t type_attr)
{
    uint64_t address = (uint64_t)(uintptr_t)handler;
    struct idt_entry *entry = &idt[vector];

    entry->offset_low = (uint16_t)(address & 0xFFFF);
    entry->selector = 0x08;                     /* 64-bit code segment */
    entry->ist = (uint8_t)(ist & 0x07);
    entry->type_attr = type_attr;
    entry->offset_mid = (uint16_t)((address >> 16) & 0xFFFF);
    entry->offset_high = (uint32_t)((address >> 32) & 0xFFFFFFFF);
    entry->zero = 0;
}

void idt_init(void)
{
    memset(idt, 0, sizeof(idt));
    idt_pointer.limit = (uint16_t)(sizeof(idt) - 1);
    idt_pointer.base = (uint64_t)(uintptr_t)&idt[0];
}

void idt_load(void)
{
    __asm__ volatile("lidt %0" : : "m"(idt_pointer));
}
