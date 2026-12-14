#ifndef PAVANOS_SHELL_H
#define PAVANOS_SHELL_H

#include <stddef.h>
#include <vfs.h>

#define SHELL_MAX_LINE 128
#define SHELL_PATH_MAX 128

struct shell_state {
    vfs_node_t cwd;
    const char *input;     /* pipeline input for FIND, NULL when interactive */
    size_t input_length;
    size_t input_pos;
};

/* Run the interactive command interpreter. Returns after EXIT. */
void shell_run(void);

#endif
