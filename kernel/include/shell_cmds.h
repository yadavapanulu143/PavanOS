#ifndef PAVANOS_SHELL_CMDS_H
#define PAVANOS_SHELL_CMDS_H

#include <shell.h>
#include <shell_parse.h>

#define SHELL_CONTINUE 0
#define SHELL_EXIT     1

struct shell_command {
    const char *name;
    const char *usage;
    const char *summary;
    int (*handler)(struct shell_state *state, const struct shell_args *args);
};

/* Memory diagnostics and self test (shell/shell_mem.c). */
int cmd_mem(struct shell_state *state, const struct shell_args *args);
int cmd_memtest(struct shell_state *state, const struct shell_args *args);

/* Task manager (shell/shell_sched.c). */
int cmd_tasklist(struct shell_state *state, const struct shell_args *args);
int cmd_kill(struct shell_state *state, const struct shell_args *args);
int cmd_start(struct shell_state *state, const struct shell_args *args);
int cmd_sched(struct shell_state *state, const struct shell_args *args);

extern const struct shell_command shell_commands[];
extern const size_t shell_command_count;

/* Dispatch one parsed command line. */
int shell_execute(struct shell_state *state, const struct shell_args *args);

#endif
