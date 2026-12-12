#include <ascii.h>

char ascii_toupper(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

char ascii_tolower(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c - 'A' + 'a');
    return c;
}

bool ascii_strieq(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (ascii_toupper(*a) != ascii_toupper(*b))
            return false;
        a++;
        b++;
    }

    return *a == *b;
}

void ascii_upper_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (cap == 0)
        return;

    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = ascii_toupper(src[i]);
        i++;
    }

    dst[i] = '\0';
}
