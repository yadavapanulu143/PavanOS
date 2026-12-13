#include <kstring.h>

#include <stdint.h>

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
