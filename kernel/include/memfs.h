#ifndef PAVANOS_MEMFS_H
#define PAVANOS_MEMFS_H

#include <vfs_backend.h>

/*
 * Metadata-only in-memory backend: used as the fallback when no ATA disk is
 * present and as a lightweight backend in host tests. It does not store file
 * contents, so read/write report VFS_ENOTSUP.
 */
extern const struct vfs_backend memfs_backend;

#endif
