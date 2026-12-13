#include <console.h>

#include <sched.h>
#include <serial.h>
#include <stdarg.h>
#include <stdint.h>
#include <vga.h>

static void console_emit(char c)
{
    vga_putc(c);
    serial_putc(c);
}

void console_init(void)
{
    vga_init();
    serial_init();
}

void console_putc(char c)
{
    console_emit(c);
}

void console_puts(const char *text)
{
    while (*text != '\0')
        console_emit(*text++);
}

void console_clear(void)
{
    vga_clear();
    serial_write("\x1b[2J\x1b[H");
}

static void print_uint(uint64_t value, uint32_t base, int uppercase)
{
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = uppercase ? upper_digits : lower_digits;
    char buffer[24];
    size_t used = 0;

    if (value == 0) {
        console_emit('0');
        return;
    }

    while (value != 0 && used < sizeof(buffer)) {
        buffer[used++] = digits[value % base];
        value /= base;
    }

    while (used > 0)
        console_emit(buffer[--used]);
}

void kprintf(const char *fmt, ...)
{
    va_list args;

    /* A thread must not be preempted halfway through a line: the next thread
     * would interleave its own output. Interrupts stay enabled so the timer and
     * the keyboard keep working. */
    sched_preempt_disable();

    va_start(args, fmt);

    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p != '%') {
            console_emit(*p);
            continue;
        }

        p++;
        switch (*p) {
        case 's': {
            const char *s = va_arg(args, const char *);
            console_puts(s != 0 ? s : "(null)");
            break;
        }
        case 'c':
            console_emit((char)va_arg(args, int));
            break;
        case 'd': {
            int64_t value = (int64_t)va_arg(args, int);
            if (value < 0) {
                console_emit('-');
                value = -value;
            }
            print_uint((uint64_t)value, 10, 0);
            break;
        }
        case 'u':
            print_uint((uint64_t)va_arg(args, unsigned int), 10, 0);
            break;
        case 'x':
            print_uint((uint64_t)va_arg(args, unsigned int), 16, 0);
            break;
        case 'p':
            console_puts("0x");
            print_uint((uint64_t)(uintptr_t)va_arg(args, void *), 16, 0);
            break;
        case '%':
            console_emit('%');
            break;
        case '\0':
            va_end(args);
            return;
        default:
            console_emit('%');
            console_emit(*p);
            break;
        }
    }

    va_end(args);
    sched_preempt_enable();
}
