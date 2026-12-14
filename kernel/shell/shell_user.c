/* User mode commands: RUN and USERINFO. */

#include <console.h>
#include <elf.h>
#include <fdtable.h>
#include <gdt.h>
#include <kheap.h>
#include <kstring.h>
#include <path.h>
#include <shell_cmds.h>
#include <stdint.h>
#include <syscall.h>
#include <thread.h>
#include <user.h>
#include <user_exec.h>
#include <user_image.h>
#include <uspace.h>
#include <vfs.h>

#define EXEC_MAX_FILE 65536u

static void print_padded(const char *text, size_t width)
{
    size_t length = strlen(text);

    console_puts(text);

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void print_uint_padded(uint64_t value, size_t width)
{
    char digits[21];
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

static void print_hex64(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    char buffer[17];

    for (int i = 15; i >= 0; i--) {
        buffer[i] = digits[value & 0xFull];
        value >>= 4;
    }

    buffer[16] = '\0';
    console_puts("0x");
    console_puts(buffer);
}

static void list_programs(void)
{
    kprintf("User programs:\n");

    for (unsigned int i = 0; i < user_image_total(); i++) {
        const struct user_image *image = user_image_at(i);

        kprintf("  ");
        print_padded(image->name, 10);
        kprintf("%u bytes (PEXE)\n", image->size);
    }

    for (unsigned int i = 0; i < elf_image_total(); i++) {
        const struct elf_image *image = elf_image_at(i);

        kprintf("  ");
        print_padded(image->name, 10);
        kprintf("%u bytes (ELF64)\n", image->size);
    }

    kprintf("Usage: RUN <program>\n");
}

static int run_elf(const struct elf_image *image, const struct shell_args *args)
{
    const char *argv[16];
    int argc = 1;

    argv[0] = image->name;

    for (int i = 2; i < args->count && argc < 16; i++)
        argv[argc++] = args->argv[i];

    int elf_status = ELF_OK;
    int pid = thread_spawn_elf(image->name, image->data, image->size, argc,
                               argv, &elf_status);

    if (pid < 0) {
        if (pid == USER_EBADIMAGE)
            kprintf("%s: %s\n", image->name, elf_status_string(elf_status));
        else
            kprintf("%s\n", user_status_string(pid));

        return SHELL_CONTINUE;
    }

    kprintf("Started %s with PID %d in ring 3.\n", image->name, pid);
    return SHELL_CONTINUE;
}

int cmd_run(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (!thread_active() || !user_ready()) {
        kprintf("User mode is not available.\n");
        return SHELL_CONTINUE;
    }

    if (args->count < 2) {
        list_programs();
        return SHELL_CONTINUE;
    }

    const struct user_image *image = user_find(args->argv[1]);

    if (image != NULL) {
        int image_status = 0;
        int pid = thread_spawn_user(image->name, image, &image_status);

        if (pid < 0) {
            if (pid == USER_EBADIMAGE)
                kprintf("%s: %s\n", image->name,
                        user_image_status_string(image_status));
            else
                kprintf("%s\n", user_status_string(pid));

            return SHELL_CONTINUE;
        }

        kprintf("Started %s with PID %d in ring 3.\n", image->name, pid);
        return SHELL_CONTINUE;
    }

    const struct elf_image *elf = elf_find(args->argv[1]);

    if (elf != NULL)
        return run_elf(elf, args);

    kprintf("'%s' is not a known user program.\n", args->argv[1]);
    list_programs();
    return SHELL_CONTINUE;
}

static void program_name(const char *path, char *out, size_t capacity)
{
    const char *start = path;

    for (const char *p = path; *p != '\0'; p++) {
        if (*p == '\\' || *p == '/')
            start = p + 1;
    }

    size_t length = 0;

    while (start[length] != '\0' && start[length] != '.' &&
           length + 1 < capacity) {
        char c = start[length];
        out[length] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        length++;
    }

    if (length == 0) {
        const char *fallback = "ELF";
        length = 0;

        while (fallback[length] != '\0' && length + 1 < capacity) {
            out[length] = fallback[length];
            length++;
        }
    }

    out[length] = '\0';
}

int cmd_exec(struct shell_state *state, const struct shell_args *args)
{
    if (!thread_active() || !user_ready()) {
        kprintf("User mode is not available.\n");
        return SHELL_CONTINUE;
    }

    if (args->count < 2) {
        kprintf("Usage: EXEC <path> [args...]\n");
        return SHELL_CONTINUE;
    }

    char cwd[SHELL_PATH_MAX];
    char path[SHELL_PATH_MAX];

    if (!vfs_path_of(state->cwd, cwd, sizeof(cwd)) ||
        !path_resolve(cwd, args->argv[1], path, sizeof(path))) {
        kprintf("%s\n", vfs_strerror(VFS_EINVAL));
        return SHELL_CONTINUE;
    }

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID) {
        kprintf("The system cannot find the file specified.\n");
        return SHELL_CONTINUE;
    }

    if (vfs_is_dir(node)) {
        kprintf("Access is denied.\n");
        return SHELL_CONTINUE;
    }

    uint32_t size = vfs_size(node);

    if (size == 0) {
        kprintf("The file is empty.\n");
        return SHELL_CONTINUE;
    }

    if (size > EXEC_MAX_FILE) {
        kprintf("The file is too large to execute.\n");
        return SHELL_CONTINUE;
    }

    void *buffer = kmalloc(size);

    if (buffer == NULL) {
        kprintf("Not enough memory to load the executable.\n");
        return SHELL_CONTINUE;
    }

    if (vfs_read(node, 0, buffer, size) != VFS_OK) {
        kprintf("%s\n", vfs_strerror(vfs_last_error()));
        kfree(buffer);
        return SHELL_CONTINUE;
    }

    char name[PROC_NAME_MAX];
    program_name(path, name, sizeof(name));

    const char *argv[16];
    int argc = 1;

    argv[0] = args->argv[1];

    for (int i = 2; i < args->count && argc < 16; i++)
        argv[argc++] = args->argv[i];

    int status = 0;
    int pid;
    bool is_elf;

    if (size >= 4 && memcmp(buffer, "\x7f" "ELF", 4) == 0) {
        is_elf = true;
        pid = thread_spawn_elf(name, buffer, size, argc, argv, &status);
    } else if (size >= 4 && memcmp(buffer, "PEXE", 4) == 0) {
        struct user_image image = { name, buffer, size };

        is_elf = false;
        pid = thread_spawn_user(name, &image, &status);
    } else {
        kprintf("'%s' is not a PEXE or ELF executable.\n", args->argv[1]);
        kfree(buffer);
        return SHELL_CONTINUE;
    }

    kfree(buffer);

    if (pid < 0) {
        if (pid == USER_EBADIMAGE)
            kprintf("%s: %s\n", name,
                    is_elf ? elf_status_string(status)
                           : user_image_status_string(status));
        else
            kprintf("%s\n", user_status_string(pid));

        return SHELL_CONTINUE;
    }

    kprintf("Started %s with PID %d in ring 3.\n", name, pid);
    return SHELL_CONTINUE;
}

static const char *spawn_error(int code)
{
    switch (-code) {
    case SYS_ENOENT:
        return "the system cannot find the file specified";
    case SYS_ENOEXEC:
        return "the file is not a PEXE or ELF executable";
    case SYS_EPERM:
        return "access is denied";
    case SYS_ENOMEM:
        return "not enough memory";
    case SYS_ENOSPC:
        return "the process table is full";
    case SYS_EFBIG:
        return "the file is too large to execute";
    case SYS_EINVAL:
        return "invalid argument";
    case SYS_EFAULT:
        return "bad user pointer";
    case SYS_EIO:
        return "I/O error";
    default:
        return "cannot start the program";
    }
}

int cmd_spawn(struct shell_state *state, const struct shell_args *args)
{
    if (!thread_active() || !user_ready()) {
        kprintf("User mode is not available.\n");
        return SHELL_CONTINUE;
    }

    if (args->count < 2) {
        kprintf("Usage: SPAWN <program|path> [args...]\n");
        return SHELL_CONTINUE;
    }

    const char *program = args->argv[1];
    char cwd[SHELL_PATH_MAX];
    char path[SHELL_PATH_MAX];

    if (user_find(program) == NULL && elf_find(program) == NULL) {
        if (!vfs_path_of(state->cwd, cwd, sizeof(cwd)) ||
            !path_resolve(cwd, program, path, sizeof(path))) {
            kprintf("%s\n", vfs_strerror(VFS_EINVAL));
            return SHELL_CONTINUE;
        }

        program = path;
    }

    const char *argv[USER_EXEC_MAX_ARGS];
    int argc = 0;

    for (int i = 1; i < args->count && argc < USER_EXEC_MAX_ARGS; i++)
        argv[argc++] = args->argv[i];

    char name[PROC_NAME_MAX];
    program_name(program, name, sizeof(name));

    int detail = 0;
    int pid = user_exec_spawn(program, argc, argv, &detail);

    if (pid < 0) {
        kprintf("'%s': %s.\n", args->argv[1], spawn_error(pid));
        return SHELL_CONTINUE;
    }

    kprintf("Started %s with PID %d in ring 3.\n", name, pid);
    return SHELL_CONTINUE;
}

int cmd_userinfo(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    if (!thread_active()) {
        kprintf("The scheduler is not running.\n");
        return SHELL_CONTINUE;
    }

    const struct proc_table *table = thread_table();
    const struct process *current = thread_current();

    kprintf("Privilege: ring 0 kernel, ring 3 user via int 0x80\n");
    kprintf("Selectors: kernel CS 0x%x DS 0x%x, user CS 0x%x DS 0x%x\n",
            (unsigned)GDT_KERNEL_CS, (unsigned)GDT_KERNEL_DS,
            (unsigned)GDT_USER_CS_SEL, (unsigned)GDT_USER_DS_SEL);

    kprintf("TSS selector 0x%x, RSP0 ", (unsigned)(GDT_TSS | 0u));
    print_hex64(tss_get_rsp0());
    kprintf(" (0 while the CPU runs in ring 0)\n");

    if (current != NULL) {
        kprintf("Current task: PID %u %s (%s)\n", (unsigned)current->pid,
                current->name,
                (current->flags & PROC_FLAG_USER) != 0 ? "ring 3" : "ring 0");
    }

    kprintf("User layout: code ");
    print_hex64(USPACE_BASE);
    kprintf(", data ");
    print_hex64(USPACE_DATA_ADDR);
    kprintf(", stack ");
    print_hex64(USPACE_STACK_TOP);
    kprintf("\n");

    uint32_t users = 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        const struct process *p = &table->slots[i];

        if (p->state == PROC_FREE || (p->flags & PROC_FLAG_USER) == 0)
            continue;

        if (users == 0)
            kprintf("PID  Name      State      CR3               Entry             "
                    " Pages FDs Heap\n");

        print_uint_padded(p->pid, 3);
        kprintf("  ");
        print_padded(p->name, 10);
        print_padded(proc_state_name(p->state), 11);
        print_hex64(p->pml4_phys);
        kprintf(" ");
        print_hex64(p->user_entry);
        kprintf(" ");
        print_uint_padded(p->user_pages, 6);
        kprintf(" ");
        print_uint_padded(fd_table_used(&p->fds), 3);
        kprintf(" ");
        print_uint_padded(p->heap_pages, 4);
        kprintf("\n");
        users++;
    }

    if (users == 0)
        kprintf("No user processes.\n");

    return SHELL_CONTINUE;
}
