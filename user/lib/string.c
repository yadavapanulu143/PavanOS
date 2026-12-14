/* Freestanding string library; see <ustring.h> for the contracts. */

#include <ustring.h>

static unsigned char lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

size_t strlen(const char *text)
{
    size_t length = 0;

    if (text == NULL)
        return 0;

    while (text[length] != '\0')
        length++;

    return length;
}

size_t strnlen(const char *text, size_t max)
{
    size_t length = 0;

    if (text == NULL)
        return 0;

    while (length < max && text[length] != '\0')
        length++;

    return length;
}

int strcmp(const char *left, const char *right)
{
    if (left == NULL)
        left = "";
    if (right == NULL)
        right = "";

    while (*left != '\0' && *left == *right) {
        left++;
        right++;
    }

    return (int)(unsigned char)*left - (int)(unsigned char)*right;
}

int strncmp(const char *left, const char *right, size_t count)
{
    if (left == NULL)
        left = "";
    if (right == NULL)
        right = "";

    for (size_t i = 0; i < count; i++) {
        unsigned char a = (unsigned char)left[i];
        unsigned char b = (unsigned char)right[i];

        if (a != b)
            return (int)a - (int)b;

        if (a == '\0')
            return 0;
    }

    return 0;
}

int strcasecmp(const char *left, const char *right)
{
    if (left == NULL)
        left = "";
    if (right == NULL)
        right = "";

    for (;;) {
        unsigned char a = lower((unsigned char)*left);
        unsigned char b = lower((unsigned char)*right);

        if (a != b)
            return (int)a - (int)b;

        if (a == '\0')
            return 0;

        left++;
        right++;
    }
}

int strncasecmp(const char *left, const char *right, size_t count)
{
    if (left == NULL)
        left = "";
    if (right == NULL)
        right = "";

    for (size_t i = 0; i < count; i++) {
        unsigned char a = lower((unsigned char)left[i]);
        unsigned char b = lower((unsigned char)right[i]);

        if (a != b)
            return (int)a - (int)b;

        if (a == '\0')
            return 0;
    }

    return 0;
}

char *strcpy(char *dst, const char *src)
{
    if (dst == NULL)
        return dst;

    if (src == NULL)
        src = "";

    size_t i = 0;

    do {
        dst[i] = src[i];
    } while (src[i++] != '\0');

    return dst;
}

char *strncpy(char *dst, const char *src, size_t size)
{
    if (dst == NULL || size == 0)
        return dst;

    if (src == NULL)
        src = "";

    size_t i = 0;

    for (; i < size && src[i] != '\0'; i++)
        dst[i] = src[i];

    for (; i < size; i++)
        dst[i] = '\0';

    return dst;
}

char *strcat(char *dst, const char *src)
{
    if (dst == NULL)
        return dst;

    if (src == NULL)
        return dst;

    strcpy(dst + strlen(dst), src);
    return dst;
}

char *strncat(char *dst, const char *src, size_t size)
{
    if (dst == NULL)
        return dst;

    if (src == NULL)
        src = "";

    size_t used = strlen(dst);
    size_t i = 0;

    for (; i < size && src[i] != '\0'; i++)
        dst[used + i] = src[i];

    dst[used + i] = '\0';
    return dst;
}

char *strchr(const char *text, int c)
{
    if (text == NULL)
        return NULL;

    for (;; text++) {
        if (*text == (char)c)
            return (char *)text;
        if (*text == '\0')
            return NULL;
    }
}

char *strrchr(const char *text, int c)
{
    const char *found = NULL;

    if (text == NULL)
        return NULL;

    for (;; text++) {
        if (*text == (char)c)
            found = text;
        if (*text == '\0')
            return (char *)found;
    }
}

char *strstr(const char *text, const char *needle)
{
    if (text == NULL || needle == NULL)
        return NULL;

    size_t length = strlen(needle);

    if (length == 0)
        return (char *)text;

    for (; *text != '\0'; text++) {
        size_t i = 0;

        while (i < length && text[i] == needle[i])
            i++;

        if (i == length)
            return (char *)text;
    }

    return NULL;
}

char *strtok_r(char *text, const char *delimiters, char **save)
{
    if (delimiters == NULL || save == NULL)
        return NULL;

    if (text == NULL)
        text = *save;

    if (text == NULL)
        return NULL;

    while (*text != '\0' && strchr(delimiters, (unsigned char)*text) != NULL)
        text++;

    if (*text == '\0') {
        *save = text;
        return NULL;
    }

    char *start = text;

    while (*text != '\0' && strchr(delimiters, (unsigned char)*text) == NULL)
        text++;

    if (*text != '\0') {
        *text = '\0';
        *save = text + 1;
    } else {
        *save = text;
    }

    return start;
}
