/*
 * Ring 3 file system system calls.
 *
 * User buffers are never trusted: a path is copied one byte at a time after
 * uspace_user_range() accepted each address, and a data buffer is accepted as
 * a whole range before the kernel reads or writes it. Paths are normalised
 * with the same resolver the shell uses, relative to the root of C:.
 */

#include <user_fs.h>

#include <fdtable.h>
#include <ipc.h>
#include <kstring.h>
#include <path.h>
#include <sched.h>
#include <syscall.h>
#include <thread.h>
#include <uptr.h>
#include <uspace.h>
#include <vfs.h>

int user_copy_string(const struct uspace *space, uint64_t uptr, char *out,
                     size_t cap)
{
    if (space == NULL || cap == 0 || uptr == 0 || !uptr_range_ok(uptr, 1))
        return USER_COPY_EFAULT;

    for (size_t i = 0; i < cap; i++) {
        uint64_t address = uptr + i;

        if (!uspace_user_range(space, address, 1, false))
            return USER_COPY_EFAULT;

        char c = *(const char *)(uintptr_t)address;

        if (c == '\0') {
            out[i] = '\0';
            return USER_COPY_OK;
        }

        out[i] = c;
    }

    return USER_COPY_ENAMETOOLONG;
}

static int64_t user_path(const struct uspace *space, uint64_t uptr, char *out)
{
    char raw[USER_PATH_MAX];
    int rc = user_copy_string(space, uptr, raw, sizeof(raw));

    if (rc == USER_COPY_EFAULT)
        return -SYS_EFAULT;

    if (rc == USER_COPY_ENAMETOOLONG)
        return -SYS_ENAMETOOLONG;

    if (!path_resolve("\\", raw, out, USER_PATH_MAX))
        return -SYS_ENAMETOOLONG;

    return 0;
}

/* Split "\A\B" into "\A" and "B"; the root itself has no parent. */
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
        memcpy(parent, path, parent_length);
        parent[parent_length] = '\0';
    }

    memcpy(name, path + split, name_length);
    name[name_length] = '\0';
    return true;
}

static int64_t vfs_error(int rc)
{
    switch (rc) {
    case VFS_OK:            return 0;
    case VFS_ENOENT:        return -SYS_ENOENT;
    case VFS_EEXIST:        return -SYS_EEXIST;
    case VFS_ENOSPC:        return -SYS_ENOSPC;
    case VFS_ENOTDIR:       return -SYS_ENOTDIR;
    case VFS_EISDIR:        return -SYS_EISDIR;
    case VFS_ENOTEMPTY:     return -SYS_ENOTEMPTY;
    case VFS_EIO:           return -SYS_EIO;
    case VFS_EINVAL:        return -SYS_EINVAL;
    case VFS_ENAMETOOLONG:  return -SYS_ENAMETOOLONG;
    case VFS_EFBIG:         return -SYS_EFBIG;
    case VFS_ENOTSUP:       return -SYS_ENOTSUP;
    case VFS_ENOTFORMATTED: return -SYS_ENODEV;
    case VFS_EPERM:         return -SYS_EROFS;
    default:                return -SYS_EIO;
    }
}

static uint8_t access_from_flags(uint64_t flags)
{
    switch (flags & 3u) {
    case USER_O_RDONLY:
        return FD_ACCESS_READ;
    case USER_O_WRONLY:
        return FD_ACCESS_WRITE;
    default:
        return FD_ACCESS_READ | FD_ACCESS_WRITE;
    }
}

