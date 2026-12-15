/*
 * Host tests for PavanFS integrity and storage reliability (M19).
 *
 * Every corruption is applied to a disposable RAM image, checked with the
 * read-only CHKDSK path, and then restored.  The test also exercises mount
 * rollback, unmount, file range validation and the bounded directory walkers.
 */

#include <block.h>
#include <pfs.h>
#include <stdio.h>
#include <string.h>
#include <vfs.h>

#define DISK_SECTORS 32768u
#define DISK_BYTES ((size_t)DISK_SECTORS * BLOCK_SECTOR_SIZE)

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

static unsigned char storage[DISK_BYTES];
static unsigned char snapshot[DISK_BYTES];

static int ram_read(struct block_device *dev, uint32_t lba, void *buffer,
                    uint32_t count)
{
    memcpy(buffer, storage + (size_t)lba * BLOCK_SECTOR_SIZE,
           (size_t)count * BLOCK_SECTOR_SIZE);
    (void)dev;
    return BLOCK_OK;
}

static int ram_write(struct block_device *dev, uint32_t lba, const void *buffer,
                     uint32_t count)
{
    memcpy(storage + (size_t)lba * BLOCK_SECTOR_SIZE, buffer,
           (size_t)count * BLOCK_SECTOR_SIZE);
    (void)dev;
    return BLOCK_OK;
}

static int ram_flush(struct block_device *dev)
{
    (void)dev;
    return BLOCK_OK;
}

static struct block_device disk = {
    .name = "ram0",
    .sector_size = BLOCK_SECTOR_SIZE,
    .sector_count = DISK_SECTORS,
    .read = ram_read,
    .write = ram_write,
    .flush = ram_flush,
};

static uint32_t read_le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_le32(unsigned char *p, uint32_t value)
{
    p[0] = (unsigned char)(value & 0xFF);
    p[1] = (unsigned char)((value >> 8) & 0xFF);
    p[2] = (unsigned char)((value >> 16) & 0xFF);
    p[3] = (unsigned char)((value >> 24) & 0xFF);
}

static unsigned char *inode_at(uint32_t ino)
{
    return storage + PFS_INODE_TABLE_LBA * PFS_SECTOR_SIZE +
           (size_t)ino * PFS_INODE_SIZE;
}

static uint32_t inode_block(uint32_t ino, uint32_t index)
{
    return read_le32(inode_at(ino) + 8 + index * 4);
}

static void set_inode_size(uint32_t ino, uint32_t size)
{
    write_le32(inode_at(ino) + 4, size);
}

static void set_inode_block(uint32_t ino, uint32_t index, uint32_t lba)
{
    write_le32(inode_at(ino) + 8 + index * 4, lba);
}

static bool bitmap_bit(const unsigned char *bitmap, uint32_t bit)
{
    return (bitmap[bit >> 3] & (1u << (bit & 7))) != 0;
}

static void bitmap_change(unsigned char *bitmap, uint32_t bit, bool value)
{
    if (value)
        bitmap[bit >> 3] |= (unsigned char)(1u << (bit & 7));
    else
        bitmap[bit >> 3] &= (unsigned char)~(1u << (bit & 7));
}

static uint32_t first_free_block(void)
{
    const unsigned char *bitmap = storage + PFS_BLOCK_BITMAP_LBA * PFS_SECTOR_SIZE;

    for (uint32_t bit = 0; bit < DISK_SECTORS - PFS_DATA_LBA; bit++) {
        if (!bitmap_bit(bitmap, bit))
            return bit;
    }

    return 0;
}

static int create_file(vfs_node_t dir, const char *name, const char *text)
{
    vfs_node_t file = vfs_create_file(dir, name, 0);

    if (file == VFS_INVALID)
        return -1;

    return vfs_write(file, 0, text, (uint32_t)strlen(text));
}

static void check_clean(void)
{
    struct pfs_info info;

    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
    CHECK(info.used_inodes >= 2);
    CHECK(info.used_blocks >= 1);
    CHECK(info.free_blocks + info.used_blocks == info.data_blocks);
}

