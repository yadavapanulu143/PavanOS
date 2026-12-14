#ifndef PAVANOS_USER_FS_H
#define PAVANOS_USER_FS_H

#include <proc.h>
#include <stddef.h>
#include <stdint.h>

struct uspace;

/*
 * Ring 3 file system access.
 *
 * Every request is mediated: the path is copied out of user memory, resolved
 * against the VFS, and the result is copied back only after the destination
 * range was validated. The per-process descriptor table lives in the PCB, so
 * one process can never name another process's handle.
 */

/* Result of copying a NUL-terminated string out of user memory. */
enum {
    USER_COPY_OK = 0,
    USER_COPY_EFAULT = 1,
    USER_COPY_ENAMETOOLONG = 2,
};

/* Copy a user string one byte at a time, validating every address. */
int user_copy_string(const struct uspace *space, uint64_t uptr, char *out,
                     size_t cap);

/* Install the VFS guard and the handle-invalidation hooks. */
void user_fs_init(void);

/* Execute one file system system call; returns the value for frame->rax. */
int64_t user_fs_dispatch(struct process *process, uint64_t number, uint64_t arg0,
                         uint64_t arg1, uint64_t arg2);

/* Close every handle of a process that is being reaped. */
void user_fs_release(struct process *process);

/* Close handles to a node that was removed, in every live process. */
void user_fs_invalidate_node(vfs_node_t node);

/* Close every handle in every live process (FORMAT, MOUNT). */
void user_fs_release_all(void);

#endif
