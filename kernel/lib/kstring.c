#include <kstring.h>

#include <stdint.h>

/*
 * These are the string primitives themselves. The kernel build is freestanding
 * (-ffreestanding), so GCC leaves the loops alone; a host test build is not,
 * and GCC would happily rewrite each loop as a call to the function being
 * defined - an infinite recursion that overflows the stack. Keep the pattern
 * matching off for this file in both worlds.
 */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *dst, int value, size_t count)
{
    uint8_t *out = (uint8_t *)dst;

    for (size_t i = 0; i < count; i++)
        out[i] = (uint8_t)value;

    return dst;
}

void *memcpy(void *dst, const void *src, size_t count)
{
    uint8_t *out = (uint8_t *)dst;
    const uint8_t *in = (const uint8_t *)src;

    for (size_t i = 0; i < count; i++)
        out[i] = in[i];

    return dst;
}

size_t strlen(const char *text)
{
    size_t length = 0;

    while (text[length] != '\0')
        length++;

    return length;
}

int strcmp(const char *left, const char *right)
{
    while (*left != '\0' && *left == *right) {
        left++;
        right++;
    }

    return (int)(unsigned char)*left - (int)(unsigned char)*right;
}
