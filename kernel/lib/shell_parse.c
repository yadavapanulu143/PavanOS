#include <shell_parse.h>

#include <stdbool.h>

int shell_parse(char *line, struct shell_args *args)
{
    char *src = line;
    char *dst = line;

    args->count = 0;

    if (line == 0)
        return 0;

    while (*src != '\0') {
        while (*src == ' ' || *src == '\t')
            src++;

        if (*src == '\0')
            break;

        if (args->count >= SHELL_MAX_ARGS)
            break;

        char *token = dst;
        bool quoted = false;

        while (*src != '\0') {
            char c = *src;

            if (c == '"') {
                quoted = !quoted;
                src++;
                continue;
            }

            if (!quoted && (c == ' ' || c == '\t'))
                break;

            *dst++ = c;
            src++;
        }

        if (*src != '\0')
            src++;                    /* consume the separator */

        *dst++ = '\0';
        args->argv[args->count++] = token;
    }

    return args->count;
}
