#ifndef PAVANOS_SHELL_H
#define PAVANOS_SHELL_H

#include <vfs.h>

#define SHELL_MAX_LINE 128
#define SHELL_PATH_MAX 128

struct shell_state {
    vfs_node_t cwd;
};

/* Run the interactive command interpreter. Returns after EXIT. */
void shell_run(void);

#endif
