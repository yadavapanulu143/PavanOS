#ifndef PAVANOS_KSTRING_H
#define PAVANOS_KSTRING_H

#include <stddef.h>

void *memset(void *dst, int value, size_t count);
void *memcpy(void *dst, const void *src, size_t count);
size_t strlen(const char *text);
int strcmp(const char *left, const char *right);

#endif
