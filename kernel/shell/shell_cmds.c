/* PavanOS command implementations (CMD-style names and messages). */

#include <shell_cmds.h>

#include <ascii.h>
#include <console.h>
#include <path.h>
#include <stdint.h>
#include <kstring.h>
#include <vfs.h>
#include <version.h>

#define NAME_COLUMN  16
#define SIZE_COLUMN   8

static void print_padded(const char *text, size_t width)
{
    size_t length = strlen(text);

    console_puts(text);
    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void print_uint_right(uint32_t value, size_t width)
{
    char digits[11];
    size_t count = 0;

    if (value == 0) {
        digits[count++] = '0';
    } else {
        while (value > 0) {
            digits[count++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
    }

    for (size_t i = count; i < width; i++)
        console_putc(' ');

    while (count > 0)
        console_putc(digits[--count]);
}

static void print_entry(const char *name, bool is_dir, uint32_t size)
{
    print_padded(name, NAME_COLUMN);

    if (is_dir) {
        for (size_t i = 5; i < SIZE_COLUMN; i++)
            console_putc(' ');
        console_puts("<DIR>");
    } else {
        print_uint_right(size, SIZE_COLUMN);
    }

    console_putc('\n');
}

static bool current_path(const struct shell_state *state, char *buffer)
{
    return vfs_path_of(state->cwd, buffer, SHELL_PATH_MAX);
}

static int cmd_cd(struct shell_state *state, const struct shell_args *args)
{
    char cwd[SHELL_PATH_MAX];
    char resolved[SHELL_PATH_MAX];

    if (!current_path(state, cwd))
        return SHELL_CONTINUE;

    if (args->count < 2) {
        kprintf("C:%s\n", cwd);
        return SHELL_CONTINUE;
    }

    if (!path_resolve(cwd, args->argv[1], resolved, sizeof(resolved))) {
        kprintf("The system cannot find the path specified.\n");
        return SHELL_CONTINUE;
    }

    vfs_node_t target = vfs_walk(vfs_root(), resolved);
    if (target == VFS_INVALID) {
        kprintf("The system cannot find the path specified.\n");
        return SHELL_CONTINUE;
    }

    if (!vfs_is_dir(target)) {
        kprintf("The directory name is invalid.\n");
        return SHELL_CONTINUE;
    }

    state->cwd = target;
    return SHELL_CONTINUE;
}

static int cmd_cls(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;
    console_clear();
    return SHELL_CONTINUE;
}

static int cmd_dir(struct shell_state *state, const struct shell_args *args)
{
    char cwd[SHELL_PATH_MAX];
    char target_path[SHELL_PATH_MAX];
    vfs_node_t target = state->cwd;

    if (!current_path(state, cwd))
        return SHELL_CONTINUE;

    if (args->count > 1) {
        if (!path_resolve(cwd, args->argv[1], target_path, sizeof(target_path))) {
            kprintf("File Not Found\n");
            return SHELL_CONTINUE;
        }

        target = vfs_walk(vfs_root(), target_path);
        if (target == VFS_INVALID) {
            kprintf("File Not Found\n");
            return SHELL_CONTINUE;
        }
    } else {
        size_t i = 0;
        while (cwd[i] != '\0' && i + 1 < sizeof(target_path)) {
            target_path[i] = cwd[i];
            i++;
        }
        target_path[i] = '\0';
    }

    kprintf(" Volume in drive C is PAVANOS\n\n");
    kprintf(" Directory of C:%s\n\n", target_path);

    if (!vfs_is_dir(target)) {
        print_entry(vfs_name(target), false, vfs_size(target));
        return SHELL_CONTINUE;
    }

    print_entry(".", true, 0);
    if (target != vfs_root())
        print_entry("..", true, 0);

    uint32_t files = 0;
    uint32_t dirs = 0;
    uint32_t bytes = 0;

    for (vfs_node_t child = vfs_first_child(target); child != VFS_INVALID;
         child = vfs_next_sibling(child)) {
        if (vfs_is_dir(child)) {
            dirs++;
        } else {
            files++;
            bytes += vfs_size(child);
        }
        print_entry(vfs_name(child), vfs_is_dir(child), vfs_size(child));
    }

    console_putc('\n');
    print_uint_right(files, 8);
    console_puts(" File(s)");
    print_uint_right(bytes, 12);
    console_puts(" bytes\n");
    print_uint_right(dirs, 8);
    console_puts(" Dir(s)    (in-memory, no disk)\n");

    return SHELL_CONTINUE;
}

static int cmd_echo(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (args->count < 2) {
        kprintf("ECHO is on.\n");
        return SHELL_CONTINUE;
    }

    for (int i = 1; i < args->count; i++) {
        if (i > 1)
            console_putc(' ');
        console_puts(args->argv[i]);
    }

    console_putc('\n');
    return SHELL_CONTINUE;
}

static int cmd_exit(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;
    return SHELL_EXIT;
}

static int cmd_help(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (args->count > 1) {
        for (size_t i = 0; i < shell_command_count; i++) {
            if (ascii_strieq(args->argv[1], shell_commands[i].name)) {
                print_padded(shell_commands[i].name, NAME_COLUMN - 2);
                kprintf("%s\n", shell_commands[i].usage);
                kprintf("\n    %s\n", shell_commands[i].summary);
                return SHELL_CONTINUE;
            }
        }

        kprintf("No help available for '%s'.\n", args->argv[1]);
        return SHELL_CONTINUE;
    }

    kprintf("For more information on a specific command, type HELP command-name.\n");

    for (size_t i = 0; i < shell_command_count; i++) {
        print_padded(shell_commands[i].name, NAME_COLUMN - 2);
        kprintf("%s\n", shell_commands[i].summary);
    }

    return SHELL_CONTINUE;
}

static int cmd_ver(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;
    kprintf("%s [Version %s]\n", PAVANOS_NAME, PAVANOS_VERSION);
    return SHELL_CONTINUE;
}

const struct shell_command shell_commands[] = {
    { "CD",   "[drive:][path]", "Displays the name of or changes the current directory.", cmd_cd },
    { "CLS",  "",               "Clears the screen.", cmd_cls },
    { "DIR",  "[drive:][path]", "Displays a list of files and subdirectories.", cmd_dir },
    { "ECHO", "[message]",      "Displays messages.", cmd_echo },
    { "EXIT", "",               "Quits the command interpreter.", cmd_exit },
    { "HELP", "[command]",      "Provides help information for PavanOS commands.", cmd_help },
    { "VER",  "",               "Displays the PavanOS version.", cmd_ver },
};

const size_t shell_command_count = sizeof(shell_commands) / sizeof(shell_commands[0]);

int shell_execute(struct shell_state *state, const struct shell_args *args)
{
    if (args->count == 0)
        return SHELL_CONTINUE;

    /* CMD quirk: "ECHO." prints a blank line. */
    if (ascii_strieq(args->argv[0], "ECHO.")) {
        console_putc('\n');
        return SHELL_CONTINUE;
    }

    for (size_t i = 0; i < shell_command_count; i++) {
        if (ascii_strieq(args->argv[0], shell_commands[i].name))
            return shell_commands[i].handler(state, args);
    }

    kprintf("'%s' is not recognized as an internal or external command.\n",
            args->argv[0]);

    return SHELL_CONTINUE;
}