static int64_t fs_open(struct process *process, uint64_t upath, uint64_t flags)
{
    struct uspace *space = process->space;
    char path[USER_PATH_MAX];
    int64_t rc = user_path(space, upath, path);

    if (rc != 0)
        return rc;

    if ((flags & ~(uint64_t)(USER_O_WRONLY | USER_O_RDWR | USER_O_APPEND)) != 0 ||
        (flags & 3u) > USER_O_RDWR)
        return -SYS_EINVAL;

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID)
        return -SYS_ENOENT;

    if (vfs_is_dir(node))
        return -SYS_EISDIR;

    uint8_t flags8 = (flags & USER_O_APPEND) != 0 ? FD_FLAG_APPEND : 0;
    int fd = fd_alloc(&process->fds, node, FD_KIND_FILE,
                      access_from_flags(flags), flags8);

    if (fd < 0)
        return fd == FD_ENOSPC ? -SYS_EMFILE : -SYS_EINVAL;

    if (flags8 != 0)
        fd_get(&process->fds, fd)->offset = vfs_size(node);

    return fd;
}

static int64_t fs_create(struct process *process, uint64_t upath)
{
    struct uspace *space = process->space;
    char path[USER_PATH_MAX];
    int64_t rc = user_path(space, upath, path);

    if (rc != 0)
        return rc;

    char parent_path[USER_PATH_MAX];
    char name[USER_NAME_MAX];

    if (!split_path(path, parent_path, sizeof(parent_path), name, sizeof(name)))
        return -SYS_EINVAL;

    vfs_node_t parent = vfs_walk(vfs_root(), parent_path);

    if (parent == VFS_INVALID)
        return -SYS_ENOENT;

    if (!vfs_is_dir(parent))
        return -SYS_ENOTDIR;

    vfs_node_t node = vfs_create_file(parent, name, 0);

    if (node == VFS_INVALID)
        return vfs_error(vfs_last_error());

    int fd = fd_alloc(&process->fds, node, FD_KIND_FILE,
                      FD_ACCESS_READ | FD_ACCESS_WRITE, 0);

    if (fd < 0) {
        (void)vfs_remove(node);
        return fd == FD_ENOSPC ? -SYS_EMFILE : -SYS_EINVAL;
    }

    return fd;
}

static int user_fd(uint64_t ufd)
{
    return ufd < FD_MAX ? (int)ufd : -1;
}

static void ipc_release_entry(const struct fd_entry *entry)
{
    if (entry == NULL)
        return;

    sched_preempt_disable();

    if (entry->kind == FD_KIND_PIPE) {
        struct wait_queue *readers = ipc_pipe_read_queue(entry->object);
        struct wait_queue *writers = ipc_pipe_write_queue(entry->object);

        /* Wake before the last reference can free the object.  A blocked
         * process must be off the wait queue before the queue memory is
         * cleared, including when FORMAT/MOUNT closes a live process's
         * descriptors. */
        if (readers != NULL)
            (void)thread_wake_queue_all(readers);

        if (writers != NULL)
            (void)thread_wake_queue_all(writers);

        if ((entry->access & FD_ACCESS_READ) != 0)
            (void)ipc_pipe_release(entry->object, false);

        if ((entry->access & FD_ACCESS_WRITE) != 0)
            (void)ipc_pipe_release(entry->object, true);
    } else if (entry->kind == FD_KIND_MQ) {
        struct wait_queue *senders = ipc_queue_send_queue(entry->object);
        struct wait_queue *receivers = ipc_queue_receive_queue(entry->object);

        if (senders != NULL)
            (void)thread_wake_queue_all(senders);

        if (receivers != NULL)
            (void)thread_wake_queue_all(receivers);

        ipc_queue_release(entry->object);
    }

    sched_preempt_enable();
}

int user_fs_close_fd(struct process *process, int fd)
{
    struct fd_entry *entry = fd_get(&process->fds, fd);

    if (entry == NULL)
        return FD_EBADF;

    ipc_release_entry(entry);
    return fd_close(&process->fds, fd);
}

