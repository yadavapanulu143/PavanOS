#include <path.h>

#include <ascii.h>

static bool is_separator(char c)
{
    return c == '\\' || c == '/';
}

/* Append the components of text to work, honouring "." and "..". */
static bool apply_components(const char *text, char *work, size_t *length,
                             size_t capacity)
{
    const char *p = text;

    while (*p != '\0') {
        while (is_separator(*p))
            p++;

        if (*p == '\0')
            break;

        const char *start = p;
        while (*p != '\0' && !is_separator(*p))
            p++;

        size_t component = (size_t)(p - start);

        if (component == 1 && start[0] == '.')
            continue;

        if (component == 2 && start[0] == '.' && start[1] == '.') {
            while (*length > 0 && work[*length - 1] != '\\')
                (*length)--;
            if (*length > 0)
                (*length)--;
            continue;
        }

        if (*length + 1 + component >= capacity)
            return false;

        work[(*length)++] = '\\';
        for (size_t i = 0; i < component; i++)
            work[(*length)++] = ascii_toupper(start[i]);
    }

    return true;
}

bool path_resolve(const char *cwd, const char *path, char *out, size_t out_size)
{
    char work[PATH_MAX_LEN];
    size_t length = 0;
    const char *p = path != 0 ? path : "";

    if (out == 0 || out_size < 2)
        return false;

    if (p[0] != '\0' && p[1] == ':')
        p += 2;                                   /* single drive: C: */

    bool absolute = is_separator(*p);

    if (!absolute && cwd != 0 && cwd[0] != '\0') {
        if (!apply_components(cwd, work, &length, sizeof(work)))
            return false;
    }

    if (!apply_components(p, work, &length, sizeof(work)))
        return false;

    if (length == 0) {
        out[0] = '\\';
        out[1] = '\0';
        return true;
    }

    if (length + 1 > out_size)
        return false;

    for (size_t i = 0; i < length; i++)
        out[i] = work[i];
    out[length] = '\0';

    return true;
}
