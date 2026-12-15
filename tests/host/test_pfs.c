/* Host tests for PavanFS (kernel/fs/pfs.c) on a RAM disk. */

#include <pfs.h>

#include <stdio.h>
#include <string.h>
#include <vfs.h>

#define SECTORS 512
#define DISK_BYTES ((size_t)SECTORS * PFS_SECTOR_SIZE)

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

static int ram_read(struct block_device *dev, uint32_t lba, void *buffer,
                    uint32_t count)
{
    (void)dev;
    if ((size_t)lba * PFS_SECTOR_SIZE + (size_t)count * PFS_SECTOR_SIZE > DISK_BYTES)
        return BLOCK_ERANGE;
    memcpy(buffer, storage + (size_t)lba * PFS_SECTOR_SIZE,
           (size_t)count * PFS_SECTOR_SIZE);
    return BLOCK_OK;
}

static int ram_write(struct block_device *dev, uint32_t lba, const void *buffer,
                     uint32_t count)
{
    (void)dev;
    if ((size_t)lba * PFS_SECTOR_SIZE + (size_t)count * PFS_SECTOR_SIZE > DISK_BYTES)
        return BLOCK_ERANGE;
    memcpy(storage + (size_t)lba * PFS_SECTOR_SIZE, buffer,
           (size_t)count * PFS_SECTOR_SIZE);
    return BLOCK_OK;
}

static int ram_flush(struct block_device *dev)
{
    (void)dev;
    return BLOCK_OK;
}

static struct block_device disk = {
    .name = "ramdisk",
    .sector_size = PFS_SECTOR_SIZE,
    .sector_count = SECTORS,
    .read = ram_read,
    .write = ram_write,
    .flush = ram_flush,
};

static vfs_node_t mkdir(vfs_node_t parent, const char *name)
{
    return vfs_mkdir(parent, name);
}

static vfs_node_t create(vfs_node_t parent, const char *name)
{
    return vfs_create_file(parent, name, 0);
}

static int write_all(vfs_node_t node, const char *text)
{
    return vfs_write(node, 0, text, (uint32_t)strlen(text));
}

static void test_format_and_mount(void)
{
    memset(storage, 0xCC, sizeof(storage));

    CHECK(pfs_mount(&disk) == VFS_ENOTFORMATTED);
    CHECK(!pfs_mounted());

    CHECK(pfs_format(&disk) == VFS_OK);
    CHECK(pfs_mounted());
    CHECK(pfs_last_error() == VFS_OK);

    vfs_set_backend(pfs_backend());

    vfs_node_t root = vfs_root();
    CHECK(root == (vfs_node_t)PFS_ROOT_INODE);
    CHECK(vfs_is_dir(root));
    CHECK(vfs_first_child(root) == VFS_INVALID);
    CHECK(vfs_size(root) == 0);

    uint32_t free_bytes = 0;
    uint32_t total_bytes = 0;
    CHECK(vfs_stats(&free_bytes, &total_bytes));
    CHECK(total_bytes == (SECTORS - PFS_DATA_LBA) * PFS_SECTOR_SIZE);
    CHECK(free_bytes == total_bytes);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
    CHECK(info.used_inodes == 1);
    CHECK(info.data_blocks == SECTORS - PFS_DATA_LBA);
    CHECK(info.free_blocks == info.data_blocks);
}

