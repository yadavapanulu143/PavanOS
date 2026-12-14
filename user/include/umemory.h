#ifndef PAVANOS_UMEMORY_H
#define PAVANOS_UMEMORY_H

#include <stddef.h>

/*
 * Freestanding memory library.
 *
 * A zero-length operation never touches the pointers, so NULL with a length of
 * zero is valid. A NULL pointer with a non-zero length makes the function
 * return without writing instead of faulting; callers that need to catch that
 * bug must check their own pointers.
 */

void *memcpy(void *dst, const void *src, size_t length);
void *memmove(void *dst, const void *src, size_t length);
void *memset(void *dst, int value, size_t length);
int memcmp(const void *left, const void *right, size_t length);
void *memchr(const void *memory, int c, size_t length);

#endif
