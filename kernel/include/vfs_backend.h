#ifndef PAVANOS_VFS_BACKEND_H
#define PAVANOS_VFS_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VFS_INVALID (-1)

typedef int vfs_node_t;

/* Errors returned by backend operations; mapped to messages by vfs_strerror. */
enum vfs_error {
    VFS_OK = 0,
    VFS_ENOENT = 1,
    VFS_EEXIST,
    VFS_ENOSPC,
    VFS_ENOTDIR,
    VFS_EISDIR,
    VFS_ENOTEMPTY,
    VFS_EIO,
    VFS_EINVAL,
    VFS_ENAMETOOLONG,
    VFS_EFBIG,
    VFS_ENOTSUP,
    VFS_ENOTFORMATTED,
    VFS_EPERM,          /* the mounted volume is read-only */
    VFS_ETIMEDOUT,      /* the block device did not become ready */
    VFS_EBUSY,          /* the volume is in use */
    VFS_ECORRUPT        /* metadata failed a consistency check */
};

/*
 * A file system backend. The VFS layer in kernel/fs/vfs.c forwards the public
 * vfs_* calls to whichever backend is installed, so the shell never knows
 * whether it is talking to PavanFS on disk or to the in-memory test backend.
 *
 * Node handles are backend specific integers. `name` returns a pointer that is
 * only valid until the next VFS call on that backend.
 *
 * Operations that return vfs_node_t use VFS_INVALID on failure and report the
 * reason through last_error(); mutating operations return VFS_OK or an error.
 */
struct vfs_backend {
    const char *label;              /* backend name shown by the shell */

    vfs_node_t (*root)(void);
    vfs_node_t (*lookup)(vfs_node_t dir, const char *name);
    vfs_node_t (*parent)(vfs_node_t node);
    vfs_node_t (*first_child)(vfs_node_t dir);
    vfs_node_t (*next_sibling)(vfs_node_t node);
    const char *(*name)(vfs_node_t node);
    bool (*is_dir)(vfs_node_t node);
    uint32_t (*size)(vfs_node_t node);

    vfs_node_t (*mkdir)(vfs_node_t parent, const char *name);
    vfs_node_t (*create)(vfs_node_t parent, const char *name, uint32_t size);
    int (*remove)(vfs_node_t node);
    int (*rmdir)(vfs_node_t node);
    int (*rename)(vfs_node_t node, const char *newname);
    int (*move)(vfs_node_t node, vfs_node_t newparent, const char *newname);
    int (*read)(vfs_node_t node, uint32_t offset, void *buffer, uint32_t length);
    int (*write)(vfs_node_t node, uint32_t offset, const void *buffer, uint32_t length);

    bool (*stats)(uint32_t *free_bytes, uint32_t *total_bytes);
    void (*reset)(void);
    int (*last_error)(void);
};

#endif
