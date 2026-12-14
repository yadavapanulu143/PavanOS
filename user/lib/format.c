/*
 * Formatted output core.
 *
 * The formatter writes through a callback instead of a fixed buffer, so
 * printf() streams to the console and snprintf() stops at the caller's bound
 * with the same code path. Widths and precisions are clamped so a format
 * string such as "%999999999d" cannot spin for minutes.
 */

#include <stdint.h>

#include <ustdio.h>
#include <ustring.h>

#define UFORMAT_MAX_FIELD 4096

struct uemit_state {
    uemit_fn emit;
    void *context;
    size_t total;
    int failed;
};

static void emit_text(struct uemit_state *out, const char *text, size_t length)
{
    if (length == 0)
        return;

    out->total += length;

    if (out->failed || out->emit == NULL)
        return;

    out->emit(out->context, text, length);
}

static void emit_char(struct uemit_state *out, char c)
{
    emit_text(out, &c, 1);
}

static void emit_pad(struct uemit_state *out, char c, int count)
{
    while (count-- > 0)
        emit_char(out, c);
}

static int parse_field(const char **cursor)
{
    const char *p = *cursor;
    int value = 0;

    while (*p >= '0' && *p <= '9') {
        if (value < UFORMAT_MAX_FIELD)
            value = value * 10 + (*p - '0');
        p++;
    }

    *cursor = p;

    if (value > UFORMAT_MAX_FIELD)
        value = UFORMAT_MAX_FIELD;

    return value;
}

static void emit_number(struct uemit_state *out, unsigned long long value,
                        int negative, unsigned base, int uppercase, int width,
                        int zero, int left, int precision, int prefix)
{
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = uppercase ? upper_digits : lower_digits;
    char reversed[24];
    int count = 0;

    do {
        reversed[count++] = digits[value % base];
        value /= base;
    } while (value != 0);

    if (precision == 0 && count == 1 && reversed[0] == '0')
        count = 0;

    int zeros = precision > count ? precision - count : 0;
    int sign = negative ? 1 : 0;
    int total = count + zeros + sign + (prefix ? 2 : 0);
    int padding = width > total ? width - total : 0;

    if (!left && !zero)
        emit_pad(out, ' ', padding);

    if (negative)
        emit_char(out, '-');

    if (prefix) {
        emit_char(out, '0');
        emit_char(out, 'x');
    }

    if (!left && zero)
        emit_pad(out, '0', padding);

    emit_pad(out, '0', zeros);

    for (int i = count; i > 0; i--)
        emit_char(out, reversed[i - 1]);

    if (left)
        emit_pad(out, ' ', padding);
}

