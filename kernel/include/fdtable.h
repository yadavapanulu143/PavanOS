#ifndef PAVANOS_FDTABLE_H
#define PAVANOS_FDTABLE_H

#include <stdbool.h>
#include <stdint.h>
#include <user_abi.h>
#include <vfs_backend.h>

/*
 * Per-process file descriptor table.
 *
 * The table is plain policy: it stores the node, the current offset and the
 * directory cursor. The VFS calls live in kernel/fs/user_fs.c, so this module
 * can be exercised on the host without a file system.
 *
 * Descriptors are small integers from 0 to FD_MAX-1. A closed slot is reused
 * by the next allocation, and the whole table is cleared when the process is
 * reaped.
 */

#define FD_MAX ((int)USER_FD_MAX)

#define FD_KIND_NONE 0u
#define FD_KIND_FILE 1u
#define FD_KIND_DIR  2u
#define FD_KIND_PIPE 3u
#define FD_KIND_MQ   4u

#define FD_OBJECT_NONE (-1)

#define FD_ACCESS_READ  0x1u
#define FD_ACCESS_WRITE 0x2u

#define FD_FLAG_APPEND 0x1u

struct fd_entry {
    bool used;
    uint8_t kind;
    uint8_t access;
    uint8_t flags;
    int32_t node;
    int32_t object;      /* IPC object index for PIPE/MQ, -1 otherwise */
    uint32_t offset;
    int32_t cursor;
};

struct fd_table {
    struct fd_entry entries[FD_MAX];
};

/* One inherited descriptor for a freshly spawned process.  The seed does not
 * own a reference; the child install retains one for its copy. */
struct fd_seed {
    int fd;
    struct fd_entry entry;
};

enum {
    FD_OK = 0,
    FD_EBADF = -1,
    FD_ENOSPC = -2,
    FD_EINVAL = -3,
};

void fd_table_init(struct fd_table *table);

/* Lowest free descriptor, or FD_ENOSPC when the table is full. */
int fd_alloc(struct fd_table *table, vfs_node_t node, uint8_t kind,
             uint8_t access, uint8_t flags);

/* Allocate a descriptor for an IPC object (PIPE/MQ). */
int fd_alloc_object(struct fd_table *table, int32_t object, uint8_t kind,
                    uint8_t access, uint8_t flags);

/* Install a prepared entry at an exact descriptor, for spawn inheritance.
 * The caller owns any IPC reference the entry carries. */
int fd_install(struct fd_table *table, int fd, const struct fd_entry *entry);

/* Copy `entry` into `fd`, replacing whatever was there.  The caller must have
 * released an overwritten IPC object first. */
int fd_install_copy(struct fd_table *table, int fd,
                    const struct fd_entry *entry);

/* Entry behind a descriptor, or NULL when it is not open. */
struct fd_entry *fd_get(struct fd_table *table, int fd);
const struct fd_entry *fd_get_const(const struct fd_table *table, int fd);

int fd_close(struct fd_table *table, int fd);
void fd_close_all(struct fd_table *table);
uint32_t fd_table_used(const struct fd_table *table);

#endif
