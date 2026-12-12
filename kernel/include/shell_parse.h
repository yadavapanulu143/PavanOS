#ifndef PAVANOS_SHELL_PARSE_H
#define PAVANOS_SHELL_PARSE_H

/*
 * Command line tokenizer.
 *
 * Splits on spaces and tabs, honours double quotes so arguments may contain
 * spaces, and compacts the result in place. The line buffer is modified, so
 * pass a writable copy.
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