int uvformat(uemit_fn emit, void *context, const char *format, va_list args)
{
    struct uemit_state out = { emit, context, 0, 0 };
    const char *p = format;

    if (format == NULL)
        return 0;

    while (*p != '\0') {
        if (*p != '%') {
            const char *start = p;

            while (*p != '\0' && *p != '%')
                p++;

            emit_text(&out, start, (size_t)(p - start));
            continue;
        }

        p++;

        if (*p == '%') {
            emit_char(&out, '%');
            p++;
            continue;
        }

        if (*p == '\0') {
            emit_char(&out, '%');
            break;
        }

        int left = 0;
        int zero = 0;

        for (;;) {
            if (*p == '-')
                left = 1;
            else if (*p == '0')
                zero = 1;
            else if (*p != '+' && *p != ' ')
                break;
            p++;
        }

        int width = 0;

        if (*p == '*') {
            int value = va_arg(args, int);

            if (value < 0) {
                left = 1;
                value = -value;
            }

            width = value > UFORMAT_MAX_FIELD ? UFORMAT_MAX_FIELD : value;
            p++;
        } else if (*p >= '0' && *p <= '9') {
            width = parse_field(&p);
        }

        int precision = -1;

        if (*p == '.') {
            p++;

            if (*p == '*') {
                int value = va_arg(args, int);

                if (value >= 0) {
                    precision = value > UFORMAT_MAX_FIELD
                                    ? UFORMAT_MAX_FIELD : value;
                }

                p++;
            } else {
                precision = parse_field(&p);
            }
        }

        /* 0 int, 1 long, 2 long long, 3 size_t/ssize_t */
        int length = 0;

        if (*p == 'l') {
            p++;
            if (*p == 'l') {
                p++;
                length = 2;
            } else {
                length = 1;
            }
        } else if (*p == 'h') {
            p++;
            if (*p == 'h')
                p++;
        } else if (*p == 'z' || *p == 't') {
            p++;
            length = 3;
        } else if (*p == 'j') {
            p++;
            length = 2;
        }

        char conversion = *p;

        if (conversion != '\0')
            p++;

        switch (conversion) {
        case 's': {
            const char *text = va_arg(args, const char *);

            if (text == NULL)
                text = "(null)";

            size_t length_text = precision >= 0
                                     ? strnlen(text, (size_t)precision)
                                     : strlen(text);
            int padding = width > (int)length_text
                              ? width - (int)length_text : 0;

            if (!left)
                emit_pad(&out, ' ', padding);

            emit_text(&out, text, length_text);

            if (left)
                emit_pad(&out, ' ', padding);

            break;
        }
        case 'c': {
            char value = (char)va_arg(args, int);

            if (!left && width > 1)
                emit_pad(&out, ' ', width - 1);

            emit_char(&out, value);

            if (left && width > 1)
                emit_pad(&out, ' ', width - 1);

            break;
        }
        case 'd':
        case 'i': {
            long long value;

            if (length == 1)
                value = va_arg(args, long);
            else if (length == 2)
                value = va_arg(args, long long);
            else if (length == 3)
                value = (long long)va_arg(args, size_t);
            else
                value = va_arg(args, int);

            int negative = value < 0;
            unsigned long long magnitude = negative
                ? (unsigned long long)(-(value + 1)) + 1ull
                : (unsigned long long)value;

            emit_number(&out, magnitude, negative, 10, 0, width,
                        zero && !left && precision < 0, left, precision, 0);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            unsigned long long value;

            if (length == 1)
                value = va_arg(args, unsigned long);
            else if (length == 2)
                value = va_arg(args, unsigned long long);
            else if (length == 3)
                value = va_arg(args, size_t);
            else
                value = va_arg(args, unsigned int);

            unsigned base = conversion == 'u' ? 10u : 16u;

            emit_number(&out, value, 0, base, conversion == 'X', width,
                        zero && !left && precision < 0, left, precision, 0);
            break;
        }
        case 'p': {
            unsigned long long value =
                (unsigned long long)(uintptr_t)va_arg(args, void *);

            emit_number(&out, value, 0, 16, 0, width, zero && !left, left,
                        precision, 1);
            break;
        }
        case '\0':
            emit_char(&out, '%');
            break;
        default:
            emit_char(&out, '%');
            emit_char(&out, conversion);
            break;
        }
    }

    return out.failed ? -1 : (int)out.total;
}

struct sbuf {
    char *buffer;
    size_t size;
    size_t used;
};

static void sbuf_emit(void *context, const char *text, size_t length)
{
    struct sbuf *out = context;
    size_t room;

    if (out->buffer == NULL || out->size == 0)
        return;

    room = out->size - 1 - out->used;

    if (length > room)
        length = room;

    for (size_t i = 0; i < length; i++)
        out->buffer[out->used + i] = text[i];

    out->used += length;
}

int vsnprintf(char *buffer, size_t size, const char *format, va_list args)
{
    struct sbuf out;

    out.buffer = buffer;
    out.size = buffer != NULL ? size : 0;
    out.used = 0;

    int total = uvformat(sbuf_emit, &out, format, args);

    if (out.size > 0)
        buffer[out.used] = '\0';

    return total;
}

int snprintf(char *buffer, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int total = vsnprintf(buffer, size, format, args);
    va_end(args);

    return total;
}
