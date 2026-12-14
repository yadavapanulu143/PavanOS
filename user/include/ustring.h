#ifndef PAVANOS_USTRING_H
#define PAVANOS_USTRING_H

#include <stddef.h>

/*
 * Freestanding string library.
 *
 * Every function tolerates a NULL pointer: NULL is treated as the empty
 * string, and a copying function with a NULL destination writes nothing and
 * returns the destination. Sizes are always explicit and no function writes
 * past the bound it is given.
 *
 * strncpy() follows the C contract exactly: it copies at most `size` bytes,
 * pads a shorter source with NUL and only terminates the result when `size` is
 * larger than the source. The legacy ustrncpy() in <runtime.h> keeps the older
 * always-terminated behaviour for existing programs.
 *
 * strtok_r() is the only stateful-looking function; the state lives in the
 * caller's `save` pointer, so two tokenizers can run interleaved.
 */

size_t strlen(const char *text);
size_t strnlen(const char *text, size_t max);

int strcmp(const char *left, const char *right);
int strncmp(const char *left, const char *right, size_t count);
int strcasecmp(const char *left, const char *right);
int strncasecmp(const char *left, const char *right, size_t count);

char *strcpy(char *dst, const char *src);
char *strncpy(char *dst, const char *src, size_t size);
char *strcat(char *dst, const char *src);
char *strncat(char *dst, const char *src, size_t size);

char *strchr(const char *text, int c);
char *strrchr(const char *text, int c);
char *strstr(const char *text, const char *needle);

char *strtok_r(char *text, const char *delimiters, char **save);

#endif
