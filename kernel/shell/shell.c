/* PavanOS command interpreter: prompt, line editing and dispatch. */

#include <shell.h>

#include <console.h>
#include <io.h>
#include <keyboard.h>
#include <shell_cmds.h>
#include <shell_parse.h>
#include <vfs.h>

static void print_prompt(const struct shell_state *state)
{
    char path[SHELL_PATH_MAX];

    if (!vfs_path_of(state->cwd, path, sizeof(path)))
        path[0] = '\0';

    kprintf("C:%s>", path);
}

/*
 * Blocking line editor. Returns false for an empty line or when the input
 * exceeded SHELL_MAX_LINE. Backspace edits the line, Enter submits it.
 */
static bool read_line(char *buffer, size_t capacity)
{
    size_t length = 0;
    bool overflow = false;

    for (;;) {
        int c = keyboard_read_char();

        if (c < 0) {
            keyboard_wait_for_input();
            continue;
        }

        if (c == '\n') {
            kprintf("\n");

            if (overflow) {
                kprintf("Command line too long.\n");
                return false;
            }

            buffer[length] = '\0';
            return length > 0;
        }

        if (c == '\b') {
            if (length > 0) {
                length--;
                kprintf("\b \b");
            }
            continue;
        }

        if (c < 0x20 || c > 0x7E)
            continue;

        if (length + 1 >= capacity) {
            overflow = true;
            continue;
        }

        buffer[length++] = (char)c;
        kprintf("%c", c);
    }
}

void shell_run(void)
{
    struct shell_state state;
    struct shell_args args;
    char line[SHELL_MAX_LINE];

    state.cwd = vfs_root();
    state.input = NULL;
    state.input_length = 0;
    state.input_pos = 0;

    for (;;) {
        print_prompt(&state);

        if (!read_line(line, sizeof(line)))
            continue;

        shell_parse(line, &args);

        if (shell_execute(&state, &args) == SHELL_EXIT) {
            kprintf("Shell exited. System idle.\n");
            return;
        }
    }
}