static void test_directories(void)
{
    vfs_node_t root = vfs_root();

    vfs_node_t docs = mkdir(root, "docs");
    CHECK(docs != VFS_INVALID);
    CHECK(vfs_is_dir(docs));
    CHECK(strcmp(vfs_name(docs), "DOCS") == 0);
    CHECK(vfs_parent(docs) == root);
    CHECK(vfs_lookup(root, "DOCS") == docs);
    CHECK(vfs_lookup(root, "docs") == docs);
    CHECK(vfs_lookup(root, "nope") == VFS_INVALID);

    CHECK(mkdir(root, "DOCS") == VFS_INVALID);
    CHECK(vfs_last_error() == VFS_EEXIST);
    CHECK(mkdir(root, "docs/sub") == VFS_INVALID);
    CHECK(mkdir(root, "") == VFS_INVALID);
    CHECK(mkdir(root, "a/b") == VFS_INVALID);
    CHECK(mkdir(root, "..") == VFS_INVALID);
    CHECK(mkdir(root, "0123456789012345678901234567890") == VFS_INVALID);
    CHECK(vfs_last_error() == VFS_EINVAL);

    vfs_node_t sub = mkdir(docs, "SUB");
    CHECK(sub != VFS_INVALID);
    CHECK(vfs_parent(sub) == docs);

    vfs_node_t walk = vfs_walk(root, "\\DOCS\\SUB");
    CHECK(walk == sub);
    CHECK(vfs_walk(root, "docs\\sub") == sub);
    CHECK(vfs_walk(root, "C:\\DOCS\\SUB") == sub);
    CHECK(vfs_walk(root, "\\DOCS\\..\\DOCS") == docs);
    CHECK(vfs_walk(root, "\\MISSING") == VFS_INVALID);

    char path[64];
    CHECK(vfs_path_of(sub, path, sizeof(path)));
    CHECK(strcmp(path, "\\DOCS\\SUB") == 0);
    CHECK(vfs_path_of(root, path, sizeof(path)));
    CHECK(strcmp(path, "\\") == 0);

    /* RD: not empty, then empty. */
    CHECK(vfs_rmdir(docs) == VFS_ENOTEMPTY);
    CHECK(vfs_remove(docs) == VFS_EISDIR);
    CHECK(vfs_rmdir(sub) == VFS_OK);
    CHECK(vfs_lookup(docs, "SUB") == VFS_INVALID);
    CHECK(vfs_rmdir(docs) == VFS_OK);
    CHECK(vfs_lookup(root, "DOCS") == VFS_INVALID);
    CHECK(vfs_rmdir(root) == VFS_EINVAL);
    CHECK(vfs_rmdir(docs) == VFS_ENOENT);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
    CHECK(info.used_inodes == 1);
}

