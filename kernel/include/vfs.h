#ifndef PAVANOS_VFS_H
#define PAVANOS_VFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <vfs_backend.h>

/*
 * PavanOS file system interface.
 *
 * The shell talks only to these functions. The installed backend decides where
 * the data lives: PavanFS on the ATA disk (kernel/fs/pfs.c) for normal
 * operation, or the in-memory test backend (kernel/fs/memfs.c) when no disk is
 * present. Backends must implement kernel/include/vfs_backend.h.
 */

void vfs_set_backend(const struct vfs_backend *backend);
const struct vfs_backend *vfs_backend(void);
const char *vfs_backend_name(void);

/*
 * Serialise VFS access against the scheduler. The kernel installs hooks that
 * raise the preemption lock around every vfs_* call, so a shell command that
 * is half way through a backend operation cannot be preempted by a user
 * process entering the same non-reentrant state. Host tests leave them NULL.
 */
void vfs_set_guard(void (*begin)(void), void (*end)(void));
void vfs_guard_enter(void);
void vfs_guard_leave(void);

/* Called after a successful remove/rmdir, so open handles can be invalidated. */
typedef void (*vfs_node_hook_fn)(vfs_node_t node);
void vfs_set_remove_hook(vfs_node_hook_fn hook);

/* Called when the installed backend changes (FORMAT, MOUNT, fallback). */
typedef void (*vfs_backend_hook_fn)(void);
void vfs_set_backend_hook(vfs_backend_hook_fn hook);

/* Reset or re-create the backend's contents (no-op for PavanFS). */
void vfs_init(void);

vfs_node_t vfs_root(void);
vfs_node_t vfs_parent(vfs_node_t node);
vfs_node_t vfs_first_child(vfs_node_t dir);
vfs_node_t vfs_next_sibling(vfs_node_t node);
vfs_node_t vfs_lookup(vfs_node_t dir, const char *name);
vfs_node_t vfs_mkdir(vfs_node_t parent, const char *name);
vfs_node_t vfs_create_file(vfs_node_t parent, const char *name, uint32_t size);

const char *vfs_name(vfs_node_t node);
bool vfs_is_dir(vfs_node_t node);
uint32_t vfs_size(vfs_node_t node);

int vfs_remove(vfs_node_t node);
int vfs_rmdir(vfs_node_t node);
int vfs_rename(vfs_node_t node, const char *newname);
int vfs_move(vfs_node_t node, vfs_node_t newparent, const char *newname);
int vfs_read(vfs_node_t node, uint32_t offset, void *buffer, uint32_t length);
int vfs_write(vfs_node_t node, uint32_t offset, const void *buffer, uint32_t length);

/* Free and total bytes; false when the backend cannot report them. */
bool vfs_stats(uint32_t *free_bytes, uint32_t *total_bytes);

/* Reason for the last failed backend call, and its user-facing message. */
int vfs_last_error(void);
const char *vfs_strerror(int error);

/* Backend-independent helpers. */
vfs_node_t vfs_walk(vfs_node_t start, const char *path);
bool vfs_path_of(vfs_node_t node, char *out, size_t out_size);

#endif
