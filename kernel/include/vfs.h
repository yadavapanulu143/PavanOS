#ifndef PAVANOS_VFS_H
#define PAVANOS_VFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * PavanOS file system interface.
 *
 * IMPORTANT: there is no disk driver yet. The only backend is the in-memory
 * tree in kernel/fs/memfs.c, seeded at boot with a fixed sample tree. Nothing
 * is persistent: changes disappear on reset, and free-space reporting is not
 * meaningful. A real block-device backend must implement this same header.
 */

#define VFS_INVALID (-1)

typedef int vfs_node_t;

/* Reset the backend and create the root directory plus the sample tree. */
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

/* Backend-independent helpers. */
vfs_node_t vfs_walk(vfs_node_t start, const char *path);
bool vfs_path_of(vfs_node_t node, char *out, size_t out_size);

#endif
