#ifndef PAVANOS_USTDLIB_H
#define PAVANOS_USTDLIB_H

/*
 * Small conversion and process-exit helpers.
 *
 * strtol()/strtoul() accept base 0 (auto: 0x hex, leading 0 octal), 2..36.
 * Out-of-range values saturate at the type limit and set *end to the first
 * unparsed character, like the C library. atoi() saturates at INT_MAX/INT_MIN.
 */

#define UEXIT_ABORT 134

int atoi(const char *text);
long strtol(const char *text, char **end, int base);
unsigned long strtoul(const char *text, char **end, int base);
int abs(int value);

/* Decimal conversion into a caller buffer of at least 24 bytes. */
char *itoa(long value, char *buffer);
char *utoa(unsigned long value, char *buffer);

/* Human readable form of a negative SYS_* result. */
const char *uerrstr(long error);

/* Terminates with UEXIT_ABORT; no atexit handler runs (abnormal exit). */
void abort(void) __attribute__((noreturn));

#endif
