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

int strncmp(const char *left, const char *right, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (left[i] != right[i])
            return (int)(unsigned char)left[i] - (int)(unsigned char)right[i];

        if (left[i] == '\0')
            return 0;
    }

    return 0;
}

int memcmp(const void *left, const void *right, size_t count)
{
    const uint8_t *a = (const uint8_t *)left;
    const uint8_t *b = (const uint8_t *)right;

    for (size_t i = 0; i < count; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }

    return 0;
}

void *memmove(void *dst, const void *src, size_t count)
{
    uint8_t *out = (uint8_t *)dst;
    const uint8_t *in = (const uint8_t *)src;

    if (out == in || count == 0)
        return dst;

    if (out < in) {
        for (size_t i = 0; i < count; i++)
            out[i] = in[i];
    } else {
        for (size_t i = count; i > 0; i--)
            out[i - 1] = in[i - 1];
    }

    return dst;
}
