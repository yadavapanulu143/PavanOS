/* PavanOS command implementations (CMD-style names, syntax and messages). */

#include <shell_cmds.h>

#include <ascii.h>
#include <ata.h>
#include <block.h>
#include <elf.h>
#include <fdtable.h>
#include <ipc.h>
#include <console.h>
#include <io.h>
#include <keyboard.h>
#include <kstring.h>
#include <path.h>
#include <pfs.h>
#include <proc.h>
#include <sched.h>
#include <stdint.h>
#include <thread.h>
#include <user.h>
#include <user_exec.h>
#include <user_image.h>
#include <vfs.h>
#include <volumes.h>
#include <version.h>

#define NAME_COLUMN 16
#define SIZE_COLUMN  8
#define COPY_CHUNK 512
#define MESSAGE_MAX 256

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

static bool drive_ready(const struct shell_state *state)
{
    if (state->cwd == VFS_INVALID) {
        kprintf("%s\n", vfs_strerror(VFS_ENOTFORMATTED));
        return false;
    }
    return true;
}

static bool current_path(const struct shell_state *state, char *buffer)
{
    return vfs_path_of(state->cwd, buffer, SHELL_PATH_MAX);
}

static bool resolve_into(const struct shell_state *state, const char *argument,
                         char *out)
{
    char cwd[SHELL_PATH_MAX];

    if (!current_path(state, cwd))
        return false;

    return path_resolve(cwd, argument, out, SHELL_PATH_MAX);
}

/* Split "\A\B\C" into "\A\B" and "C"; "\X" becomes "\" and "X". */
static bool split_path(const char *path, char *parent, size_t parent_size,
                       char *name, size_t name_size)
{
    size_t length = strlen(path);
    size_t split = length;

    while (split > 0 && path[split - 1] != '\\')
        split--;

    if (split == 0)
        return false;

    size_t name_length = length - split;
    if (name_length == 0 || name_length + 1 > name_size)
        return false;

    size_t parent_length = split - 1;

    if (parent_length == 0) {
        if (parent_size < 2)
            return false;
        parent[0] = '\\';
        parent[1] = '\0';
    } else {
        if (parent_length + 1 > parent_size)
            return false;
        for (size_t i = 0; i < parent_length; i++)
            parent[i] = path[i];
        parent[parent_length] = '\0';
    }

    for (size_t i = 0; i < name_length; i++)
        name[i] = path[split + i];
    name[name_length] = '\0';

    return true;
}

/* Walk a resolved path and require that it is an existing file. */
static vfs_node_t open_file(const struct shell_state *state, const char *argument)
{
    char path[SHELL_PATH_MAX];

    if (!resolve_into(state, argument, path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return VFS_INVALID;
    }

    vfs_node_t node = vfs_walk(vfs_root(), path);
    if (node == VFS_INVALID) {
        kprintf("%s\n", vfs_strerror(VFS_ENOENT));
        return VFS_INVALID;
    }

    if (vfs_is_dir(node)) {
        kprintf("%s\n", vfs_strerror(VFS_EISDIR));
        return VFS_INVALID;
    }

    return node;
}

/* Create a file at a resolved path, returning its node. */
static vfs_node_t create_at(const char *path)
{
    char parent_path[SHELL_PATH_MAX];
    char name[SHELL_PATH_MAX];

    if (!split_path(path, parent_path, sizeof(parent_path), name, sizeof(name))) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return VFS_INVALID;
    }

    vfs_node_t parent = vfs_walk(vfs_root(), parent_path);
    if (parent == VFS_INVALID) {
        kprintf("%s\n", vfs_strerror(VFS_ENOENT));
        return VFS_INVALID;
    }

    vfs_node_t node = vfs_create_file(parent, name, 0);
    if (node == VFS_INVALID) {
        kprintf("%s\n", vfs_strerror(vfs_last_error()));
        return VFS_INVALID;
    }

    return node;
}

static bool is_ancestor(vfs_node_t candidate, vfs_node_t node)
{
    for (vfs_node_t current = node; current != VFS_INVALID;
         current = vfs_parent(current)) {
        if (current == candidate)
            return true;
    }

    return false;
}

