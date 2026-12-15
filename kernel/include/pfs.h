#ifndef PAVANOS_PFS_H
#define PAVANOS_PFS_H

#include <block.h>
#include <stdbool.h>
#include <stdint.h>
#include <vfs_backend.h>

/*
 * PavanFS: the on-disk file system used by PavanOS.
 *
 * Layout (512-byte sectors, all metadata fixed at format time):
 *
 *   LBA 0            superblock (magic, version, geometry, checksum)
 *   LBA 1            inode bitmap (128 bits)
 *   LBA 2..9         block bitmap (32768 bits, one per data block)
 *   LBA 10..25       inode table (128 inodes x 64 bytes)
 *   LBA 26..end      data blocks (one 512-byte block per inode block pointer)
 *
 * An inode has 13 direct block pointers, so a file is at most 6656 bytes and a
 * directory at most 208 entries. Directories are arrays of 32-byte entries
 * (inode number + up to 27 characters of name). Free slots have an empty name.
 *
 * Everything is written through to the device on every operation; there is no
 * write-back cache, so a clean shutdown is not required for consistency.
 */

#define PFS_MAGIC "PAVANFS1"
#define PFS_VERSION 1u

#define PFS_SECTOR_SIZE         512u
#define PFS_MAX_INODES          128u
#define PFS_INODE_SIZE          64u
#define PFS_INODES_PER_SECTOR   8u
#define PFS_INODE_BITMAP_LBA    1u
#define PFS_BLOCK_BITMAP_LBA    2u
#define PFS_BLOCK_BITMAP_SECTORS 8u
#define PFS_INODE_TABLE_LBA     10u
#define PFS_INODE_TABLE_SECTORS 16u
#define PFS_DATA_LBA            26u

#define PFS_DIRECT_BLOCKS       13u
#define PFS_MAX_FILE_SIZE       (PFS_DIRECT_BLOCKS * PFS_SECTOR_SIZE)
#define PFS_NAME_MAX            28u
#define PFS_ENTRIES_PER_SECTOR  (PFS_SECTOR_SIZE / 32u)
#define PFS_MAX_ENTRIES         (PFS_DIRECT_BLOCKS * PFS_ENTRIES_PER_SECTOR)
#define PFS_ROOT_INODE          0u

#define PFS_MAX_DATA_BLOCKS (PFS_BLOCK_BITMAP_SECTORS * PFS_SECTOR_SIZE * 8u)
#define PFS_MIN_SECTORS     (PFS_DATA_LBA + 16u)
#define PFS_MAX_SECTORS     (PFS_DATA_LBA + PFS_MAX_DATA_BLOCKS)

struct pfs_info {
    uint32_t total_sectors;
    uint32_t data_blocks;
    uint32_t free_blocks;
    uint32_t used_blocks;
    uint32_t used_inodes;
    uint32_t problems;
    uint32_t bad_superblock;
    uint32_t bad_inodes;
    uint32_t bad_directories;
    uint32_t bad_block_refs;
    uint32_t duplicate_blocks;
    uint32_t orphan_inodes;
    uint32_t leaked_blocks;
    uint32_t bad_sizes;
    uint32_t bad_free_counts;
};

/* Create a fresh file system on dev; destroys any previous contents. */
int pfs_format(struct block_device *dev);

/* Validate the superblock and load the bitmaps. */
int pfs_mount(struct block_device *dev);

/* Read-only check of the superblock; leaves the mount state untouched. */
int pfs_probe(struct block_device *dev);

bool pfs_mounted(void);
uint32_t pfs_free_bytes(void);
uint32_t pfs_total_bytes(void);

/* Full read-only consistency scan of every inode and directory entry.  The
 * scan never writes and never trusts a block or inode reference before it has
 * been range-checked. */
int pfs_check(struct pfs_info *info);

/* Flush the selected device. */
int pfs_sync(void);

/* Release the in-memory mount state; call pfs_sync() first to flush. */
int pfs_unmount(void);

const struct vfs_backend *pfs_backend(void);
int pfs_last_error(void);

#endif
