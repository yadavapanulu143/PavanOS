#include <console.h>

#include <fbcon.h>
#include <sched.h>
#include <serial.h>
#include <stdarg.h>
#include <stdint.h>
#include <vga.h>

static bool screen_is_framebuffer;
static console_output_fn output_hook;
static void *output_context;

static void console_emit(char c)
{
    if (output_hook != NULL) {
        output_hook(c, output_context);
        return;
    }

    if (screen_is_framebuffer)
        fbcon_putc(c);
    else
        vga_putc(c);

    serial_putc(c);
}

void console_set_output_hook(console_output_fn hook, void *context)
{
    output_hook = hook;
    output_context = context;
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
    if (screen_is_framebuffer)
        fbcon_clear();
    else
        vga_clear();

    serial_write("\x1b[2J\x1b[H");
}

bool console_use_framebuffer(const struct boot_framebuffer *fb)
{
    if (!fbcon_init(fb))
        return false;

    screen_is_framebuffer = true;
    return true;
}

const char *console_screen_name(void)
{
    return screen_is_framebuffer ? "framebuffer" : "vga text";
}

void console_screen_size(unsigned *cols, unsigned *rows)
{
    if (screen_is_framebuffer) {
        uint32_t c = 0;
        uint32_t r = 0;

        fbcon_get_size(&c, &r);

        if (cols != NULL)
            *cols = c;

        if (rows != NULL)
            *rows = r;

        return;
    }

    if (cols != NULL)
        *cols = VGA_COLS;

    if (rows != NULL)
        *rows = VGA_ROWS;
}

static void print_uint_padded(uint64_t value, uint32_t base, int uppercase,
                              uint32_t width, char pad)
{
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = uppercase ? upper_digits : lower_digits;
    char buffer[24];
    size_t used = 0;

    if (value == 0)
        buffer[used++] = '0';

    while (value != 0 && used < sizeof(buffer)) {
        buffer[used++] = digits[value % base];
        value /= base;
    }

    while (used < width) {
        console_emit(pad);
        width--;
    }

    while (used > 0)
        console_emit(buffer[--used]);
}

static void print_uint(uint64_t value, uint32_t base, int uppercase)
{
    print_uint_padded(value, base, uppercase, 0, ' ');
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

        /* Optional field width, with a leading zero meaning zero padding. */
        char pad = ' ';
        uint32_t width = 0;

        if (*p == '0') {
            pad = '0';
            p++;
        }

        while (*p >= '0' && *p <= '9') {
            width = width * 10u + (uint32_t)(*p - '0');
            p++;
        }

        if (width > 20)
            width = 20;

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
            print_uint_padded((uint64_t)value, 10, 0, width, pad);
            break;
        }
        case 'u':
            print_uint_padded((uint64_t)va_arg(args, unsigned int), 10, 0, width,
                              pad);
            break;
        case 'x':
            print_uint_padded((uint64_t)va_arg(args, unsigned int), 16, 0, width,
                              pad);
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
