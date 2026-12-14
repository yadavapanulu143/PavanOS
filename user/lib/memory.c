/* Freestanding memory library; see <umemory.h> for the contracts. */

#include <umemory.h>

void *memcpy(void *dst, const void *src, size_t length)
{
    if (length == 0 || dst == NULL || src == NULL)
        return dst;

    unsigned char *out = dst;
    const unsigned char *in = src;

    for (size_t i = 0; i < length; i++)
        out[i] = in[i];

    return dst;
}

void *memmove(void *dst, const void *src, size_t length)
{
    if (length == 0 || dst == NULL || src == NULL)
        return dst;

    unsigned char *out = dst;
    const unsigned char *in = src;

    if (out == in)
        return dst;

    if (out < in) {
        for (size_t i = 0; i < length; i++)
            out[i] = in[i];
    } else {
        for (size_t i = length; i > 0; i--)
            out[i - 1] = in[i - 1];
    }

    return dst;
}

void *memset(void *dst, int value, size_t length)
{
    if (length == 0 || dst == NULL)
        return dst;

    unsigned char *out = dst;

    for (size_t i = 0; i < length; i++)
        out[i] = (unsigned char)value;

    return dst;
}

int memcmp(const void *left, const void *right, size_t length)
{
    if (length == 0 || left == right)
        return 0;

    if (left == NULL)
        return -1;

    if (right == NULL)
        return 1;

    const unsigned char *a = left;
    const unsigned char *b = right;

    for (size_t i = 0; i < length; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }

    return 0;
}

void *memchr(const void *memory, int c, size_t length)
{
    if (length == 0 || memory == NULL)
        return NULL;

    const unsigned char *bytes = memory;
    unsigned char target = (unsigned char)c;

    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == target)
            return (void *)(bytes + i);
    }

    return NULL;
}
