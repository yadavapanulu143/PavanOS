#ifndef PAVANOS_SHELL_PARSE_H
#define PAVANOS_SHELL_PARSE_H

/*
 * Command line tokenizer.
 *
 * Splits on spaces and tabs, honours double quotes so arguments may contain
 * spaces, and turns ">", ">>" and "|" into their own argument tokens (ECHO
 * uses ">" for redirection; the shell uses "|" for a two-command pipeline).
 *
 * The line buffer is not modified: arguments are copied into the parser's
 * static storage and stay valid until the next shell_parse call.
 */

#define SHELL_MAX_ARGS 16

struct shell_args {
    int count;
    char *argv[SHELL_MAX_ARGS];
};

/* Returns the number of arguments; extra arguments beyond the limit are
 * ignored. Quotes are removed from the arguments. */
int shell_parse(char *line, struct shell_args *args);

#endif
