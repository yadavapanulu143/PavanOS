/*
 * Console I/O.
 *
 * Output is unbuffered on purpose: a process that faults never loses text it
 * already printed, and printf()/uputs()/putchar() cannot reorder each other.
 */

#include <ustdio.h>
#include <ustring.h>
#include <usys.h>

#define UCONSOLE_CHUNK 1024

static int console_write(const char *text, size_t length)
{
    while (length > 0) {
        unsigned long chunk = length > UCONSOLE_CHUNK
                                  ? UCONSOLE_CHUNK : (unsigned long)length;
        long written = sys_write(text, chunk);

        if (written <= 0)
            return -1;

        text += written;
        length -= (size_t)written;
    }

    return 0;
}

struct console_sink {
    int failed;
};

static void console_emit(void *context, const char *text, size_t length)
{
    struct console_sink *sink = context;

    if (sink->failed)
        return;

    if (console_write(text, length) != 0)
        sink->failed = 1;
}

int putchar(int c)
{
    char value = (char)c;

    if (sys_write(&value, 1) != 1)
        return EOF;

    return (unsigned char)value;
}

int puts(const char *text)
{
    if (text != NULL && console_write(text, strlen(text)) != 0)
        return EOF;

    return putchar('\n') == EOF ? EOF : 0;
}

int printf(const char *format, ...)
{
    struct console_sink sink = { 0 };
    va_list args;

    va_start(args, format);
    int total = uvformat(console_emit, &sink, format, args);
    va_end(args);

    return sink.failed ? -1 : total;
}

int getchar(void)
{
    char c;
    long got = sys_read(&c, 1);

    if (got == 1)
        return (unsigned char)c;

    return EOF;
}

int getchar_timeout(unsigned long milliseconds)
{
    char c;
    long got = sys_read_timeout(&c, 1, milliseconds);

    if (got == 1)
        return (unsigned char)c;

    if (got < 0)
        return (int)got;

    return EOF;
}

long uread_timeout(char *buffer, size_t length, unsigned long milliseconds)
{
    if (buffer == NULL || length == 0)
        return -SYS_EINVAL;

    return sys_read_timeout(buffer, (unsigned long)length, milliseconds);
}

long ugets(char *buffer, size_t size)
{
    if (buffer == NULL || size == 0)
        return -SYS_EINVAL;

    size_t used = 0;

    while (used + 1 < size) {
        int c = getchar();

        if (c == EOF)
            return -SYS_EIO;

        if (c == '\r')
            continue;

        if (c == '\n')
            break;

        buffer[used++] = (char)c;
    }

    buffer[used] = '\0';
    return (long)used;
}
