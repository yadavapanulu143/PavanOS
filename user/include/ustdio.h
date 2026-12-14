#ifndef PAVANOS_USTDIO_H
#define PAVANOS_USTDIO_H

#include <stdarg.h>
#include <stddef.h>

/*
 * Console I/O and formatting.
 *
 * Output is unbuffered: every call reaches SYS_WRITE before it returns, so
 * console text is never lost when a process faults and ordering with the
 * legacy uputs() helpers is always preserved.
 *
 * Supported conversions: %s %c %d %i %u %x %X %p %%, with the '-' and '0'
 * flags, a decimal width (or '*'), a precision for strings and integers, and
 * the h/hh/l/ll/z/t/j length modifiers. Unknown conversions are printed literally,
 * so a malformed format string cannot read past the argument list.
 */

#define EOF (-1)

/* Incremental sink used by uvformat(); `text` is not NUL-terminated. */
typedef void (*uemit_fn)(void *context, const char *text, size_t length);

int putchar(int c);
int puts(const char *text);

int printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
int uvformat(uemit_fn emit, void *context, const char *format, va_list args);
int vsnprintf(char *buffer, size_t size, const char *format, va_list args);
int snprintf(char *buffer, size_t size, const char *format, ...)
    __attribute__((format(printf, 3, 4)));

/* Blocks until a byte arrives; EOF on a syscall error. */
int getchar(void);

/* Timed byte read: returns the byte, EOF on an error, or -SYS_EAGAIN when the
 * timeout expires before any input arrives.  A zero timeout probes. */
int getchar_timeout(unsigned long milliseconds);

/* Timed read into a buffer: bytes read, or a negative SYS_* error. */
long uread_timeout(char *buffer, size_t length, unsigned long milliseconds);

/* Reads a line, strips the newline, NUL-terminates. Returns the length or a
 * negative SYS_* error. */
long ugets(char *buffer, size_t size);

#endif