static void test_files(void)
{
    vfs_node_t root = vfs_root();

    vfs_node_t file = create(root, "hello.txt");
    CHECK(file != VFS_INVALID);
    CHECK(!vfs_is_dir(file));
    CHECK(vfs_size(file) == 0);
    CHECK(strcmp(vfs_name(file), "HELLO.TXT") == 0);

    CHECK(write_all(file, "hello disk") == VFS_OK);
    CHECK(vfs_size(file) == 10);

    char buffer[64];
    memset(buffer, 0, sizeof(buffer));
    CHECK(vfs_read(file, 0, buffer, 10) == VFS_OK);
    CHECK(strcmp(buffer, "hello disk") == 0);

    /* Read past the end returns nothing, not an error. */
    memset(buffer, 0x7F, sizeof(buffer));
    CHECK(vfs_read(file, 100, buffer, 4) == VFS_OK);
    CHECK(buffer[0] == 0x7F);

    /* Partial overwrite keeps the surrounding bytes. */
    CHECK(vfs_write(file, 6, "DISK", 4) == VFS_OK);
    CHECK(vfs_size(file) == 10);
    memset(buffer, 0, sizeof(buffer));
    CHECK(vfs_read(file, 0, buffer, 10) == VFS_OK);
    CHECK(strcmp(buffer, "hello DISK") == 0);

    /* Append. */
    CHECK(vfs_write(file, 10, "!", 1) == VFS_OK);
    CHECK(vfs_size(file) == 11);

    /* A file that spans several sectors, read back in odd sized chunks. */
    char big[PFS_MAX_FILE_SIZE];
    for (size_t i = 0; i < sizeof(big); i++)
        big[i] = (char)('A' + (i % 26));

    vfs_node_t spans = create(root, "SPANS.BIN");
    CHECK(spans != VFS_INVALID);
    CHECK(vfs_write(spans, 0, big, (uint32_t)sizeof(big)) == VFS_OK);
    CHECK(vfs_size(spans) == PFS_MAX_FILE_SIZE);

    char verify[PFS_MAX_FILE_SIZE];
    memset(verify, 0, sizeof(verify));
    CHECK(vfs_read(spans, 0, verify, (uint32_t)sizeof(verify)) == VFS_OK);
    CHECK(memcmp(verify, big, sizeof(big)) == 0);

    /* Write in the middle of a sector, then read a slice crossing sectors. */
    vfs_node_t patch = create(root, "PATCH.BIN");
    CHECK(patch != VFS_INVALID);
    char zeros[1024];
    memset(zeros, 0, sizeof(zeros));
    CHECK(vfs_write(patch, 0, zeros, sizeof(zeros)) == VFS_OK);
    CHECK(vfs_write(patch, 500, "PATCHED", 7) == VFS_OK);
    char slice[32];
    CHECK(vfs_read(patch, 496, slice, 16) == VFS_OK);
    CHECK(memcmp(slice + 4, "PATCHED", 7) == 0);
    CHECK(slice[0] == 0 && slice[3] == 0 && slice[11] == 0);

    /* Overwriting inside a full sized file is fine; growing past it is not. */
    CHECK(vfs_write(patch, 0, big, PFS_MAX_FILE_SIZE) == VFS_OK);
    CHECK(vfs_write(patch, 1, "x", 1) == VFS_OK);
    CHECK(vfs_size(patch) == PFS_MAX_FILE_SIZE);
    CHECK(vfs_write(patch, PFS_MAX_FILE_SIZE, "x", 1) == VFS_EFBIG);
    CHECK(vfs_write(patch, PFS_MAX_FILE_SIZE - 1, "xy", 2) == VFS_EFBIG);
    CHECK(vfs_last_error() == VFS_EFBIG);

    /* Writing to a directory is refused. */
    CHECK(vfs_write(root, 0, "x", 1) == VFS_EISDIR);
    CHECK(vfs_read(root, 0, buffer, 1) == VFS_EISDIR);

    /* Rename and move. */
    CHECK(vfs_rename(file, "RENAMED.TXT") == VFS_OK);
    CHECK(strcmp(vfs_name(file), "RENAMED.TXT") == 0);
    CHECK(vfs_lookup(root, "HELLO.TXT") == VFS_INVALID);
    CHECK(vfs_lookup(root, "RENAMED.TXT") == file);

    vfs_node_t dir = mkdir(root, "TARGET");
    CHECK(dir != VFS_INVALID);
    CHECK(vfs_rename(file, "SPANS.BIN") == VFS_EEXIST);
    CHECK(vfs_move(file, dir, "MOVED.TXT") == VFS_OK);
    CHECK(vfs_lookup(dir, "MOVED.TXT") == file);
    CHECK(vfs_lookup(root, "RENAMED.TXT") == VFS_INVALID);
    CHECK(vfs_parent(file) == dir);

    char moved_path[64];
    CHECK(vfs_path_of(file, moved_path, sizeof(moved_path)));
    CHECK(strcmp(moved_path, "\\TARGET\\MOVED.TXT") == 0);

    /* Deletion frees the blocks. */
    uint32_t free_before = 0;
    uint32_t total = 0;
    CHECK(vfs_stats(&free_before, &total));

    CHECK(vfs_remove(file) == VFS_OK);
    CHECK(vfs_lookup(dir, "MOVED.TXT") == VFS_INVALID);
    CHECK(vfs_remove(file) == VFS_ENOENT);

    uint32_t free_after = 0;
    CHECK(vfs_stats(&free_after, &total));
    CHECK(free_after == free_before + PFS_SECTOR_SIZE);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
}