int user_fs_dup(struct process *process, int oldfd, int newfd)
{
    struct fd_entry *entry = fd_get(&process->fds, oldfd);

    if (entry == NULL)
        return FD_EBADF;

    if (newfd < 0) {
        for (newfd = 0; newfd < FD_MAX; newfd++) {
            if (!process->fds.entries[newfd].used)
                break;
        }

        if (newfd >= FD_MAX)
            return FD_ENOSPC;
    } else if (newfd >= FD_MAX) {
        return FD_EINVAL;
    }

    if (newfd == oldfd)
        return newfd;

    if (process->fds.entries[newfd].used &&
        user_fs_close_fd(process, newfd) != FD_OK)
        return FD_EINVAL;

    struct fd_entry copy = *entry;

    if (fd_install_copy(&process->fds, newfd, &copy) != FD_OK)
        return FD_EINVAL;

    ipc_fd_retain(&copy);
    return newfd;
}

static int64_t fs_close(struct process *process, uint64_t ufd)
{
    if (user_fs_close_fd(process, user_fd(ufd)) != FD_OK)
        return -SYS_EBADF;

    return 0;
}

static int64_t fs_fread(struct process *process, uint64_t ufd, uint64_t ubuffer,
                        uint64_t length)
{
    struct fd_entry *entry = fd_get(&process->fds, user_fd(ufd));

    if (entry == NULL || entry->kind != FD_KIND_FILE ||
        (entry->access & FD_ACCESS_READ) == 0)
        return -SYS_EBADF;

    if (length > SYS_FILE_IO_MAX)
        return -SYS_EINVAL;

    if (!uspace_user_range(process->space, ubuffer, length, true))
        return -SYS_EFAULT;

    if (length == 0)
        return 0;

    uint32_t size = vfs_size(entry->node);

    if (entry->offset >= size)
        return 0;

    uint32_t chunk = size - entry->offset;

    if (chunk > length)
        chunk = (uint32_t)length;

    int rc = vfs_read(entry->node, entry->offset, (void *)(uintptr_t)ubuffer,
                      chunk);

    if (rc != VFS_OK)
        return vfs_error(rc);

    entry->offset += chunk;
    return (int64_t)chunk;
}

static int64_t fs_fwrite(struct process *process, uint64_t ufd, uint64_t ubuffer,
                         uint64_t length)
{
    struct fd_entry *entry = fd_get(&process->fds, user_fd(ufd));

    if (entry == NULL || entry->kind != FD_KIND_FILE ||
        (entry->access & FD_ACCESS_WRITE) == 0)
        return -SYS_EBADF;

    if (length > SYS_FILE_IO_MAX)
        return -SYS_EINVAL;

    if (!uspace_user_range(process->space, ubuffer, length, false))
        return -SYS_EFAULT;

    if (length == 0)
        return 0;

    uint32_t offset = entry->offset;

    if ((entry->flags & FD_FLAG_APPEND) != 0)
        offset = vfs_size(entry->node);

    int rc = vfs_write(entry->node, offset, (const void *)(uintptr_t)ubuffer,
                       (uint32_t)length);

    if (rc != VFS_OK)
        return vfs_error(rc);

    entry->offset = offset + (uint32_t)length;
    return (int64_t)length;
}

static int64_t fs_delete(struct process *process, uint64_t upath)
{
    char path[USER_PATH_MAX];
    int64_t rc = user_path(process->space, upath, path);

    if (rc != 0)
        return rc;

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID)
        return -SYS_ENOENT;

    if (vfs_is_dir(node))
        return -SYS_EISDIR;

    rc = vfs_error(vfs_remove(node));
    return rc;
}

static int64_t fs_rmdir(struct process *process, uint64_t upath)
{
    char path[USER_PATH_MAX];
    int64_t rc = user_path(process->space, upath, path);

    if (rc != 0)
        return rc;

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID)
        return -SYS_ENOENT;

    if (!vfs_is_dir(node))
        return -SYS_ENOTDIR;

    if (node == vfs_root())
        return -SYS_EINVAL;

    rc = vfs_error(vfs_rmdir(node));
    return rc;
}

