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
                          const char *const *argv, const struct fd_seed *seeds,
                          int seed_count, int stdin_fd, int stdout_fd,
                          int *detail)
{
    const struct user_image *pexe = user_find(program);

    if (pexe != NULL) {
        int status = 0;
        int pid = thread_spawn_user_seeded(pexe->name, pexe, seeds, seed_count,
                                           stdin_fd, stdout_fd, &status);

        if (pid < 0 && detail != NULL)
            *detail = status;

        return pid < 0 ? exec_error(pid) : pid;
    }

    const struct elf_image *elf = elf_find(program);

    if (elf != NULL) {
        int status = 0;
        int pid = thread_spawn_elf_seeded(elf->name, elf->data, elf->size,
                                          argc, argv, seeds, seed_count,
                                          stdin_fd, stdout_fd, &status);

        if (pid < 0 && detail != NULL)
            *detail = status;

        return pid < 0 ? exec_error(pid) : pid;
    }

    return -SYS_ENOENT;
}

int user_exec_spawn_seeded(const char *program, int argc,
                           const char *const *argv,
                           const struct fd_seed *seeds, int seed_count,
                           int stdin_fd, int stdout_fd, int *detail)
{
    if (program == NULL || program[0] == '\0')
        return -SYS_EINVAL;

    if (detail != NULL)
        *detail = 0;

    int embedded = spawn_embedded(program, argc, argv, seeds, seed_count,
                                  stdin_fd, stdout_fd, detail);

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
        pid = thread_spawn_elf_seeded(name, buffer, size, argc, argv, seeds,
                                      seed_count, stdin_fd, stdout_fd,
                                      &status);
    } else if (size >= 4 && memcmp(buffer, "PEXE", 4) == 0) {
        struct user_image image = { name, buffer, size };

        pid = thread_spawn_user_seeded(name, &image, seeds, seed_count,
                                       stdin_fd, stdout_fd, &status);
    } else {
        kfree(buffer);
        return -SYS_ENOEXEC;
    }

    kfree(buffer);

    if (pid < 0 && detail != NULL)
        *detail = status;

    return pid < 0 ? exec_error(pid) : pid;
}

int user_exec_spawn(const char *program, int argc, const char *const *argv,
                    int *detail)
{
    return user_exec_spawn_seeded(program, argc, argv, NULL, 0, -1, -1,
                                  detail);
}

static int64_t copy_args(const struct uspace *space, uint64_t argv_ptr,
                         int argc, char args[][USER_PATH_MAX],
                         const char *argv[USER_EXEC_MAX_ARGS])
{
    if (argc <= 0)
        return 0;

    if (argv_ptr == 0 ||
        !uspace_user_range(space, argv_ptr, (uint64_t)argc * 8u, false))
        return -SYS_EFAULT;

    for (int i = 0; i < argc; i++) {
        uint64_t pointer =
            *(const uint64_t *)(uintptr_t)(argv_ptr + (uint64_t)i * 8u);
        int rc = user_copy_string(space, pointer, args[i], USER_PATH_MAX);

        if (rc == USER_COPY_EFAULT)
            return -SYS_EFAULT;

        if (rc == USER_COPY_ENAMETOOLONG)
            return -SYS_ENAMETOOLONG;

        argv[i] = args[i];
    }

    return 0;
}

static int64_t dispatch_common(struct process *caller, uint64_t program_ptr,
                               uint64_t argv_ptr, uint64_t argc_arg,
                               const struct fd_seed *seeds, int seed_count,
                               int stdin_fd, int stdout_fd)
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

    rc = (int)copy_args(space, argv_ptr, argc, args, argv);

    if (rc != 0)
        return rc;

    int detail = 0;
    return user_exec_spawn_seeded(program, argc, argv, seeds, seed_count,
                                  stdin_fd, stdout_fd, &detail);
}

int64_t user_exec_dispatch(struct process *caller, uint64_t program_ptr,
                           uint64_t argv_ptr, uint64_t argc_arg)
{
    return dispatch_common(caller, program_ptr, argv_ptr, argc_arg, NULL, 0,
                           -1, -1);
}

int64_t user_exec_dispatch_fds(struct process *caller, uint64_t program_ptr,
                               uint64_t argv_ptr, uint64_t argc_arg,
                               uint64_t fds_ptr)
{
    if (caller == NULL || caller->space == NULL)
        return -SYS_EINVAL;

    const struct uspace *space = (const struct uspace *)caller->space;
    struct user_spawn_fds request;

    if (fds_ptr == 0 ||
        !uspace_user_range(space, fds_ptr, sizeof(request), false))
        return -SYS_EFAULT;

    memcpy(&request, (const void *)(uintptr_t)fds_ptr, sizeof(request));

    if (request.count > USER_SPAWN_FD_MAX)
        return -SYS_EINVAL;

    if ((request.stdin_fd < -1 || request.stdin_fd >= FD_MAX) ||
        (request.stdout_fd < -1 || request.stdout_fd >= FD_MAX))
        return -SYS_EINVAL;

    struct fd_seed seeds[USER_SPAWN_FD_MAX];

    for (uint32_t i = 0; i < request.count; i++) {
        int fd = request.fds[i];

        if (fd < 0 || fd >= FD_MAX)
            return -SYS_EBADF;

        struct fd_entry *entry = fd_get(&caller->fds, fd);

        if (entry == NULL)
            return -SYS_EBADF;

        seeds[i].fd = fd;
        seeds[i].entry = *entry;
    }

    /* A redirected standard descriptor must be inherited by this spawn and
     * must be the right pipe endpoint; otherwise the child would start with a
     * descriptor number it cannot use. */
    if (request.stdin_fd >= 0) {
        const struct fd_entry *entry = NULL;

        for (uint32_t i = 0; i < request.count; i++) {
            if (seeds[i].fd == request.stdin_fd)
                entry = &seeds[i].entry;
        }

        if (entry == NULL || entry->kind != FD_KIND_PIPE ||
            (entry->access & FD_ACCESS_READ) == 0)
            return -SYS_EINVAL;
    }

    if (request.stdout_fd >= 0) {
        const struct fd_entry *entry = NULL;

        for (uint32_t i = 0; i < request.count; i++) {
            if (seeds[i].fd == request.stdout_fd)
                entry = &seeds[i].entry;
        }

        if (entry == NULL || entry->kind != FD_KIND_PIPE ||
            (entry->access & FD_ACCESS_WRITE) == 0)
            return -SYS_EINVAL;
    }

    return dispatch_common(caller, program_ptr, argv_ptr, argc_arg, seeds,
                           (int)request.count, request.stdin_fd,
                           request.stdout_fd);
}
