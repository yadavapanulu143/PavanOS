/*
 * Ring 3 runtime.
 *
 * The system call ABI is int 0x80 with the number in rax and the arguments in
 * rdi/rsi/rdx.  The kernel saves every register on entry, so only rax carries
 * a result back.
 */

#include "runtime.h"

static inline long syscall3(long number, long a0, long a1, long a2)
{
    long result;

    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(number), "D"(a0), "S"(a1), "d"(a2)
                     : "rcx", "r11", "memory");

    return result;
}

long sys_write(const char *buffer, unsigned long length)
{
    return syscall3(SYS_WRITE, (long)buffer, (long)length, 0);
}

long sys_read(char *buffer, unsigned long length)
{
    return syscall3(SYS_READ, (long)buffer, (long)length, 0);
}

long sys_yield(void)
{
    return syscall3(SYS_YIELD, 0, 0, 0);
}

long sys_sleep(unsigned long milliseconds)
{
    return syscall3(SYS_SLEEP, (long)milliseconds, 0, 0);
}

long sys_getpid(void)
{
    return syscall3(SYS_GETPID, 0, 0, 0);
}

void sys_exit(int status)
{
    syscall3(SYS_EXIT, status, 0, 0);

    for (;;)
        __asm__ volatile("pause");     /* not reached: the kernel never returns */
}

void uputc(char c)
{
    sys_write(&c, 1);
}

void uputs(const char *text)
{
    unsigned long length = 0;

    while (text[length] != '\0')
        length++;

    if (length > 0)
        sys_write(text, length);
}

void uputn(long value)
{
    char digits[24];
    int count = 0;
    unsigned long magnitude;

    if (value < 0) {
        uputc('-');
        magnitude = (unsigned long)(-value);
    } else {
        magnitude = (unsigned long)value;
    }

    if (magnitude == 0)
        digits[count++] = '0';

    while (magnitude > 0) {
        digits[count++] = (char)('0' + (magnitude % 10));
        magnitude /= 10;
    }

    while (count > 0)
        uputc(digits[--count]);
}

void uputhex(unsigned long value)
{
    static const char digits[] = "0123456789ABCDEF";
    char buffer[18];
    int count = 0;

    buffer[count++] = '0';
    buffer[count++] = 'x';

    if (value == 0) {
        buffer[count++] = '0';
    } else {
        char reversed[16];
        int used = 0;

        while (value > 0) {
            reversed[used++] = digits[value & 0xF];
            value >>= 4;
        }

        while (used > 0)
            buffer[count++] = reversed[--used];
    }

    for (int i = 0; i < count; i++)
        uputc(buffer[i]);
}

/* Freestanding helpers: gcc may emit calls to these. */
void *memset(void *dst, int value, unsigned long length)
{
    unsigned char *bytes = dst;

    for (unsigned long i = 0; i < length; i++)
        bytes[i] = (unsigned char)value;

    return dst;
}

void *memcpy(void *dst, const void *src, unsigned long length)
{
    unsigned char *out = dst;
    const unsigned char *in = src;

    for (unsigned long i = 0; i < length; i++)
        out[i] = in[i];

    return dst;
}

void *memmove(void *dst, const void *src, unsigned long length)
{
    unsigned char *out = dst;
    const unsigned char *in = src;

    if (out < in) {
        for (unsigned long i = 0; i < length; i++)
            out[i] = in[i];
    } else {
        for (unsigned long i = length; i > 0; i--)
            out[i - 1] = in[i - 1];
    }

    return dst;
}

int main(void);

__attribute__((section(".text.start"), noreturn))
void _start(void)
{
    sys_exit(main());
}