static int64_t fs_stat(struct process *process, uint64_t upath, uint64_t ubuffer)
{
    char path[USER_PATH_MAX];
    int64_t rc = user_path(process->space, upath, path);

    if (rc != 0)
        return rc;

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID)
        return -SYS_ENOENT;

    if (!uspace_user_range(process->space, ubuffer, sizeof(struct user_stat),
                           true))
        return -SYS_EFAULT;

    struct user_stat status;

    memset(&status, 0, sizeof(status));
    status.size = vfs_size(node);
    status.type = vfs_is_dir(node) ? USER_TYPE_DIR : USER_TYPE_FILE;

    memcpy((void *)(uintptr_t)ubuffer, &status, sizeof(status));
    return 0;
}

static int64_t fs_mkdir(struct process *process, uint64_t upath)
{
    char path[USER_PATH_MAX];
    int64_t rc = user_path(process->space, upath, path);

    if (rc != 0)
        return rc;

    char parent_path[USER_PATH_MAX];
    char name[USER_NAME_MAX];

    if (!split_path(path, parent_path, sizeof(parent_path), name, sizeof(name)))
        return -SYS_EINVAL;

    vfs_node_t parent = vfs_walk(vfs_root(), parent_path);

    if (parent == VFS_INVALID)
        return -SYS_ENOENT;

    if (!vfs_is_dir(parent))
        return -SYS_ENOTDIR;

    if (vfs_mkdir(parent, name) == VFS_INVALID)
        return vfs_error(vfs_last_error());

    return 0;
}

static int64_t fs_opendir(struct process *process, uint64_t upath)
{
    char path[USER_PATH_MAX];
    int64_t rc = user_path(process->space, upath, path);

    if (rc != 0)
        return rc;

    vfs_node_t node = vfs_walk(vfs_root(), path);

    if (node == VFS_INVALID)
        return -SYS_ENOENT;

    if (!vfs_is_dir(node))
        return -SYS_ENOTDIR;

    int fd = fd_alloc(&process->fds, node, FD_KIND_DIR, FD_ACCESS_READ, 0);

    if (fd < 0)
        return fd == FD_ENOSPC ? -SYS_EMFILE : -SYS_EINVAL;

    fd_get(&process->fds, fd)->cursor = vfs_first_child(node);
    return fd;
}

static int64_t fs_readdir(struct process *process, uint64_t ufd,
                          uint64_t ubuffer)
{
    struct fd_entry *entry = fd_get(&process->fds, user_fd(ufd));

    if (entry == NULL || entry->kind != FD_KIND_DIR)
        return -SYS_EBADF;

    if (!uspace_user_range(process->space, ubuffer,
                           sizeof(struct user_dirent), true))
        return -SYS_EFAULT;

    if (entry->cursor == VFS_INVALID)
        return 0;

    vfs_node_t child = (vfs_node_t)entry->cursor;
    struct user_dirent item;

    memset(&item, 0, sizeof(item));

    const char *name = vfs_name(child);
    size_t used = 0;

    while (used + 1 < USER_NAME_MAX && name[used] != '\0') {
        item.name[used] = name[used];
        used++;
    }

    item.name[used] = '\0';
    item.size = vfs_size(child);
    item.type = vfs_is_dir(child) ? USER_TYPE_DIR : USER_TYPE_FILE;
    entry->cursor = vfs_next_sibling(child);

    memcpy((void *)(uintptr_t)ubuffer, &item, sizeof(item));
    return 1;
}

static int64_t fs_closedir(struct process *process, uint64_t ufd)
{
    struct fd_entry *entry = fd_get(&process->fds, user_fd(ufd));

    if (entry == NULL || entry->kind != FD_KIND_DIR)
        return -SYS_EBADF;

    return fd_close(&process->fds, user_fd(ufd)) == FD_OK ? 0 : -SYS_EBADF;
}

