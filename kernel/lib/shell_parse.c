#include <shell_parse.h>

#include <stdbool.h>
#include <stddef.h>

#define ARG_STORE_SIZE 256
#define TOKEN_MAX ARG_STORE_SIZE

/* Arguments are copied here so parsing never has to grow or shift the caller's
 * line buffer. Valid until the next shell_parse call. */
static char arg_store[ARG_STORE_SIZE];

/* Redirection tokens are static literals so they cost no storage. */
static char redirect_out[] = ">";
static char redirect_append[] = ">>";
static char pipe_token[] = "|";

int shell_parse(char *line, struct shell_args *args)
{
    char token[TOKEN_MAX];
    size_t used = 0;
    char *src = line;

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

        if (*src == '|') {
            src++;
            args->argv[args->count++] = pipe_token;
            continue;
        }

        if (*src == '>') {
            src++;
            bool append = false;

            if (*src == '>') {
                append = true;
                src++;
            }

            args->argv[args->count++] = append ? redirect_append : redirect_out;
            continue;
        }

        size_t length = 0;
        bool quoted = false;

        while (*src != '\0') {
            char c = *src;

            if (c == '"') {
                quoted = !quoted;
                src++;
                continue;
            }

            if (!quoted && (c == ' ' || c == '\t' || c == '>' || c == '|'))
                break;

            if (length + 1 < sizeof(token))
                token[length++] = c;
            src++;
        }

        token[length] = '\0';

        if (used + length + 1 > sizeof(arg_store))
            break;

        char *start = &arg_store[used];

        for (size_t i = 0; i <= length; i++)
            arg_store[used++] = token[i];

        args->argv[args->count++] = start;
    }

    return args->count;
}