static int write_message_to_file(struct shell_state *state, const char *target,
                                 const char *data, uint32_t length, bool append)
{
    char path[SHELL_PATH_MAX];

    if (!resolve_into(state, target, path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t node = vfs_walk(vfs_root(), path);
    uint32_t offset = 0;

    if (node != VFS_INVALID) {
        if (vfs_is_dir(node)) {
            kprintf("%s\n", vfs_strerror(VFS_EISDIR));
            return SHELL_CONTINUE;
        }

        if (append) {
            offset = vfs_size(node);
        } else {
            int rc = vfs_remove(node);
            if (rc != VFS_OK) {
                kprintf("%s\n", vfs_strerror(rc));
                return SHELL_CONTINUE;
            }
            node = VFS_INVALID;
        }
    }

    if (node == VFS_INVALID) {
        node = create_at(path);
        if (node == VFS_INVALID)
            return SHELL_CONTINUE;
    }

    int rc = vfs_write(node, offset, data, length);
    if (rc != VFS_OK)
        kprintf("%s\n", vfs_strerror(rc));

    return SHELL_CONTINUE;
}

static int cmd_cd(struct shell_state *state, const struct shell_args *args)
{
    char cwd[SHELL_PATH_MAX];
    char resolved[SHELL_PATH_MAX];

    if (!drive_ready(state))
        return SHELL_CONTINUE;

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

static int cmd_chkdsk(struct shell_state *state, const struct shell_args *args)
{
    if (args->count >= 2) {
        if (ascii_strieq(args->argv[1], "/F") ||
            ascii_strieq(args->argv[1], "/R")) {
            kprintf("CHKDSK is read-only; automatic repair is not supported.\n");
            kprintf("Back up the volume, then run FORMAT C: to rebuild it.\n");
            return SHELL_CONTINUE;
        }

        kprintf("The syntax of the command is incorrect. Usage: CHKDSK [/F]\n");
        return SHELL_CONTINUE;
    }

    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (vfs_backend() != pfs_backend()) {
        kprintf("CHKDSK requires the PavanFS disk backend.\n");
        return SHELL_CONTINUE;
    }

    struct pfs_info info;

    /* Serialise the scan against a concurrent user write or DEL. */
    vfs_guard_enter();
    int rc = pfs_check(&info);
    vfs_guard_leave();

    kprintf("PavanFS volume C: check\n");
    kprintf("  total sectors : %u\n", info.total_sectors);
    kprintf("  data blocks   : %u\n", info.data_blocks);
    kprintf("  free blocks   : %u\n", info.free_blocks);
    kprintf("  used blocks   : %u\n", info.used_blocks);
    kprintf("  inodes in use : %u\n", info.used_inodes);
    kprintf("  problems      : %u\n", info.problems);

    if (info.problems != 0) {
        if (info.bad_superblock)
            kprintf("    superblock    : %u\n", info.bad_superblock);
        if (info.bad_inodes)
            kprintf("    inode table   : %u\n", info.bad_inodes);
        if (info.bad_directories)
            kprintf("    directories   : %u\n", info.bad_directories);
        if (info.bad_block_refs)
            kprintf("    block refs    : %u\n", info.bad_block_refs);
        if (info.duplicate_blocks)
            kprintf("    duplicate blk : %u\n", info.duplicate_blocks);
        if (info.orphan_inodes)
            kprintf("    orphan inodes : %u\n", info.orphan_inodes);
        if (info.leaked_blocks)
            kprintf("    leaked blocks : %u\n", info.leaked_blocks);
        if (info.bad_sizes)
            kprintf("    bad sizes     : %u\n", info.bad_sizes);
        if (info.bad_free_counts)
            kprintf("    free counts   : %u\n", info.bad_free_counts);
    }

    if (rc == VFS_OK)
        kprintf("The volume is clean.\n");
    else
        kprintf("Problems were found. CHKDSK made no changes; back up your "
                "files and run FORMAT C:.\n");

    return SHELL_CONTINUE;
}

static int cmd_cls(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;
    console_clear();
    return SHELL_CONTINUE;
}

static int cmd_copy(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count < 3) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    vfs_node_t source = open_file(state, args->argv[1]);
    if (source == VFS_INVALID)
        return SHELL_CONTINUE;

    char source_name[SHELL_PATH_MAX];
    {
        const char *name = vfs_name(source);
        size_t i = 0;
        while (name[i] != '\0' && i + 1 < sizeof(source_name)) {
            source_name[i] = name[i];
            i++;
        }
        source_name[i] = '\0';
    }

    char destination[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[2], destination)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t existing = vfs_walk(vfs_root(), destination);
    if (existing != VFS_INVALID && vfs_is_dir(existing)) {
        size_t length = strlen(destination);
        size_t name_length = strlen(source_name);

        if (length + 1 + name_length + 1 > sizeof(destination)) {
            kprintf("%s\n", vfs_strerror(VFS_ENAMETOOLONG));
            return SHELL_CONTINUE;
        }

        if (length > 1 || destination[0] != '\\')
            destination[length++] = '\\';
        for (size_t i = 0; i < name_length; i++)
            destination[length++] = source_name[i];
        destination[length] = '\0';

        existing = vfs_walk(vfs_root(), destination);
    }

    if (existing == source) {
        kprintf("The file cannot be copied onto itself.\n");
        print_uint_right(0, 8);
        kprintf(" file(s) copied.\n");
        return SHELL_CONTINUE;
    }

    if (existing != VFS_INVALID) {
        if (vfs_is_dir(existing)) {
            kprintf("%s\n", vfs_strerror(VFS_EISDIR));
            return SHELL_CONTINUE;
        }

        int rc = vfs_remove(existing);
        if (rc != VFS_OK) {
            kprintf("%s\n", vfs_strerror(rc));
            return SHELL_CONTINUE;
        }
    }

    vfs_node_t target = create_at(destination);
    if (target == VFS_INVALID)
        return SHELL_CONTINUE;

    uint8_t buffer[COPY_CHUNK];
    uint32_t size = vfs_size(source);
    uint32_t offset = 0;

    while (offset < size) {
        uint32_t chunk = size - offset;
        if (chunk > sizeof(buffer))
            chunk = sizeof(buffer);

        int rc = vfs_read(source, offset, buffer, chunk);
        if (rc == VFS_OK)
            rc = vfs_write(target, offset, buffer, chunk);

        if (rc != VFS_OK) {
            kprintf("%s\n", vfs_strerror(rc));
            (void)vfs_remove(target);
            return SHELL_CONTINUE;
        }

        offset += chunk;
    }

    print_uint_right(1, 8);
    kprintf(" file(s) copied.\n");

    return SHELL_CONTINUE;
}

static int cmd_del(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count < 2) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    char path[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[1], path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t node = vfs_walk(vfs_root(), path);
    if (node == VFS_INVALID) {
        kprintf("Could Not Find %s\n", path);
        return SHELL_CONTINUE;
    }

    if (vfs_is_dir(node)) {
        kprintf("%s\n", vfs_strerror(VFS_EISDIR));
        return SHELL_CONTINUE;
    }

    int rc = vfs_remove(node);
    if (rc != VFS_OK)
        kprintf("%s\n", vfs_strerror(rc));

    return SHELL_CONTINUE;
}

static int cmd_dir(struct shell_state *state, const struct shell_args *args)
{
    char cwd[SHELL_PATH_MAX];
    char target_path[SHELL_PATH_MAX];
    vfs_node_t target = state->cwd;

    if (!drive_ready(state))
        return SHELL_CONTINUE;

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
        bool is_dir = vfs_is_dir(child);

        if (is_dir) {
            dirs++;
        } else {
            files++;
            bytes += vfs_size(child);
        }
        print_entry(vfs_name(child), is_dir, vfs_size(child));
    }

    console_putc('\n');
    print_uint_right(files, 8);
    console_puts(" File(s)");
    print_uint_right(bytes, 12);
    console_puts(" bytes\n");

    uint32_t free_bytes;
    uint32_t total_bytes;

    print_uint_right(dirs, 8);
    if (vfs_stats(&free_bytes, &total_bytes)) {
        console_puts(" Dir(s)");
        print_uint_right(free_bytes, 12);
        console_puts(" bytes free\n");
    } else {
        console_puts(" Dir(s)    (in-memory, no disk)\n");
    }

    return SHELL_CONTINUE;
}

static int cmd_echo(struct shell_state *state, const struct shell_args *args)
{
    int redirect = -1;
    bool append = false;

    for (int i = 1; i < args->count; i++) {
        if (args->argv[i][0] == '>' && args->argv[i][1] == '\0') {
            redirect = i;
            break;
        }
        if (args->argv[i][0] == '>' && args->argv[i][1] == '>' &&
            args->argv[i][2] == '\0') {
            redirect = i;
            append = true;
            break;
        }
    }

    if (redirect >= 0) {
        if (!drive_ready(state))
            return SHELL_CONTINUE;

        if (redirect + 1 >= args->count) {
            kprintf("The syntax of the command is incorrect.\n");
            return SHELL_CONTINUE;
        }

        char message[MESSAGE_MAX];
        size_t used = 0;

        for (int i = 1; i < redirect; i++) {
            if (i > 1 && used + 1 < sizeof(message))
                message[used++] = ' ';

            const char *text = args->argv[i];
            for (size_t k = 0; text[k] != '\0' && used + 2 < sizeof(message); k++)
                message[used++] = text[k];
        }

        message[used++] = '\n';
        message[used] = '\0';

        return write_message_to_file(state, args->argv[redirect + 1], message,
                                     (uint32_t)used, append);
    }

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

static int prompt_yes_no(void)
{
    for (;;) {
        int c = keyboard_read_char();

        if (c < 0) {
            keyboard_wait_for_input();
            continue;
        }

        if (c == 'y' || c == 'Y') {
            kprintf("Y\n");
            return 1;
        }

        if (c == 'n' || c == 'N' || c == '\n' || c == '\r') {
            kprintf("N\n");
            return 0;
        }
    }
}

static int cmd_format(struct shell_state *state, const struct shell_args *args)
{
    if (args->count < 2 || !(ascii_strieq(args->argv[1], "C:") ||
                            ascii_strieq(args->argv[1], "C"))) {
        kprintf("The syntax of the command is incorrect. Usage: FORMAT C:\n");
        return SHELL_CONTINUE;
    }

    int volume = block_current_volume();

    if (volume < 0) {
        kprintf("No volume is selected; nothing to format.\n");
        return SHELL_CONTINUE;
    }

    struct block_device *dev = block_device_at(volume);

    /* A read-only volume is refused before the prompt: PavanOS never writes to
     * an internal disk, and asking for confirmation first would suggest that
     * the answer could change that. */
    if (dev != NULL && dev->read_only) {
        kprintf("Drive C: is read-only: PavanOS never writes to an internal "
                "disk.\n");
        return SHELL_CONTINUE;
    }

    kprintf("\nWARNING: ALL DATA ON DRIVE C: WILL BE LOST!\n");
    kprintf("Proceed with Format (Y/N)? ");

    if (!prompt_yes_no())
        return SHELL_CONTINUE;

    vfs_guard_enter();
    int rc = pfs_format(dev);

    if (rc != VFS_OK) {
        vfs_guard_leave();
        kprintf("Format failed: %s\n", vfs_strerror(rc));
        return SHELL_CONTINUE;
    }

    vfs_set_backend(pfs_backend());
    vfs_guard_leave();
    state->cwd = vfs_root();

    uint32_t free_bytes = 0;
    uint32_t total_bytes = 0;
    (void)vfs_stats(&free_bytes, &total_bytes);

    volumes_refresh();
    kprintf("Format complete.\n");
    kprintf("  %u KiB total, %u KiB free\n", total_bytes / 1024, free_bytes / 1024);

    return SHELL_CONTINUE;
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

static int cmd_md(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count < 2) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    char path[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[1], path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    char parent_path[SHELL_PATH_MAX];
    char name[SHELL_PATH_MAX];

    if (!split_path(path, parent_path, sizeof(parent_path), name, sizeof(name))) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t parent = vfs_walk(vfs_root(), parent_path);
    if (parent == VFS_INVALID) {
        kprintf("The system cannot find the path specified.\n");
        return SHELL_CONTINUE;
    }

    if (vfs_mkdir(parent, name) == VFS_INVALID) {
        int error = vfs_last_error();

        if (error == VFS_EEXIST)
            kprintf("A subdirectory or file %s already exists.\n", name);
        else
            kprintf("%s\n", vfs_strerror(error));
    }

    return SHELL_CONTINUE;
}

static int cmd_move(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count < 3) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    char source_path[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[1], source_path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t source = vfs_walk(vfs_root(), source_path);
    if (source == VFS_INVALID) {
        kprintf("%s\n", vfs_strerror(VFS_ENOENT));
        return SHELL_CONTINUE;
    }

    char destination[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[2], destination)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t target = vfs_walk(vfs_root(), destination);

    if (target != VFS_INVALID && vfs_is_dir(target)) {
        char source_name[SHELL_PATH_MAX];
        const char *name = vfs_name(source);
        size_t i = 0;
        while (name[i] != '\0' && i + 1 < sizeof(source_name)) {
            source_name[i] = name[i];
            i++;
        }
        source_name[i] = '\0';

        size_t length = strlen(destination);
        if (length + 1 + strlen(source_name) + 1 > sizeof(destination)) {
            kprintf("%s\n", vfs_strerror(VFS_ENAMETOOLONG));
            return SHELL_CONTINUE;
        }

        if (length > 1 || destination[0] != '\\')
            destination[length++] = '\\';
        for (size_t k = 0; source_name[k] != '\0'; k++)
            destination[length++] = source_name[k];
        destination[length] = '\0';

        target = vfs_walk(vfs_root(), destination);
    }

    if (target != VFS_INVALID) {
        if (target == source)
            return SHELL_CONTINUE;

        if (vfs_is_dir(target)) {
            kprintf("%s\n", vfs_strerror(VFS_EISDIR));
            return SHELL_CONTINUE;
        }

        int rc = vfs_remove(target);
        if (rc != VFS_OK) {
            kprintf("%s\n", vfs_strerror(rc));
            return SHELL_CONTINUE;
        }
    }

    char parent_path[SHELL_PATH_MAX];
    char name[SHELL_PATH_MAX];

    if (!split_path(destination, parent_path, sizeof(parent_path), name, sizeof(name))) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t parent = vfs_walk(vfs_root(), parent_path);
    if (parent == VFS_INVALID) {
        kprintf("The system cannot find the path specified.\n");
        return SHELL_CONTINUE;
    }

    if (vfs_is_dir(source) && (parent == source || is_ancestor(source, parent))) {
        kprintf("Access is denied.\n");
        return SHELL_CONTINUE;
    }

    int rc = vfs_move(source, parent, name);
    if (rc != VFS_OK)
        kprintf("%s\n", vfs_strerror(rc));

    return SHELL_CONTINUE;
}

static int cmd_rd(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count < 2) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    char path[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[1], path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t node = vfs_walk(vfs_root(), path);
    if (node == VFS_INVALID) {
        kprintf("%s\n", vfs_strerror(VFS_ENOENT));
        return SHELL_CONTINUE;
    }

    if (!vfs_is_dir(node)) {
        kprintf("%s\n", vfs_strerror(VFS_ENOTDIR));
        return SHELL_CONTINUE;
    }

    if (node == state->cwd || is_ancestor(node, state->cwd)) {
        kprintf("Access is denied.\n");
        return SHELL_CONTINUE;
    }

    int rc = vfs_rmdir(node);
    if (rc != VFS_OK)
        kprintf("%s\n", vfs_strerror(rc));

    return SHELL_CONTINUE;
}

static int cmd_ren(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count != 3) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    const char *newname = args->argv[2];

    for (size_t i = 0; newname[i] != '\0'; i++) {
        if (newname[i] == '\\' || newname[i] == '/' || newname[i] == ':') {
            kprintf("The syntax of the command is incorrect.\n");
            return SHELL_CONTINUE;
        }
    }

    char path[SHELL_PATH_MAX];
    if (!resolve_into(state, args->argv[1], path)) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t node = vfs_walk(vfs_root(), path);
    if (node == VFS_INVALID) {
        kprintf("Duplicate file name or file not found\n");
        return SHELL_CONTINUE;
    }

    int rc = vfs_rename(node, newname);
    if (rc != VFS_OK) {
        if (rc == VFS_EEXIST || rc == VFS_ENOENT)
            kprintf("Duplicate file name or file not found\n");
        else
            kprintf("%s\n", vfs_strerror(rc));
    }

    return SHELL_CONTINUE;
}

static int cmd_type(struct shell_state *state, const struct shell_args *args)
{
    if (!drive_ready(state))
        return SHELL_CONTINUE;

    if (args->count < 2) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    vfs_node_t node = open_file(state, args->argv[1]);
    if (node == VFS_INVALID)
        return SHELL_CONTINUE;

    uint8_t buffer[COPY_CHUNK];
    uint32_t size = vfs_size(node);
    uint32_t offset = 0;
    char last = '\n';

    /* A corrupt inode may report size 0.  Probe one byte so TYPE reports the
     * I/O error instead of silently printing nothing. */
    if (size == 0) {
        uint8_t probe;
        int rc = vfs_read(node, 0, &probe, 1);

        if (rc != VFS_OK) {
            kprintf("%s\n", vfs_strerror(rc));
            return SHELL_CONTINUE;
        }
    }

    while (offset < size) {
        uint32_t chunk = size - offset;
        if (chunk > sizeof(buffer))
            chunk = sizeof(buffer);

        int rc = vfs_read(node, offset, buffer, chunk);
        if (rc != VFS_OK) {
            kprintf("%s\n", vfs_strerror(rc));
            return SHELL_CONTINUE;
        }

        for (uint32_t i = 0; i < chunk; i++) {
            console_putc((char)buffer[i]);
            last = (char)buffer[i];
        }

        offset += chunk;
    }

    if (size > 0 && last != '\n')
        console_putc('\n');

    return SHELL_CONTINUE;
}

static int cmd_ver(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;
    kprintf("%s [Version %s]\n", PAVANOS_NAME, PAVANOS_VERSION);
    return SHELL_CONTINUE;
}

static int cmd_ipc(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    const struct ipc_stats *stats = ipc_stats_get();
    unsigned active_pipes = 0;
    unsigned active_queues = 0;

    for (int i = 0; i < IPC_MAX_PIPES; i++) {
        if (ipc_pipe_valid(i))
            active_pipes++;
    }

    for (int i = 0; i < IPC_MAX_QUEUES; i++) {
        if (ipc_queue_valid(i))
            active_queues++;
    }

    kprintf("IPC objects: %u pipes active, %u queues active\n",
            active_pipes, active_queues);
    kprintf("Pipes:   created %u, destroyed %u, bytes written %u, read %u\n",
            (unsigned)stats->pipes_created,
            (unsigned)stats->pipes_destroyed,
            (unsigned)stats->pipe_bytes_written,
            (unsigned)stats->pipe_bytes_read);
    kprintf("Queues:  created %u, destroyed %u, sent %u, received %u\n",
            (unsigned)stats->queues_created,
            (unsigned)stats->queues_destroyed,
            (unsigned)stats->messages_sent,
            (unsigned)stats->messages_received);
    kprintf("Limits:  %u pipes x %u bytes\n",
            (unsigned)IPC_MAX_PIPES, (unsigned)IPC_PIPE_CAPACITY);
    kprintf("         %u queues x %u messages x %u bytes\n",
            (unsigned)IPC_MAX_QUEUES, (unsigned)IPC_QUEUE_MAX_MESSAGES,
            (unsigned)IPC_MESSAGE_MAX);

    return SHELL_CONTINUE;
}

static int cmd_find(struct shell_state *state, const struct shell_args *args)
{
    if (args->count < 2) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    if (state->input == NULL) {
        kprintf("FIND: no pipeline input.\n");
        return SHELL_CONTINUE;
    }

    const char *needle = args->argv[1];
    size_t needle_length = strlen(needle);
    size_t position = 0;

    while (position < state->input_length) {
        size_t end = position;

        while (end < state->input_length && state->input[end] != '\n')
            end++;

        bool match = false;

        if (needle_length == 0) {
            match = true;
        } else {
            for (size_t i = position; i + needle_length <= end; i++) {
                size_t j = 0;

                while (j < needle_length &&
                       state->input[i + j] == needle[j])
                    j++;

                if (j == needle_length) {
                    match = true;
                    break;
                }
            }
        }

        if (match) {
            for (size_t i = position; i < end; i++)
                console_putc(state->input[i]);

            console_putc('\n');
        }

        position = end + 1;
    }

    return SHELL_CONTINUE;
}

/* Two-command pipeline support.  A pipeline between user programs uses a real
 * kernel pipe and descriptor inheritance.  When a shell builtin is on one
 * side, its output (or the pipe contents) is captured in this buffer; FIND is
 * the builtin that consumes it. */
#define PIPELINE_CAPTURE_MAX 8192u

struct pipeline_capture {
    char *data;
    size_t capacity;
    size_t used;
    bool overflow;
};

static char pipeline_buffer[PIPELINE_CAPTURE_MAX];

static void capture_char(char c, void *context)
{
    struct pipeline_capture *capture = context;

    if (capture->used < capture->capacity)
        capture->data[capture->used++] = c;
    else
        capture->overflow = true;
}

static int dispatch_command(struct shell_state *state,
                            const struct shell_args *args)
{
    if (args->count == 0)
        return SHELL_CONTINUE;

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

static bool command_is_program(const char *name)
{
    return user_find(name) != NULL || elf_find(name) != NULL;
}

static void wait_for_child(uint32_t pid)
{
    for (;;) {
        struct process *child = proc_lookup(thread_table(), pid);

        if (child == NULL)
            return;

        if (child->state == PROC_TERMINATED) {
            int status = 0;

            (void)thread_reap_child(child, &status);
            return;
        }

        thread_sleep(1);
    }
}

/* The shell runs with interrupts enabled, so a timer switch could interleave
 * another process with a shell-side ring update.  A syscall is an interrupt
 * gate and is already atomic; the shell helpers close the same window. */
static int pipeline_pipe_create(void)
{
    sched_preempt_disable();
    int object = ipc_pipe_create();
    sched_preempt_enable();
    return object;
}

static void pipeline_pipe_retain(int object, bool write_end)
{
    sched_preempt_disable();
    ipc_pipe_retain(object, write_end);
    sched_preempt_enable();
}

static uint32_t pipeline_pipe_available(int object)
{
    sched_preempt_disable();
    uint32_t available = ipc_pipe_available(object);
    sched_preempt_enable();
    return available;
}

static uint32_t pipeline_pipe_read(int object, void *dst, uint32_t max)
{
    sched_preempt_disable();
    uint32_t copied = ipc_pipe_read(object, dst, max);
    sched_preempt_enable();
    return copied;
}

static uint32_t pipeline_pipe_write(int object, const void *src,
                                    uint32_t length)
{
    sched_preempt_disable();
    uint32_t copied = ipc_pipe_write(object, src, length);
    sched_preempt_enable();
    return copied;
}

static void release_pipe_ref(int object, bool write_end)
{
    struct wait_queue *readers = ipc_pipe_read_queue(object);
    struct wait_queue *writers = ipc_pipe_write_queue(object);

    sched_preempt_disable();
    uint32_t flags = ipc_pipe_release(object, write_end);
    sched_preempt_enable();

    if ((flags & IPC_WAKE_READERS) != 0 && readers != NULL)
        (void)thread_wake_queue_all(readers);

    if ((flags & IPC_WAKE_WRITERS) != 0 && writers != NULL)
        (void)thread_wake_queue_all(writers);
}

static void seed_pipe(struct fd_seed *seed, int fd, int object, bool write_end)
{
    memset(seed, 0, sizeof(*seed));
    seed->fd = fd;
    seed->entry.used = true;
    seed->entry.kind = FD_KIND_PIPE;
    seed->entry.access = write_end ? FD_ACCESS_WRITE : FD_ACCESS_READ;
    seed->entry.node = VFS_INVALID;
    seed->entry.object = object;
    seed->entry.cursor = VFS_INVALID;
}

static int spawn_pipeline_program(const struct shell_args *command,
                                  const struct fd_seed *seeds, int seed_count,
                                  int stdin_fd, int stdout_fd)
{
    int detail = 0;

    return user_exec_spawn_seeded(command->argv[0], command->count,
                                  (const char *const *)command->argv, seeds,
                                  seed_count, stdin_fd, stdout_fd, &detail);
}

static int run_captured_builtin(struct shell_state *state,
                                const struct shell_args *command,
                                struct pipeline_capture *capture)
{
    console_set_output_hook(capture_char, capture);
    int rc = dispatch_command(state, command);
    console_set_output_hook(NULL, NULL);
    return rc;
}

static int run_builtin_with_input(struct shell_state *state,
                                  const struct shell_args *command,
                                  const struct pipeline_capture *capture)
{
    const char *old_input = state->input;
    size_t old_length = state->input_length;
    size_t old_position = state->input_pos;

    state->input = capture->data;
    state->input_length = capture->used;
    state->input_pos = 0;

    int rc = dispatch_command(state, command);

    state->input = old_input;
    state->input_length = old_length;
    state->input_pos = old_position;
    return rc;
}

static int pipeline_programs(struct shell_state *state,
                             const struct shell_args *left,
                             const struct shell_args *right)
{
    (void)state;

    int object = pipeline_pipe_create();

    if (object < 0) {
        kprintf("Not enough IPC objects.\n");
        return SHELL_CONTINUE;
    }

    pipeline_pipe_retain(object, false);
    pipeline_pipe_retain(object, true);

    struct fd_seed write_seed;
    struct fd_seed read_seed;
    seed_pipe(&write_seed, 1, object, true);
    seed_pipe(&read_seed, 0, object, false);

    int left_pid = spawn_pipeline_program(left, &write_seed, 1, -1, 1);
    int right_pid = spawn_pipeline_program(right, &read_seed, 1, 0, -1);

    release_pipe_ref(object, false);
    release_pipe_ref(object, true);

    if (left_pid < 0)
        kprintf("'%s' could not be started.\n", left->argv[0]);

    if (right_pid < 0)
        kprintf("'%s' could not be started.\n", right->argv[0]);

    if (left_pid > 0)
        wait_for_child((uint32_t)left_pid);

    if (right_pid > 0)
        wait_for_child((uint32_t)right_pid);

    return SHELL_CONTINUE;
}

static int pipeline_builtins(struct shell_state *state,
                             const struct shell_args *left,
                             const struct shell_args *right)
{
    struct pipeline_capture capture = {
        pipeline_buffer, sizeof(pipeline_buffer), 0, false
    };

    (void)run_captured_builtin(state, left, &capture);

    if (capture.overflow)
        kprintf("Pipeline output truncated.\n");

    return run_builtin_with_input(state, right, &capture);
}

static int pipeline_builtin_to_program(struct shell_state *state,
                                       const struct shell_args *left,
                                       const struct shell_args *right)
{
    struct pipeline_capture capture = {
        pipeline_buffer, sizeof(pipeline_buffer), 0, false
    };

    (void)run_captured_builtin(state, left, &capture);

    if (capture.overflow)
        kprintf("Pipeline output truncated.\n");

    int object = pipeline_pipe_create();

    if (object < 0) {
        kprintf("Not enough IPC objects.\n");
        return SHELL_CONTINUE;
    }

    pipeline_pipe_retain(object, true);

    struct fd_seed read_seed;
    seed_pipe(&read_seed, 0, object, false);

    int pid = spawn_pipeline_program(right, &read_seed, 1, 0, -1);

    if (pid < 0) {
        kprintf("'%s' could not be started.\n", right->argv[0]);
        release_pipe_ref(object, true);
        return SHELL_CONTINUE;
    }

    size_t offset = 0;

    while (offset < capture.used && ipc_pipe_read_refs(object) > 0) {
        uint32_t wrote = pipeline_pipe_write(object, capture.data + offset,
                                             (uint32_t)(capture.used - offset));

        if (wrote > 0) {
            offset += wrote;
            (void)thread_wake_queue_one(ipc_pipe_read_queue(object));
        } else {
            thread_sleep(1);
        }
    }

    release_pipe_ref(object, true);
    wait_for_child((uint32_t)pid);
    return SHELL_CONTINUE;
}

static int pipeline_program_to_builtin(struct shell_state *state,
                                       const struct shell_args *left,
                                       const struct shell_args *right)
{
    struct pipeline_capture capture = {
        pipeline_buffer, sizeof(pipeline_buffer), 0, false
    };

    int object = pipeline_pipe_create();

    if (object < 0) {
        kprintf("Not enough IPC objects.\n");
        return SHELL_CONTINUE;
    }

    pipeline_pipe_retain(object, false);

    struct fd_seed write_seed;
    seed_pipe(&write_seed, 1, object, true);

    int pid = spawn_pipeline_program(left, &write_seed, 1, -1, 1);

    if (pid < 0) {
        kprintf("'%s' could not be started.\n", left->argv[0]);
        release_pipe_ref(object, false);
        return SHELL_CONTINUE;
    }

    for (;;) {
        uint32_t available = pipeline_pipe_available(object);
        bool drained = false;

        if (available > 0) {
            uint32_t room = (uint32_t)(capture.capacity - capture.used);

            if (room == 0) {
                capture.overflow = true;
                char discard[64];
                (void)pipeline_pipe_read(object, discard, sizeof(discard));
                drained = true;
            } else {
                if (available > room)
                    available = room;

                capture.used += pipeline_pipe_read(
                    object, capture.data + capture.used, available);
                drained = true;
            }

            (void)thread_wake_queue_one(ipc_pipe_write_queue(object));
        }

        if (drained)
            continue;

        struct process *child = proc_lookup(thread_table(), (uint32_t)pid);

        if (child == NULL || child->state == PROC_TERMINATED)
            break;

        thread_sleep(1);
    }

    release_pipe_ref(object, false);
    wait_for_child((uint32_t)pid);

    if (capture.overflow)
        kprintf("Pipeline output truncated.\n");

    return run_builtin_with_input(state, right, &capture);
}

static int execute_pipeline(struct shell_state *state,
                            const struct shell_args *args)
{
    int split = -1;

    for (int i = 0; i < args->count; i++) {
        if (strcmp(args->argv[i], "|") != 0)
            continue;

        if (split >= 0) {
            kprintf("Only two-command pipelines are supported.\n");
            return SHELL_CONTINUE;
        }

        split = i;
    }

    if (split <= 0 || split + 1 >= args->count) {
        kprintf("The syntax of the command is incorrect.\n");
        return SHELL_CONTINUE;
    }

    struct shell_args left = { 0, { 0 } };
    struct shell_args right = { 0, { 0 } };

    left.count = split;
    right.count = args->count - split - 1;

    for (int i = 0; i < left.count; i++)
        left.argv[i] = args->argv[i];

    for (int i = 0; i < right.count; i++)
        right.argv[i] = args->argv[split + 1 + i];

    bool left_program = command_is_program(left.argv[0]);
    bool right_program = command_is_program(right.argv[0]);

    if (left_program && right_program)
        return pipeline_programs(state, &left, &right);

    if (!left_program && !right_program)
        return pipeline_builtins(state, &left, &right);

    if (!left_program && right_program)
        return pipeline_builtin_to_program(state, &left, &right);

    return pipeline_program_to_builtin(state, &left, &right);
}

const struct shell_command shell_commands[] = {
    { "ACPI",   "",               "Shows read-only ACPI table discovery.", cmd_acpi },
    { "ATA",    "",               "Shows the ATA PIO drives and identify data.", cmd_ata },
    { "BOOTINFO", "",             "Shows how PavanOS was booted and what the screen is.", cmd_bootinfo },
    { "CD",     "[drive:][path]", "Displays the name of or changes the current directory.", cmd_cd },
    { "CHKDSK", "[/F]",           "Checks the PavanFS volume for consistency problems.", cmd_chkdsk },
    { "CLS",    "",               "Clears the screen.", cmd_cls },
    { "COPY",   "source [destination]", "Copies one file to another location.", cmd_copy },
    { "DEL",    "[drive:][path]name", "Deletes one file.", cmd_del },
    { "DIR",    "[drive:][path]", "Displays a list of files and subdirectories.", cmd_dir },
    { "DEVICES", "",              "Lists PCI, ATA, block and USB hardware devices.", cmd_devices },
    { "DISKS",  "",               "Lists block devices, their bus and read-only state.", cmd_disks },
    { "DRIVERS", "",              "Lists registered drivers and their bound devices.", cmd_drivers },
    { "ECHO",   "[message] [> file]", "Displays messages or writes them to a file.", cmd_echo },
    { "EXEC",   "<path> [args...]", "Loads a PEXE or ELF64 executable from a file.", cmd_exec },
    { "EXIT",   "",               "Quits the command interpreter.", cmd_exit },
    { "FIND",   "\"text\"",         "Prints lines from a pipeline containing text.", cmd_find },
    { "FORMAT", "C:",             "Formats drive C: and destroys all data on it.", cmd_format },
    { "HELP",   "[command]",      "Provides help information for PavanOS commands.", cmd_help },
    { "HWINFO", "",               "Shows a compact hardware summary.", cmd_hwinfo },
    { "IPC",    "",               "Displays pipe and message queue statistics.", cmd_ipc },
    { "KILL",   "<pid>",          "Terminates a task by process id.", cmd_kill },
    { "MD",     "[drive:]path",   "Creates a directory.", cmd_md },
    { "MEM",    "",               "Displays physical and virtual memory statistics.", cmd_mem },
    { "MEMTEST", "[pages]",       "Runs the kernel memory self test.", cmd_memtest },
    { "MOUNT",  "[volume]",       "Lists volumes or mounts one as C:.", cmd_mount },
    { "MOVE",   "source destination", "Moves a file or renames a directory.", cmd_move },
    { "NVME",   "",               "Shows the NVMe controller and its namespace.", cmd_nvme },
    { "PCI",    "[address]",      "Lists PCI devices or shows one device in detail.", cmd_pci },
    { "POWER",  "",               "Shows the shutdown and reset paths.", cmd_power },
    { "RD",     "[drive:]path",   "Removes an empty directory.", cmd_rd },
    { "REBOOT", "",               "Restarts the machine through ACPI.", cmd_reboot },
    { "REN",    "oldname newname", "Renames a file.", cmd_ren },
    { "RUN",    "<program>",      "Starts a user program in ring 3.", cmd_run },
    { "SCHED",  "",               "Displays scheduler statistics.", cmd_sched },
    { "SHUTDOWN", "",             "Powers the machine off through ACPI S5.", cmd_shutdown },
    { "SPAWN",  "<program|path> [args...]", "Starts a user program and returns its PID.", cmd_spawn },
    { "START",  "[task]",         "Starts a kernel task, or lists the task names.", cmd_start },
    { "TASKLIST", "",             "Displays the running tasks.", cmd_tasklist },
    { "TYPE",   "[drive:][path]name", "Displays the contents of a text file.", cmd_type },
    { "UNMOUNT", "[C:]",          "Unmounts drive C: without changing the volume.", cmd_unmount },
    { "USB",    "[rescan]",       "Lists USB devices and storage volumes.", cmd_usb },
    { "USBINFO", "<device>",      "Shows one USB device and its controller.", cmd_usbinfo },
    { "USERINFO", "",             "Shows ring 3 privilege and address space state.", cmd_userinfo },
    { "VER",    "",               "Displays the PavanOS version.", cmd_ver },
};

const size_t shell_command_count = sizeof(shell_commands) / sizeof(shell_commands[0]);

int shell_execute(struct shell_state *state, const struct shell_args *args)
{
    if (args->count == 0)
        return SHELL_CONTINUE;

    for (int i = 0; i < args->count; i++) {
        if (strcmp(args->argv[i], "|") == 0)
            return execute_pipeline(state, args);
    }

    return dispatch_command(state, args);
}
