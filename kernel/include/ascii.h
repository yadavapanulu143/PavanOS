#ifndef PAVANOS_ASCII_H
#define PAVANOS_ASCII_H

#include <stdbool.h>
#include <stddef.h>

char ascii_toupper(char c);
char ascii_tolower(char c);

/* Case-insensitive ASCII comparison (command names, file names). */
bool ascii_strieq(const char *a, const char *b);

/* Copy src into dst, upper-casing as PavanOS does for paths and names. */
void ascii_upper_copy(char *dst, size_t cap, const char *src);

#endif
