#ifndef PAVANOS_USTDLIB_H
#define PAVANOS_USTDLIB_H

#include <stddef.h>

/*
 * Small conversion and process-exit helpers.
 *
 * strtol()/strtoul() accept base 0 (auto: 0x hex, leading 0 octal), 2..36.
 * Out-of-range values saturate at the type limit and set *end to the first
 * unparsed character, like the C library. atoi() saturates at INT_MAX/INT_MIN.
 *
 * malloc()/free()/calloc()/realloc()/aligned_alloc() use the per-process heap
 * described in <uheap.h>.  malloc(0) and calloc() with a zero operand return
 * NULL; realloc(ptr, 0) frees and returns NULL.  Alignment is 16 bytes, the
 * maximum fundamental alignment on x86-64.  free(NULL) is a no-op, and a
 * pointer that was not returned by the allocator (or is already free) is
 * ignored instead of corrupting the heap.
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

/* Per-process dynamic memory (see the note at the top of this header). */
void *malloc(size_t size);
void free(void *ptr);
void *calloc(size_t count, size_t size);
void *realloc(void *ptr, size_t size);
void *aligned_alloc(size_t alignment, size_t size);

/* Terminates with UEXIT_ABORT; no atexit handler runs (abnormal exit). */
void abort(void) __attribute__((noreturn));

#endif