int main(void)
{
    memset(storage, 0, sizeof(storage));

    CHECK(pfs_probe(&disk) == VFS_ENOTFORMATTED);
    CHECK(pfs_format(&disk) == VFS_OK);
    CHECK(pfs_mounted());
    vfs_set_backend(pfs_backend());

    vfs_node_t root = vfs_root();
    CHECK(root != VFS_INVALID);
    CHECK(create_file(root, "A.TXT", "hello storage") == VFS_OK);
    CHECK(vfs_mkdir(root, "D") != VFS_INVALID);
    vfs_node_t dir = vfs_lookup(root, "D");
    CHECK(dir != VFS_INVALID);
    CHECK(create_file(dir, "B.TXT", "nested") == VFS_OK);

    uint32_t file_ino = (uint32_t)vfs_lookup(root, "A.TXT");
    CHECK(file_ino != 0 && file_ino < PFS_MAX_INODES);
    check_clean();

    char text[64];
    memset(text, 0, sizeof(text));
    CHECK(vfs_read(vfs_lookup(root, "A.TXT"), 0, text, sizeof(text)) == VFS_OK);
    CHECK(strcmp(text, "hello storage") == 0);

    /* Zero length is a no-op; a NULL buffer is rejected. */
    vfs_node_t file = vfs_lookup(root, "A.TXT");
    CHECK(vfs_read(file, 0, text, 0) == VFS_OK);
    CHECK(vfs_write(file, 0, text, 0) == VFS_OK);
    CHECK(vfs_read(file, 0, NULL, 1) == VFS_EINVAL);
    CHECK(vfs_write(file, 0, NULL, 1) == VFS_EINVAL);

    /* No sparse files: a write past the end must not create a hole. */
    CHECK(vfs_write(file, 100, "x", 1) == VFS_EINVAL);
    CHECK(vfs_size(file) == (uint32_t)strlen("hello storage"));
    check_clean();

    /* A failed mount preserves the current mount. */
    memcpy(snapshot, storage, sizeof(snapshot));
    storage[0] ^= 0xFF;
    CHECK(pfs_probe(&disk) == VFS_ENOTFORMATTED);
    CHECK(pfs_mount(&disk) == VFS_ENOTFORMATTED);
    CHECK(pfs_mounted());
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(!pfs_mounted());
    CHECK(pfs_check(NULL) == VFS_ENOTFORMATTED);
    CHECK(pfs_sync() == VFS_ENOTFORMATTED);
    memcpy(storage, snapshot, sizeof(snapshot));
    CHECK(pfs_mount(&disk) == VFS_OK);
    CHECK(pfs_sync() == VFS_OK);

    /* Geometry corruption is rejected by probe and mount. */
    memcpy(snapshot, storage, sizeof(snapshot));
    storage[36] = 0x7F;
    {
        uint32_t sum = 0;
        for (size_t i = 0; i < 52; i++)
            sum += storage[i];
        write_le32(storage + 52, sum);
    }
    CHECK(pfs_probe(&disk) == VFS_ENOTFORMATTED);
    CHECK(pfs_mount(&disk) == VFS_ENOTFORMATTED);
    CHECK(pfs_mounted());
    memcpy(storage, snapshot, sizeof(snapshot));

    /* An impossible inode size is reported, never walked out of bounds. */
    memcpy(snapshot, storage, sizeof(snapshot));
    set_inode_size(file_ino, 0xFFFFFFFFu);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.problems != 0);
        CHECK(info.bad_sizes != 0);
        CHECK(vfs_read(vfs_lookup(root, "A.TXT"), 0, text, sizeof(text)) == VFS_EIO);
    }
    memcpy(storage, snapshot, sizeof(snapshot));

    /* A block pointer outside the volume is reported and read fails safely. */
    memcpy(snapshot, storage, sizeof(snapshot));
    set_inode_block(file_ino, 0, DISK_SECTORS + 100);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_block_refs != 0);
        CHECK(vfs_read(vfs_lookup(root, "A.TXT"), 0, text, sizeof(text)) == VFS_EIO);
    }
    memcpy(storage, snapshot, sizeof(snapshot));

    /* A directory entry that points at a free inode is corrupt. */
    uint32_t root_block = inode_block(PFS_ROOT_INODE, 0);
    CHECK(root_block >= PFS_DATA_LBA);
    memcpy(snapshot, storage, sizeof(snapshot));
    write_le32(storage + (size_t)root_block * PFS_SECTOR_SIZE, 127);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_directories != 0);
        CHECK(vfs_lookup(root, "A.TXT") == VFS_INVALID);
    }
    memcpy(storage, snapshot, sizeof(snapshot));

    /* Duplicate directory names and a duplicate inode reference are corrupt. */
    memcpy(snapshot, storage, sizeof(snapshot));
    memcpy(storage + (size_t)root_block * PFS_SECTOR_SIZE + 32,
           storage + (size_t)root_block * PFS_SECTOR_SIZE, 32);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_directories != 0);
    }
    memcpy(storage, snapshot, sizeof(snapshot));

    /* An unterminated name is rejected without reading past the entry. */
    memcpy(snapshot, storage, sizeof(snapshot));
    memset(storage + (size_t)root_block * PFS_SECTOR_SIZE + 4, 'X', PFS_NAME_MAX);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_directories != 0);
        CHECK(vfs_lookup(root, "A.TXT") == VFS_INVALID);
    }
    memcpy(storage, snapshot, sizeof(snapshot));

    /* A non-directory or non-sector-sized root size must not be traversed. */
    memcpy(snapshot, storage, sizeof(snapshot));
    set_inode_size(PFS_ROOT_INODE, 513);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_directories != 0 || info.bad_sizes != 0);
        CHECK(vfs_lookup(root, "A.TXT") == VFS_INVALID);
        CHECK(vfs_first_child(root) == VFS_INVALID);
    }
    memcpy(storage, snapshot, sizeof(snapshot));

    /* Padding bits outside the declared ranges are metadata corruption. */
    memcpy(snapshot, storage, sizeof(snapshot));
    bitmap_change(storage + PFS_INODE_BITMAP_LBA * PFS_SECTOR_SIZE,
                  PFS_MAX_INODES, true);
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_mount(&disk) == VFS_OK);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_inodes != 0);
    }
    memcpy(storage, snapshot, sizeof(snapshot));
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_mount(&disk) == VFS_OK);

    memcpy(snapshot, storage, sizeof(snapshot));
    bitmap_change(storage + PFS_BLOCK_BITMAP_LBA * PFS_SECTOR_SIZE,
                  DISK_SECTORS - PFS_DATA_LBA, true);
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_mount(&disk) == VFS_OK);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.bad_block_refs != 0);
    }
    memcpy(storage, snapshot, sizeof(snapshot));
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_mount(&disk) == VFS_OK);

    /* A used block with no inode reference is a leak, not a crash. */
    memcpy(snapshot, storage, sizeof(snapshot));
    bitmap_change(storage + PFS_BLOCK_BITMAP_LBA * PFS_SECTOR_SIZE,
                  first_free_block(), true);
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_mount(&disk) == VFS_OK);
    {
        struct pfs_info info;
        CHECK(pfs_check(&info) == VFS_EIO);
        CHECK(info.leaked_blocks != 0);
    }
    memcpy(storage, snapshot, sizeof(snapshot));
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_mount(&disk) == VFS_OK);

    /* Restored image is clean again and survives an unmount/mount cycle. */
    check_clean();
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(!pfs_mounted());
    CHECK(pfs_mount(&disk) == VFS_OK);
    CHECK(pfs_mounted());
    check_clean();

    memset(text, 0, sizeof(text));
    CHECK(vfs_read(vfs_lookup(root, "A.TXT"), 0, text, sizeof(text)) == VFS_OK);
    CHECK(strcmp(text, "hello storage") == 0);

    /* The nested file is still reachable through the directory walkers. */
    vfs_node_t child = vfs_first_child(root);
    CHECK(child != VFS_INVALID);
    CHECK(vfs_next_sibling(child) != VFS_INVALID);

    /* A read-only device refuses format before it destroys the mount. */
    disk.read_only = true;
    CHECK(pfs_format(&disk) == VFS_EPERM);
    CHECK(pfs_mounted());
    disk.read_only = false;

    CHECK(pfs_unmount() == VFS_OK);
    CHECK(pfs_check(NULL) == VFS_ENOTFORMATTED);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
