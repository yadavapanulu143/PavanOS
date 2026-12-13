#ifndef PAVANOS_ARCH_X86_64_IO_H
#define PAVANOS_ARCH_X86_64_IO_H

#include <stdint.h>

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void io_wait(void)
{
    outb(0x80, 0);
}

/* Port string I/O: words is a count of 16-bit words, not bytes. */
static inline void insw(uint16_t port, void *buffer, uint32_t words)
{
    __asm__ volatile("cld; rep insw"
                     : "+D"(buffer), "+c"(words)
                     : "d"(port)
                     : "memory");
}

static inline void outsw(uint16_t port, const void *buffer, uint32_t words)
{
    __asm__ volatile("cld; rep outsw"
                     : "+S"(buffer), "+c"(words)
                     : "d"(port)
                     : "memory");
}

static inline void cpu_halt_forever(void)
{
    for (;;)
        __asm__ volatile("cli; hlt");
}

#endif
