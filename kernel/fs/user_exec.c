/*
 * Program lookup and spawning shared by the shell and SYS_SPAWN.
 *
 * Embedded images are tried first so a ring 3 program can start another
 * application without a mounted volume; anything else is resolved as a file
 * on C: with the same root-relative rules as the file system syscalls.
 */

#include <user_exec.h>

#include <kheap.h>
#include <kstring.h>
#include <path.h>
#include <syscall.h>
#include <thread.h>
#include <user.h>
#include <user_fs.h>
#include <uspace.h>
#include <vfs.h>

static int exec_error(int rc)
{
    switch (rc) {
    case USER_ENOMEM:
        return -SYS_ENOMEM;
    case USER_ENOSPC:
        return -SYS_ENOSPC;
    case USER_EBADIMAGE:
        return -SYS_ENOEXEC;
    case USER_EARGS:
        return -SYS_EINVAL;
    case USER_ENOENT:
        return -SYS_ENOENT;
    case USER_EINVAL:
        return -SYS_EINVAL;
    default:
        return -SYS_EIO;
    }
}

/* \DIR\CHILDSLEEP.PEX -> CHILDSLEEP, the name shown by TASKLIST. */
static void exec_name(const char *path, char *out, size_t capacity)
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

    if (length == 0 && capacity > 1) {
        out[0] = 'X';
        length = 1;
    }

    out[length] = '\0';
}

static int spawn_embedded(const char *program, int argc,
                          const char *const *argv, int *detail)
{
    const struct user_image *pexe = user_find(program);

    if (pexe != NULL) {
        int status = 0;
        int pid = thread_spawn_user(pexe->name, pexe, &status);

        if (pid < 0 && detail != NULL)
            *detail = status;

        return pid < 0 ? exec_error(pid) : pid;
    }

    const struct elf_image *elf = elf_find(program);

    if (elf != NULL) {
        int status = 0;
        int pid = thread_spawn_elf(elf->name, elf->data, elf->size, argc, argv,
                                   &status);

        if (pid < 0 && detail != NULL)
            *detail = status;

        return pid < 0 ? exec_error(pid) : pid;
    }

    return -SYS_ENOENT;
}

int user_exec_spawn(const char *program, int argc, const char *const *argv,
                    int *detail)
{
    if (program == NULL || program[0] == '\0')
        return -SYS_EINVAL;

    if (detail != NULL)
        *detail = 0;

    int embedded = spawn_embedded(program, argc, argv, detail);

    if (embedded != -SYS_ENOENT)
        return embedded;

    char path[USER_PATH_MAX];

    if (!path_resolve("\\", program, path, sizeof(path)))
        return -SYS_ENAMETOOLONG;

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID)
        return -SYS_ENOENT;

    if (vfs_is_dir(node))
        return -SYS_EPERM;

    uint32_t size = vfs_size(node);

    if (size == 0)
        return -SYS_ENOEXEC;

    if (size > USER_EXEC_MAX_FILE)
        return -SYS_EFBIG;

    void *buffer = kmalloc(size);

    if (buffer == NULL)
        return -SYS_ENOMEM;

    if (vfs_read(node, 0, buffer, size) != VFS_OK) {
        kfree(buffer);
        return -SYS_EIO;
    }

    char name[PROC_NAME_MAX];
    exec_name(path, name, sizeof(name));

    int status = 0;
    int pid;

    if (size >= 4 && memcmp(buffer, "\x7f" "ELF", 4) == 0) {
        pid = thread_spawn_elf(name, buffer, size, argc, argv, &status);
    } else if (size >= 4 && memcmp(buffer, "PEXE", 4) == 0) {
        struct user_image image = { name, buffer, size };

        pid = thread_spawn_user(name, &image, &status);
    } else {
        kfree(buffer);
        return -SYS_ENOEXEC;
    }

    kfree(buffer);

    if (pid < 0 && detail != NULL)
        *detail = status;

    return pid < 0 ? exec_error(pid) : pid;
}

int64_t user_exec_dispatch(struct process *caller, uint64_t program_ptr,
                           uint64_t argv_ptr, uint64_t argc_arg)
{
    if (caller == NULL || caller->space == NULL)
        return -SYS_EINVAL;

    if (argc_arg > USER_EXEC_MAX_ARGS)
        return -SYS_EINVAL;

    const struct uspace *space = (const struct uspace *)caller->space;
    char program[USER_PATH_MAX];
    int rc = user_copy_string(space, program_ptr, program, sizeof(program));

    if (rc == USER_COPY_EFAULT)
        return -SYS_EFAULT;

    if (rc == USER_COPY_ENAMETOOLONG)
        return -SYS_ENAMETOOLONG;

    int argc = (int)argc_arg;
    char args[USER_EXEC_MAX_ARGS][USER_PATH_MAX];
    const char *argv[USER_EXEC_MAX_ARGS];

    if (argc > 0) {
        if (argv_ptr == 0 ||
            !uspace_user_range(space, argv_ptr, (uint64_t)argc * 8u, false))
            return -SYS_EFAULT;

        for (int i = 0; i < argc; i++) {
            uint64_t pointer =
                *(const uint64_t *)(uintptr_t)(argv_ptr + (uint64_t)i * 8u);

            rc = user_copy_string(space, pointer, args[i], sizeof(args[i]));

            if (rc == USER_COPY_EFAULT)
                return -SYS_EFAULT;

            if (rc == USER_COPY_ENAMETOOLONG)
                return -SYS_ENAMETOOLONG;

            argv[i] = args[i];
        }
    }

    int detail = 0;
    return user_exec_spawn(program, argc, argv, &detail);
}