static void test_disk_full(void)
{
    CHECK(pfs_format(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    vfs_node_t root = vfs_root();
    char content[PFS_MAX_FILE_SIZE];
    memset(content, 'x', sizeof(content));

    char name[16];
    int created = 0;
    int result = VFS_OK;

    for (int i = 0; i < 100 && result == VFS_OK; i++) {
        snprintf(name, sizeof(name), "F%03d.BIN", i);
        vfs_node_t file = create(root, name);
        if (file == VFS_INVALID) {
            result = vfs_last_error();
            break;
        }
        result = vfs_write(file, 0, content, sizeof(content));
        created++;
    }

    CHECK(result == VFS_ENOSPC);
    CHECK(created > 0);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
    CHECK(info.free_blocks < PFS_DIRECT_BLOCKS);

    /* Creating a file only needs an inode; writing it needs a free block, so
     * either outcome is valid as long as a failure reports "disk full". */
    vfs_node_t small = create(root, "SMALL.TXT");
    if (small != VFS_INVALID) {
        int rc = vfs_write(small, 0, "abc", 3);
        CHECK(rc == VFS_OK || rc == VFS_ENOSPC);
        if (rc != VFS_OK)
            CHECK(vfs_last_error() == VFS_ENOSPC);
    }

    CHECK(pfs_format(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());
    CHECK(vfs_first_child(vfs_root()) == VFS_INVALID);
}

static void test_inode_exhaustion(void)
{
    CHECK(pfs_format(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    vfs_node_t root = vfs_root();
    char name[16];
    int created = 0;

    for (int i = 0; i < (int)PFS_MAX_INODES + 8; i++) {
        snprintf(name, sizeof(name), "N%03d", i);
        if (create(root, name) == VFS_INVALID)
            break;
        created++;
    }

    CHECK(created == (int)PFS_MAX_INODES - 1);       /* root inode is used */
    CHECK(vfs_last_error() == VFS_ENOSPC);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
    CHECK(info.used_inodes == PFS_MAX_INODES);
}

static void test_corruption(void)
{
    unsigned char saved[PFS_SECTOR_SIZE];

    /* Bad magic. */
    CHECK(pfs_format(&disk) == VFS_OK);
    memcpy(saved, storage, sizeof(saved));
    storage[0] ^= 0xFF;
    CHECK(pfs_mount(&disk) == VFS_ENOTFORMATTED);
    /* A failed mount of the corrupted image must not destroy the previous
     * mount: the old volume remains usable until it is explicitly unmounted. */
    CHECK(pfs_mounted());
    CHECK(vfs_first_child(vfs_root()) == VFS_INVALID);
    CHECK(pfs_unmount() == VFS_OK);
    CHECK(!pfs_mounted());
    memcpy(storage, saved, sizeof(saved));

    /* Bad checksum. */
    storage[24] ^= 0x01;
    CHECK(pfs_mount(&disk) == VFS_ENOTFORMATTED);
    memcpy(storage, saved, sizeof(saved));

    /* Bad geometry: the checksum is recomputed so only the field is wrong. */
    {
        unsigned char copy[PFS_SECTOR_SIZE];
        memcpy(copy, storage, sizeof(copy));
        copy[36] = 0x7F;                     /* data_lba (low byte) */
        uint32_t sum = 0;
        for (size_t i = 0; i < 52; i++)
            sum += copy[i];
        memcpy(copy + 52, &sum, sizeof(sum));
        memcpy(storage, copy, sizeof(copy));
        CHECK(pfs_mount(&disk) == VFS_ENOTFORMATTED);
        memcpy(storage, saved, sizeof(saved));
    }

    /* Valid again. */
    CHECK(pfs_mount(&disk) == VFS_OK);
    CHECK(pfs_mounted());

    /* Corrupt an inode type and a block bitmap bit; the scan must notice. */
    vfs_set_backend(pfs_backend());
    vfs_node_t file = create(vfs_root(), "VICTIM.TXT");
    CHECK(file != VFS_INVALID);
    CHECK(write_all(file, "data") == VFS_OK);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);

    /* inode 1 lives at the start of the inode table, offset 64 */
    size_t inode_offset = (size_t)PFS_INODE_TABLE_LBA * PFS_SECTOR_SIZE + PFS_INODE_SIZE;
    unsigned char saved_inode = storage[inode_offset];
    storage[inode_offset] = 9;
    CHECK(pfs_check(&info) == VFS_EIO);
    CHECK(info.problems > 0);
    storage[inode_offset] = saved_inode;

    /* Clear the allocation bit of the file's first data block on disk, then
     * remount so the cached bitmap is reloaded from the corrupted image. */
    size_t bitmap_offset = (size_t)PFS_BLOCK_BITMAP_LBA * PFS_SECTOR_SIZE;
    unsigned char saved_bit = storage[bitmap_offset];
    storage[bitmap_offset] = 0;
    CHECK(pfs_mount(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());
    CHECK(pfs_check(&info) == VFS_EIO);
    CHECK(info.problems > 0);
    storage[bitmap_offset] = saved_bit;

    CHECK(pfs_mount(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
}

static void test_persistence(void)
{
    /* Format, write, then re-mount from the same image (a reboot). */
    CHECK(pfs_format(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    vfs_node_t dir = mkdir(vfs_root(), "SAVED");
    CHECK(dir != VFS_INVALID);
    vfs_node_t file = create(dir, "NOTE.TXT");
    CHECK(file != VFS_INVALID);
    CHECK(write_all(file, "still here") == VFS_OK);

    CHECK(pfs_mount(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    vfs_node_t again = vfs_walk(vfs_root(), "\\SAVED\\NOTE.TXT");
    CHECK(again != VFS_INVALID);
    CHECK(vfs_size(again) == 10);

    char buffer[32];
    memset(buffer, 0, sizeof(buffer));
    CHECK(vfs_read(again, 0, buffer, 10) == VFS_OK);
    CHECK(strcmp(buffer, "still here") == 0);

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
}

static void test_read_only(void)
{
    CHECK(pfs_format(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    vfs_node_t file = create(vfs_root(), "RO.TXT");
    CHECK(file != VFS_INVALID);
    CHECK(write_all(file, "before") == VFS_OK);

    vfs_node_t dir = mkdir(vfs_root(), "RODIR");
    CHECK(dir != VFS_INVALID);

    disk.read_only = true;
    CHECK(pfs_mount(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    CHECK(create(vfs_root(), "NEW.TXT") == VFS_INVALID);
    CHECK(vfs_last_error() == VFS_EPERM);
    CHECK(vfs_write(file, 0, "x", 1) == VFS_EPERM);
    CHECK(vfs_remove(file) == VFS_EPERM);
    CHECK(vfs_rmdir(dir) == VFS_EPERM);
    CHECK(vfs_move(file, vfs_root(), "MOVED.TXT") == VFS_EPERM);
    CHECK(vfs_mkdir(vfs_root(), "NODIR") == VFS_INVALID);
    CHECK(vfs_last_error() == VFS_EPERM);
    CHECK(strcmp(vfs_strerror(VFS_EPERM),
                 "The volume is read-only.") == 0);
    CHECK(pfs_format(&disk) == VFS_EPERM);

    disk.read_only = false;
    CHECK(pfs_mount(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());

    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
    CHECK(info.problems == 0);
}

static void test_limits(void)
{
    /* Small device: below the minimum size. */
    struct block_device tiny = disk;
    tiny.sector_count = PFS_MIN_SECTORS - 1;
    CHECK(pfs_format(&tiny) == VFS_ENOSPC);

    struct block_device wrong_sector = disk;
    wrong_sector.sector_size = 1024;
    CHECK(pfs_format(&wrong_sector) == VFS_EINVAL);
    CHECK(pfs_format(NULL) == VFS_EINVAL);

    struct block_device huge = disk;
    huge.sector_count = PFS_MAX_SECTORS + 1;
    CHECK(pfs_format(&huge) == VFS_EINVAL);

    /* Restore the working file system for the summary check. */
    CHECK(pfs_format(&disk) == VFS_OK);
    vfs_set_backend(pfs_backend());
    struct pfs_info info;
    CHECK(pfs_check(&info) == VFS_OK);
}

int main(void)
{
    test_format_and_mount();
    test_directories();
    test_files();
    test_disk_full();
    test_inode_exhaustion();
    test_corruption();
    test_persistence();
    test_read_only();
    test_limits();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
