/* Conversion helpers, error strings and abort(); see <ustdlib.h>. */

#include <stddef.h>

#include <ustart.h>
#include <ustdlib.h>
#include <usys.h>

#define ULONG_LIMIT ((unsigned long)-1)
#define LONG_LIMIT 0x7FFFFFFFFFFFFFFFL
#define LONG_FLOOR (-LONG_LIMIT - 1)
#define INT_LIMIT 0x7FFFFFFF
#define INT_FLOOR (-INT_LIMIT - 1)

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' ||
           c == '\r';
}

static int digit_value(char c, int base)
{
    int value;

    if (c >= '0' && c <= '9')
        value = c - '0';
    else if (c >= 'a' && c <= 'z')
        value = c - 'a' + 10;
    else if (c >= 'A' && c <= 'Z')
        value = c - 'A' + 10;
    else
        return -1;

    return value < base ? value : -1;
}

static const char *skip_space(const char *text)
{
    if (text == NULL)
        return NULL;

    while (is_space(*text))
        text++;

    return text;
}

long strtol(const char *text, char **end, int base)
{
    const char *p = skip_space(text);
    int negative = 0;

    if (p == NULL || (base != 0 && (base < 2 || base > 36))) {
        if (end != NULL)
            *end = (char *)text;
        return 0;
    }

    if (*p == '+' || *p == '-') {
        negative = *p == '-';
        p++;
    }

    if ((base == 0 || base == 16) && p[0] == '0' &&
        (p[1] == 'x' || p[1] == 'X') && digit_value(p[2], 16) >= 0) {
        p += 2;
        base = 16;
    } else if (base == 0) {
        base = *p == '0' ? 8 : 10;
    }

    const char *digits = p;
    unsigned long long value = 0;
    int overflow = 0;

    for (;; p++) {
        int digit = digit_value(*p, base);

        if (digit < 0)
            break;

        unsigned long long limit = negative
            ? (unsigned long long)LONG_LIMIT + 1ull
            : (unsigned long long)LONG_LIMIT;

        if (value > (limit - (unsigned long long)digit) / (unsigned long)base)
            overflow = 1;
        else
            value = value * (unsigned long)base + (unsigned long long)digit;
    }

    if (p == digits) {
        if (end != NULL)
            *end = (char *)text;
        return 0;
    }

    long result;

    if (overflow)
        result = negative ? LONG_FLOOR : LONG_LIMIT;
    else if (!negative)
        result = (long)value;
    else if (value == (unsigned long long)LONG_LIMIT + 1ull)
        result = LONG_FLOOR;
    else
        result = -(long)value;

    if (end != NULL)
        *end = (char *)p;

    return result;
}

unsigned long strtoul(const char *text, char **end, int base)
{
    const char *p = skip_space(text);
    int negative = 0;

    if (p == NULL || (base != 0 && (base < 2 || base > 36))) {
        if (end != NULL)
            *end = (char *)text;
        return 0;
    }

    if (*p == '+' || *p == '-') {
        negative = *p == '-';
        p++;
    }

    if ((base == 0 || base == 16) && p[0] == '0' &&
        (p[1] == 'x' || p[1] == 'X') && digit_value(p[2], 16) >= 0) {
        p += 2;
        base = 16;
    } else if (base == 0) {
        base = *p == '0' ? 8 : 10;
    }

    const char *digits = p;
    unsigned long value = 0;
    int overflow = 0;

    for (;; p++) {
        int digit = digit_value(*p, base);

        if (digit < 0)
            break;

        if (value > (ULONG_LIMIT - (unsigned long)digit) / (unsigned long)base)
            overflow = 1;
        else
            value = value * (unsigned long)base + (unsigned long)digit;
    }

    if (p == digits) {
        if (end != NULL)
            *end = (char *)text;
        return 0;
    }

    if (overflow)
        value = ULONG_LIMIT;

    if (negative)
        value = (unsigned long)(-(value));

    if (end != NULL)
        *end = (char *)p;

    return value;
}

int atoi(const char *text)
{
    long value = strtol(text, NULL, 10);

    if (value > INT_LIMIT)
        return INT_LIMIT;

    if (value < INT_FLOOR)
        return INT_FLOOR;

    return (int)value;
}

int abs(int value)
{
    return value < 0 ? -value : value;
}

char *itoa(long value, char *buffer)
{
    char digits[24];
    char *start = buffer;
    int count = 0;
    int negative = value < 0;
    unsigned long magnitude = negative
        ? (unsigned long)(-(value + 1)) + 1ul
        : (unsigned long)value;

    if (buffer == NULL)
        return NULL;

    do {
        digits[count++] = (char)('0' + (magnitude % 10));
        magnitude /= 10;
    } while (magnitude != 0);

    if (negative)
        *buffer++ = '-';

    while (count > 0)
        *buffer++ = digits[--count];

    *buffer = '\0';
    return start;
}

char *utoa(unsigned long value, char *buffer)
{
    char digits[24];
    char *start = buffer;
    int count = 0;

    if (buffer == NULL)
        return NULL;

    do {
        digits[count++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0);

    while (count > 0)
        *buffer++ = digits[--count];

    *buffer = '\0';
    return start;
}

const char *uerrstr(long error)
{
    if (error >= 0)
        return "ok";

    switch (-error) {
    case SYS_EPERM:        return "operation not permitted";
    case SYS_ENOENT:       return "no such file or directory";
    case SYS_EIO:          return "I/O error";
    case SYS_ENOEXEC:      return "not an executable";
    case SYS_EBADF:        return "bad file descriptor";
    case SYS_ECHILD:       return "no such child process";
    case SYS_EAGAIN:       return "resource temporarily unavailable";
    case SYS_EPIPE:        return "broken pipe";
    case SYS_EMSGSIZE:     return "message too long";
    case SYS_ENOMEM:       return "out of memory";
    case SYS_EFAULT:       return "bad user pointer";
    case SYS_EEXIST:       return "already exists";
    case SYS_ENODEV:       return "volume not formatted";
    case SYS_ENOTDIR:      return "not a directory";
    case SYS_EISDIR:       return "is a directory";
    case SYS_EINVAL:       return "invalid argument";
    case SYS_EMFILE:       return "too many open files";
    case SYS_EFBIG:        return "file too large";
    case SYS_ENOSPC:       return "no space left";
    case SYS_EROFS:        return "read-only file system";
    case SYS_ERANGE:       return "out of range";
    case SYS_ENAMETOOLONG: return "name too long";
    case SYS_ENOSYS:       return "not implemented";
    case SYS_ENOTEMPTY:    return "directory not empty";
    case SYS_ENOTSUP:      return "not supported";
    default:               return "unknown error";
    }
}