static void release_all_fds(struct process *process)
{
    for (int fd = 0; fd < FD_MAX; fd++) {
        struct fd_entry *entry = fd_get(&process->fds, fd);

        if (entry != NULL)
            ipc_release_entry(entry);
    }

    fd_close_all(&process->fds);
}

void user_fs_release(struct process *process)
{
    if (process != NULL)
        release_all_fds(process);
}

void user_fs_invalidate_node(vfs_node_t node)
{
    struct proc_table *table = thread_table();

    if (table == NULL)
        return;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *process = &table->slots[i];

        if (process->state == PROC_FREE ||
            (process->flags & PROC_FLAG_USER) == 0)
            continue;

        for (int fd = 0; fd < FD_MAX; fd++) {
            struct fd_entry *entry = &process->fds.entries[fd];

            if (entry->used &&
                (entry->kind == FD_KIND_FILE || entry->kind == FD_KIND_DIR) &&
                entry->node == node)
                entry->used = false;
        }
    }
}

int user_fs_open_count(void)
{
    struct proc_table *table = thread_table();
    int count = 0;

    if (table == NULL)
        return 0;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *process = &table->slots[i];

        if (process->state == PROC_FREE ||
            (process->flags & PROC_FLAG_USER) == 0)
            continue;

        for (int fd = 0; fd < FD_MAX; fd++) {
            const struct fd_entry *entry = &process->fds.entries[fd];

            if (entry->used &&
                (entry->kind == FD_KIND_FILE || entry->kind == FD_KIND_DIR))
                count++;
        }
    }

    return count;
}

void user_fs_release_all(void)
{
    struct proc_table *table = thread_table();

    if (table == NULL)
        return;

    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct process *process = &table->slots[i];

        if (process->state != PROC_FREE &&
            (process->flags & PROC_FLAG_USER) != 0)
            release_all_fds(process);
    }
}

void user_fs_init(void)
{
    vfs_set_guard(sched_preempt_disable, sched_preempt_enable);
    vfs_set_remove_hook(user_fs_invalidate_node);
    vfs_set_backend_hook(user_fs_release_all);
}

static int64_t user_fs_call(struct process *process, uint64_t number,
                            uint64_t arg0, uint64_t arg1, uint64_t arg2)
{
    switch (number) {
    case SYS_OPEN:
        return fs_open(process, arg0, arg1);
    case SYS_CLOSE:
        return fs_close(process, arg0);
    case SYS_FREAD:
        return fs_fread(process, arg0, arg1, arg2);
    case SYS_FWRITE:
        return fs_fwrite(process, arg0, arg1, arg2);
    case SYS_CREATE:
        return fs_create(process, arg0);
    case SYS_DELETE:
        return fs_delete(process, arg0);
    case SYS_STAT:
        return fs_stat(process, arg0, arg1);
    case SYS_MKDIR:
        return fs_mkdir(process, arg0);
    case SYS_OPENDIR:
        return fs_opendir(process, arg0);
    case SYS_READDIR:
        return fs_readdir(process, arg0, arg1);
    case SYS_CLOSEDIR:
        return fs_closedir(process, arg0);
    case SYS_RMDIR:
        return fs_rmdir(process, arg0);
    case SYS_READ_FILE:
        return -SYS_ENOSYS;
    default:
        return -SYS_ENOSYS;
    }
}

int64_t user_fs_dispatch(struct process *process, uint64_t number, uint64_t arg0,
                         uint64_t arg1, uint64_t arg2)
{
    if (process == NULL || (process->flags & PROC_FLAG_USER) == 0)
        return -SYS_EPERM;

    /* One guard around the whole operation keeps a path lookup and the
     * descriptor allocation that follows it atomic against a concurrent
     * remove or FORMAT. Nested vfs_* guards only bump the depth. */
    vfs_guard_enter();
    int64_t rc = user_fs_call(process, number, arg0, arg1, arg2);
    vfs_guard_leave();

    return rc;
}
