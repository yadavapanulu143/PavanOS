/* PavanFS: a small persistent file system for PavanOS. See kernel/include/pfs.h. */

#include <pfs.h>

#include <ascii.h>
#include <stddef.h>

#define PFS_TYPE_FREE 0u
#define PFS_TYPE_FILE 1u
#define PFS_TYPE_DIR  2u

struct pfs_superblock {
    char magic[8];
    uint32_t version;
    uint32_t sector_size;
    uint32_t total_sectors;
    uint32_t inode_count;
    uint32_t inode_bitmap_lba;
    uint32_t block_bitmap_lba;
    uint32_t block_bitmap_sectors;
    uint32_t inode_table_lba;
    uint32_t inode_table_sectors;
    uint32_t data_lba;
    uint32_t root_inode;
    uint32_t checksum;
    uint8_t reserved[PFS_SECTOR_SIZE - 56];
} __attribute__((packed));

struct pfs_inode {
    uint8_t type;
    uint8_t reserved0[3];
    uint32_t size;
    uint32_t blocks[PFS_DIRECT_BLOCKS];
    uint32_t reserved1;
} __attribute__((packed));

struct pfs_dirent {
    uint32_t inode;
    char name[PFS_NAME_MAX];
} __attribute__((packed));

_Static_assert(sizeof(struct pfs_superblock) == PFS_SECTOR_SIZE, "superblock size");
_Static_assert(sizeof(struct pfs_inode) == PFS_INODE_SIZE, "inode size");
_Static_assert(sizeof(struct pfs_dirent) == 32, "directory entry size");
_Static_assert(PFS_MAX_ENTRIES == PFS_ENTRIES_PER_SECTOR * PFS_DIRECT_BLOCKS, "dir capacity");

static int device_index = -1;
static bool mounted;
static struct pfs_superblock super;
static uint8_t inode_bitmap[PFS_SECTOR_SIZE];
static uint8_t block_bitmap[PFS_BLOCK_BITMAP_SECTORS * PFS_SECTOR_SIZE];
static uint32_t data_blocks;
static int last_error = VFS_OK;
static char name_buffer[PFS_NAME_MAX + 1];

/* Scratch space for pfs_check; static to keep the kernel stack small. */
static uint8_t seen_blocks[PFS_BLOCK_BITMAP_SECTORS * PFS_SECTOR_SIZE];
static uint16_t inode_refs[PFS_MAX_INODES];
static struct {
    char name[PFS_NAME_MAX];
    uint32_t inode;
} dir_names[PFS_MAX_ENTRIES];

static void bytes_zero(void *dst, size_t count)
{
    uint8_t *p = dst;
    for (size_t i = 0; i < count; i++)
        p[i] = 0;
}

static void bytes_copy(void *dst, const void *src, size_t count)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    for (size_t i = 0; i < count; i++)
        d[i] = s[i];
}

static bool bytes_equal(const void *a, const void *b, size_t count)
{
    const uint8_t *x = a;
    const uint8_t *y = b;
    for (size_t i = 0; i < count; i++) {
        if (x[i] != y[i])
            return false;
    }
    return true;
}

static int fail(int error)
{
    last_error = error;
    return error;
}

/* The block layer already refuses writes; checking here keeps the in-memory
 * bitmaps clean and gives the caller a precise read-only error. */
static bool device_read_only(void)
{
    struct block_device *dev = block_device_at(device_index);

    return dev != 0 && dev->read_only;
}

static int read_sector(uint32_t lba, void *buffer)
{
    return block_read(device_index, lba, buffer, 1) == BLOCK_OK ? VFS_OK : VFS_EIO;
}

static int write_sector(uint32_t lba, const void *buffer)
{
    return block_write(device_index, lba, buffer, 1) == BLOCK_OK ? VFS_OK : VFS_EIO;
}

static int write_inode_bitmap(void)
{
    return write_sector(PFS_INODE_BITMAP_LBA, inode_bitmap);
}

static int write_block_bitmap(void)
{
    int rc = block_write(device_index, PFS_BLOCK_BITMAP_LBA, block_bitmap,
                         PFS_BLOCK_BITMAP_SECTORS);
    return rc == BLOCK_OK ? VFS_OK : VFS_EIO;
}

static bool inode_used(uint32_t ino)
{
    return (inode_bitmap[ino >> 3] & (1u << (ino & 7))) != 0;
}

static bool block_used(uint32_t index)
{
    return (block_bitmap[index >> 3] & (1u << (index & 7))) != 0;
}

static bool name_valid(const char *name)
{
    size_t length = 0;

    if (name == 0 || name[0] == '\0')
        return false;

    while (name[length] != '\0') {
        char c = name[length];

        if (c == '\\' || c == '/' || c == ':' || c == '"' || c == '<' ||
            c == '>' || c == '|' || c == '*' || c == '?')
            return false;
        if (length + 1 >= PFS_NAME_MAX)
            return false;
        length++;
    }

    if (ascii_strieq(name, ".") || ascii_strieq(name, ".."))
        return false;

    return true;
}

static int inode_read(uint32_t ino, struct pfs_inode *out)
{
    if (ino >= PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    uint8_t sector[PFS_SECTOR_SIZE];
    uint32_t lba = PFS_INODE_TABLE_LBA + ino / PFS_INODES_PER_SECTOR;
    uint32_t offset = (ino % PFS_INODES_PER_SECTOR) * PFS_INODE_SIZE;

    if (read_sector(lba, sector) != VFS_OK)
        return fail(VFS_EIO);

    bytes_copy(out, sector + offset, sizeof(*out));
    return VFS_OK;
}

static int inode_write(uint32_t ino, const struct pfs_inode *node)
{
    if (ino >= PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    uint8_t sector[PFS_SECTOR_SIZE];
    uint32_t lba = PFS_INODE_TABLE_LBA + ino / PFS_INODES_PER_SECTOR;
    uint32_t offset = (ino % PFS_INODES_PER_SECTOR) * PFS_INODE_SIZE;

    if (read_sector(lba, sector) != VFS_OK)
        return fail(VFS_EIO);

    bytes_copy(sector + offset, node, sizeof(*node));

    if (write_sector(lba, sector) != VFS_OK)
        return fail(VFS_EIO);

    return VFS_OK;
}

static uint32_t inode_blocks_used(const struct pfs_inode *node)
{
    return (node->size + PFS_SECTOR_SIZE - 1) / PFS_SECTOR_SIZE;
}

static int alloc_inode(uint32_t *out)
{
    for (uint32_t ino = 0; ino < PFS_MAX_INODES; ino++) {
        if (!inode_used(ino)) {
            inode_bitmap[ino >> 3] |= (uint8_t)(1u << (ino & 7));
            if (write_inode_bitmap() != VFS_OK)
                return fail(VFS_EIO);
            *out = ino;
            return VFS_OK;
        }
    }

    return fail(VFS_ENOSPC);
}

static int alloc_block(uint32_t *lba_out)
{
    uint8_t zero[PFS_SECTOR_SIZE];

    for (uint32_t index = 0; index < data_blocks; index++) {
        if (block_used(index))
            continue;

        block_bitmap[index >> 3] |= (uint8_t)(1u << (index & 7));

        if (write_block_bitmap() != VFS_OK)
            return fail(VFS_EIO);

        bytes_zero(zero, sizeof(zero));
        if (write_sector(PFS_DATA_LBA + index, zero) != VFS_OK)
            return fail(VFS_EIO);

        *lba_out = PFS_DATA_LBA + index;
        return VFS_OK;
    }

    return fail(VFS_ENOSPC);
}

static int free_block(uint32_t lba)
{
    if (lba < PFS_DATA_LBA || lba >= PFS_DATA_LBA + data_blocks)
        return fail(VFS_EINVAL);

    uint32_t index = lba - PFS_DATA_LBA;
    block_bitmap[index >> 3] &= (uint8_t)~(1u << (index & 7));

    return write_block_bitmap();
}

static int dir_find(uint32_t dir_ino, const char *name, uint32_t *out)
{
    struct pfs_inode dir;

    if (inode_read(dir_ino, &dir) != VFS_OK)
        return last_error;

    if (dir.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    uint32_t blocks = dir.size / PFS_SECTOR_SIZE;

    for (uint32_t b = 0; b < blocks; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(dir.blocks[b], sector) != VFS_OK)
            return fail(VFS_EIO);

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            const struct pfs_dirent *entry =
                (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] != '\0' && ascii_strieq(entry->name, name)) {
                *out = entry->inode;
                return VFS_OK;
            }
        }
    }

    return fail(VFS_ENOENT);
}

static int dir_add(uint32_t dir_ino, const char *name, uint32_t ino)
{
    struct pfs_inode dir;

    if (inode_read(dir_ino, &dir) != VFS_OK)
        return last_error;

    if (dir.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    uint32_t blocks = dir.size / PFS_SECTOR_SIZE;

    for (uint32_t b = 0; b < blocks; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(dir.blocks[b], sector) != VFS_OK)
            return fail(VFS_EIO);

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            struct pfs_dirent *entry =
                (struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] != '\0')
                continue;

            entry->inode = ino;
            bytes_zero(entry->name, PFS_NAME_MAX);
            ascii_upper_copy(entry->name, PFS_NAME_MAX, name);

            return write_sector(dir.blocks[b], sector);
        }
    }

    if (blocks >= PFS_DIRECT_BLOCKS)
        return fail(VFS_ENOSPC);

    uint32_t lba;
    if (alloc_block(&lba) != VFS_OK)
        return last_error;

    uint8_t sector[PFS_SECTOR_SIZE];
    bytes_zero(sector, sizeof(sector));

    struct pfs_dirent *entry = (struct pfs_dirent *)sector;
    entry->inode = ino;
    ascii_upper_copy(entry->name, PFS_NAME_MAX, name);

    if (write_sector(lba, sector) != VFS_OK)
        return fail(VFS_EIO);

    dir.blocks[blocks] = lba;
    dir.size += PFS_SECTOR_SIZE;

    return inode_write(dir_ino, &dir);
}

static int dir_remove(uint32_t dir_ino, const char *name)
{
    struct pfs_inode dir;

    if (inode_read(dir_ino, &dir) != VFS_OK)
        return last_error;

    if (dir.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    uint32_t blocks = dir.size / PFS_SECTOR_SIZE;

    for (uint32_t b = 0; b < blocks; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(dir.blocks[b], sector) != VFS_OK)
            return fail(VFS_EIO);

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            struct pfs_dirent *entry =
                (struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] == '\0' || !ascii_strieq(entry->name, name))
                continue;

            entry->inode = 0;
            bytes_zero(entry->name, PFS_NAME_MAX);

            return write_sector(dir.blocks[b], sector);
        }
    }

    return fail(VFS_ENOENT);
}

static vfs_node_t find_parent(uint32_t node)
{
    struct pfs_inode ino;

    for (uint32_t dir = 0; dir < PFS_MAX_INODES; dir++) {
        if (!inode_used(dir))
            continue;
        if (inode_read(dir, &ino) != VFS_OK || ino.type != PFS_TYPE_DIR)
            continue;

        uint32_t blocks = ino.size / PFS_SECTOR_SIZE;

        for (uint32_t b = 0; b < blocks; b++) {
            uint8_t sector[PFS_SECTOR_SIZE];

            if (read_sector(ino.blocks[b], sector) != VFS_OK)
                continue;

            for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
                const struct pfs_dirent *entry =
                    (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

                if (entry->name[0] != '\0' && entry->inode == node)
                    return (vfs_node_t)dir;
            }
        }
    }

    return VFS_INVALID;
}

static int entry_name_of(uint32_t parent, uint32_t ino, char *out, size_t cap)
{
    struct pfs_inode dir;

    if (cap == 0)
        return fail(VFS_EINVAL);

    out[0] = '\0';

    if (inode_read(parent, &dir) != VFS_OK)
        return last_error;

    if (dir.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    for (uint32_t b = 0; b < dir.size / PFS_SECTOR_SIZE; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(dir.blocks[b], sector) != VFS_OK)
            return fail(VFS_EIO);

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            const struct pfs_dirent *entry =
                (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] == '\0' || entry->inode != ino)
                continue;

            for (size_t k = 0; k + 1 < cap && k < PFS_NAME_MAX; k++) {
                out[k] = entry->name[k];
                if (out[k] == '\0')
                    return VFS_OK;
            }
            out[cap - 1] = '\0';
            return VFS_OK;
        }
    }

    return fail(VFS_ENOENT);
}

static int create_node(vfs_node_t parent, const char *name, uint8_t type)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);

    if (device_read_only())
        return fail(VFS_EPERM);

    if (parent < 0 || parent >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    if (!name_valid(name))
        return fail(VFS_EINVAL);

    struct pfs_inode dir;
    if (inode_read((uint32_t)parent, &dir) != VFS_OK)
        return last_error;

    if (dir.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    uint32_t existing;
    if (dir_find((uint32_t)parent, name, &existing) == VFS_OK)
        return fail(VFS_EEXIST);
    last_error = VFS_OK;

    uint32_t ino;
    if (alloc_inode(&ino) != VFS_OK)
        return last_error;

    struct pfs_inode node;
    bytes_zero(&node, sizeof(node));
    node.type = type;

    if (inode_write(ino, &node) != VFS_OK)
        return last_error;

    if (dir_add((uint32_t)parent, name, ino) != VFS_OK) {
        inode_bitmap[ino >> 3] &= (uint8_t)~(1u << (ino & 7));
        (void)write_inode_bitmap();
        return last_error;
    }

    return VFS_OK;
}

static int destroy_node(uint32_t ino, bool expect_dir)
{
    if (device_read_only())
        return fail(VFS_EPERM);

    struct pfs_inode node;

    if (inode_read(ino, &node) != VFS_OK)
        return last_error;

    if (expect_dir && node.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);
    if (!expect_dir && node.type != PFS_TYPE_FILE)
        return fail(VFS_EISDIR);

    if (ino == PFS_ROOT_INODE)
        return fail(VFS_EINVAL);

    vfs_node_t parent = find_parent(ino);
    if (parent == VFS_INVALID)
        return fail(VFS_EIO);

    char old_name[PFS_NAME_MAX + 1];
    if (entry_name_of((uint32_t)parent, ino, old_name, sizeof(old_name)) != VFS_OK)
        return last_error;

    uint32_t used = inode_blocks_used(&node);
    for (uint32_t b = 0; b < used && b < PFS_DIRECT_BLOCKS; b++) {
        if (node.blocks[b] != 0 && free_block(node.blocks[b]) != VFS_OK)
            return last_error;
    }

    if (dir_remove((uint32_t)parent, old_name) != VFS_OK)
        return last_error;

    inode_bitmap[ino >> 3] &= (uint8_t)~(1u << (ino & 7));
    if (write_inode_bitmap() != VFS_OK)
        return fail(VFS_EIO);

    struct pfs_inode empty;
    bytes_zero(&empty, sizeof(empty));
    return inode_write(ino, &empty);
}

static int move_node(uint32_t ino, uint32_t newparent, const char *newname)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);

    if (device_read_only())
        return fail(VFS_EPERM);

    if (!name_valid(newname))
        return fail(VFS_EINVAL);

    if (ino == PFS_ROOT_INODE || ino >= PFS_MAX_INODES || newparent >= PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    struct pfs_inode target;
    if (inode_read(ino, &target) != VFS_OK)
        return last_error;

    struct pfs_inode parent;
    if (inode_read(newparent, &parent) != VFS_OK)
        return last_error;

    if (parent.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    uint32_t clash;
    if (dir_find(newparent, newname, &clash) == VFS_OK && clash != ino)
        return fail(VFS_EEXIST);
    last_error = VFS_OK;

    vfs_node_t old_parent = find_parent(ino);
    if (old_parent == VFS_INVALID)
        return fail(VFS_EIO);

    char old_name[PFS_NAME_MAX + 1];
    if (entry_name_of((uint32_t)old_parent, ino, old_name, sizeof(old_name)) != VFS_OK)
        return last_error;

    if (dir_remove((uint32_t)old_parent, old_name) != VFS_OK)
        return last_error;

    if (dir_add(newparent, newname, ino) != VFS_OK) {
        (void)dir_add((uint32_t)old_parent, old_name, ino);
        return last_error;
    }

    return VFS_OK;
}

static int rename_node(uint32_t ino, const char *newname)
{
    vfs_node_t parent = find_parent(ino);

    if (parent == VFS_INVALID)
        return fail(VFS_EIO);

    return move_node(ino, (uint32_t)parent, newname);
}

static int read_node(uint32_t ino, uint32_t offset, void *buffer, uint32_t length)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);

    struct pfs_inode node;
    if (inode_read(ino, &node) != VFS_OK)
        return last_error;

    if (node.type != PFS_TYPE_FILE)
        return fail(VFS_EISDIR);

    if (offset >= node.size || length == 0) {
        last_error = VFS_OK;
        return VFS_OK;
    }

    if (length > node.size - offset)
        length = node.size - offset;

    uint8_t *out = buffer;
    uint32_t done = 0;

    while (done < length) {
        uint32_t position = offset + done;
        uint32_t index = position / PFS_SECTOR_SIZE;
        uint32_t inner = position % PFS_SECTOR_SIZE;
        uint32_t chunk = PFS_SECTOR_SIZE - inner;

        if (chunk > length - done)
            chunk = length - done;

        if (index >= PFS_DIRECT_BLOCKS || node.blocks[index] == 0)
            return fail(VFS_EIO);

        uint8_t sector[PFS_SECTOR_SIZE];
        if (read_sector(node.blocks[index], sector) != VFS_OK)
            return fail(VFS_EIO);

        bytes_copy(out + done, sector + inner, chunk);
        done += chunk;
    }

    last_error = VFS_OK;
    return VFS_OK;
}

static void rollback_blocks(const uint32_t *blocks, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++)
        (void)free_block(blocks[i]);
}

static int write_node(uint32_t ino, uint32_t offset, const void *buffer,
                      uint32_t length)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);

    if (device_read_only())
        return fail(VFS_EPERM);

    struct pfs_inode node;
    if (inode_read(ino, &node) != VFS_OK)
        return last_error;

    if (node.type != PFS_TYPE_FILE)
        return fail(VFS_EISDIR);

    if (length == 0) {
        last_error = VFS_OK;
        return VFS_OK;
    }

    if (offset > PFS_MAX_FILE_SIZE || length > PFS_MAX_FILE_SIZE - offset)
        return fail(VFS_EFBIG);

    const uint8_t *in = buffer;
    uint32_t done = 0;
    bool inode_dirty = false;
    uint32_t fresh[PFS_DIRECT_BLOCKS];
    uint32_t fresh_count = 0;

    while (done < length) {
        uint32_t position = offset + done;
        uint32_t index = position / PFS_SECTOR_SIZE;
        uint32_t inner = position % PFS_SECTOR_SIZE;
        uint32_t chunk = PFS_SECTOR_SIZE - inner;

        if (chunk > length - done)
            chunk = length - done;

        if (node.blocks[index] == 0) {
            uint32_t lba;

            if (alloc_block(&lba) != VFS_OK) {
                rollback_blocks(fresh, fresh_count);
                return last_error;
            }

            node.blocks[index] = lba;
            fresh[fresh_count++] = lba;
            inode_dirty = true;
        }

        if (inner == 0 && chunk == PFS_SECTOR_SIZE) {
            if (write_sector(node.blocks[index], in + done) != VFS_OK) {
                rollback_blocks(fresh, fresh_count);
                return fail(VFS_EIO);
            }
        } else {
            uint8_t sector[PFS_SECTOR_SIZE];

            if (read_sector(node.blocks[index], sector) != VFS_OK) {
                rollback_blocks(fresh, fresh_count);
                return fail(VFS_EIO);
            }

            bytes_copy(sector + inner, in + done, chunk);

            if (write_sector(node.blocks[index], sector) != VFS_OK) {
                rollback_blocks(fresh, fresh_count);
                return fail(VFS_EIO);
            }
        }

        done += chunk;
    }

    if (offset + length > node.size) {
        node.size = offset + length;
        inode_dirty = true;
    }

    if (inode_dirty && inode_write(ino, &node) != VFS_OK) {
        rollback_blocks(fresh, fresh_count);
        return last_error;
    }

    last_error = VFS_OK;
    return VFS_OK;
}

static uint32_t count_free_blocks(void)
{
    uint32_t free_blocks = 0;

    for (uint32_t index = 0; index < data_blocks; index++) {
        if (!block_used(index))
            free_blocks++;
    }

    return free_blocks;
}

static uint32_t superblock_checksum(const struct pfs_superblock *sb)
{
    const uint8_t *bytes = (const uint8_t *)sb;
    uint32_t sum = 0;

    for (size_t i = 0; i < offsetof(struct pfs_superblock, checksum); i++)
        sum += bytes[i];

    return sum;
}

int pfs_format(struct block_device *dev)
{
    mounted = false;
    last_error = VFS_OK;

    if (dev == 0 || dev->sector_size != PFS_SECTOR_SIZE)
        return fail(VFS_EINVAL);

    if (dev->sector_count < PFS_MIN_SECTORS)
        return fail(VFS_ENOSPC);

    if (dev->sector_count > PFS_MAX_SECTORS)
        return fail(VFS_EINVAL);

    if (dev->read_only)
        return fail(VFS_EPERM);

    int index = block_register(dev);
    if (index < 0)
        return fail(VFS_EIO);

    device_index = index;

    uint8_t zero[PFS_SECTOR_SIZE];
    bytes_zero(zero, sizeof(zero));

    for (uint32_t lba = 0; lba < PFS_DATA_LBA; lba++) {
        if (write_sector(lba, zero) != VFS_OK)
            return fail(VFS_EIO);
    }

    struct pfs_superblock sb;
    bytes_zero(&sb, sizeof(sb));
    bytes_copy(sb.magic, PFS_MAGIC, 8);
    sb.version = PFS_VERSION;
    sb.sector_size = PFS_SECTOR_SIZE;
    sb.total_sectors = dev->sector_count;
    sb.inode_count = PFS_MAX_INODES;
    sb.inode_bitmap_lba = PFS_INODE_BITMAP_LBA;
    sb.block_bitmap_lba = PFS_BLOCK_BITMAP_LBA;
    sb.block_bitmap_sectors = PFS_BLOCK_BITMAP_SECTORS;
    sb.inode_table_lba = PFS_INODE_TABLE_LBA;
    sb.inode_table_sectors = PFS_INODE_TABLE_SECTORS;
    sb.data_lba = PFS_DATA_LBA;
    sb.root_inode = PFS_ROOT_INODE;
    sb.checksum = superblock_checksum(&sb);

    if (write_sector(0, &sb) != VFS_OK)
        return fail(VFS_EIO);

    struct pfs_inode root;
    bytes_zero(&root, sizeof(root));
    root.type = PFS_TYPE_DIR;

    if (inode_write(PFS_ROOT_INODE, &root) != VFS_OK)
        return fail(VFS_EIO);

    bytes_zero(inode_bitmap, sizeof(inode_bitmap));
    inode_bitmap[0] = 0x01;
    if (write_inode_bitmap() != VFS_OK)
        return fail(VFS_EIO);

    bytes_zero(block_bitmap, sizeof(block_bitmap));
    if (write_block_bitmap() != VFS_OK)
        return fail(VFS_EIO);

    if (block_flush(device_index) != BLOCK_OK)
        return fail(VFS_EIO);

    return pfs_mount(dev);
}

int pfs_probe(struct block_device *dev)
{
    if (dev == 0 || dev->read == 0 || dev->sector_size != PFS_SECTOR_SIZE)
        return VFS_EINVAL;

    struct pfs_superblock sb;

    if (dev->read(dev, 0, &sb, 1) != BLOCK_OK)
        return VFS_EIO;

    if (!bytes_equal(sb.magic, PFS_MAGIC, 8))
        return VFS_ENOTFORMATTED;

    if (sb.version != PFS_VERSION || sb.sector_size != PFS_SECTOR_SIZE)
        return VFS_ENOTFORMATTED;

    if (sb.checksum != superblock_checksum(&sb))
        return VFS_ENOTFORMATTED;

    if (sb.total_sectors != dev->sector_count ||
        sb.total_sectors < PFS_MIN_SECTORS ||
        sb.total_sectors > PFS_MAX_SECTORS)
        return VFS_ENOTFORMATTED;

    return VFS_OK;
}

int pfs_mount(struct block_device *dev)
{
    mounted = false;
    last_error = VFS_OK;

    if (dev == 0 || dev->sector_size != PFS_SECTOR_SIZE)
        return fail(VFS_EINVAL);

    int index = block_register(dev);
    if (index < 0)
        return fail(VFS_EIO);

    device_index = index;

    struct pfs_superblock sb;
    if (read_sector(0, &sb) != VFS_OK)
        return fail(VFS_EIO);

    if (!bytes_equal(sb.magic, PFS_MAGIC, 8))
        return fail(VFS_ENOTFORMATTED);

    if (sb.version != PFS_VERSION || sb.sector_size != PFS_SECTOR_SIZE)
        return fail(VFS_ENOTFORMATTED);

    if (sb.checksum != superblock_checksum(&sb))
        return fail(VFS_ENOTFORMATTED);

    if (sb.total_sectors != dev->sector_count ||
        sb.total_sectors < PFS_MIN_SECTORS ||
        sb.total_sectors > PFS_MAX_SECTORS)
        return fail(VFS_ENOTFORMATTED);

    if (sb.inode_count != PFS_MAX_INODES ||
        sb.inode_bitmap_lba != PFS_INODE_BITMAP_LBA ||
        sb.block_bitmap_lba != PFS_BLOCK_BITMAP_LBA ||
        sb.block_bitmap_sectors != PFS_BLOCK_BITMAP_SECTORS ||
        sb.inode_table_lba != PFS_INODE_TABLE_LBA ||
        sb.inode_table_sectors != PFS_INODE_TABLE_SECTORS ||
        sb.data_lba != PFS_DATA_LBA ||
        sb.root_inode != PFS_ROOT_INODE)
        return fail(VFS_ENOTFORMATTED);

    data_blocks = sb.total_sectors - PFS_DATA_LBA;

    if (data_blocks == 0 || data_blocks > PFS_MAX_DATA_BLOCKS)
        return fail(VFS_ENOTFORMATTED);

    if (read_sector(PFS_INODE_BITMAP_LBA, inode_bitmap) != VFS_OK)
        return fail(VFS_EIO);

    if (block_read(device_index, PFS_BLOCK_BITMAP_LBA, block_bitmap,
                   PFS_BLOCK_BITMAP_SECTORS) != BLOCK_OK)
        return fail(VFS_EIO);

    if (!inode_used(PFS_ROOT_INODE))
        return fail(VFS_ENOTFORMATTED);

    struct pfs_inode root;
    if (inode_read(PFS_ROOT_INODE, &root) != VFS_OK)
        return fail(VFS_EIO);

    if (root.type != PFS_TYPE_DIR || root.size > PFS_MAX_FILE_SIZE ||
        (root.size % PFS_SECTOR_SIZE) != 0)
        return fail(VFS_ENOTFORMATTED);

    super = sb;
    mounted = true;
    last_error = VFS_OK;
    return VFS_OK;
}

bool pfs_mounted(void)
{
    return mounted;
}

uint32_t pfs_free_bytes(void)
{
    if (!mounted)
        return 0;
    return count_free_blocks() * PFS_SECTOR_SIZE;
}

uint32_t pfs_total_bytes(void)
{
    if (!mounted)
        return 0;
    return data_blocks * PFS_SECTOR_SIZE;
}

int pfs_check(struct pfs_info *info)
{
    uint32_t problems = 0;
    uint32_t used_inodes = 0;

    if (info != 0)
        bytes_zero(info, sizeof(*info));

    if (!mounted)
        return fail(VFS_ENOTFORMATTED);

    bytes_zero(seen_blocks, sizeof(seen_blocks));
    for (uint32_t i = 0; i < PFS_MAX_INODES; i++)
        inode_refs[i] = 0;

    for (uint32_t ino = 0; ino < PFS_MAX_INODES; ino++) {
        if (!inode_used(ino))
            continue;

        used_inodes++;

        struct pfs_inode node;
        if (inode_read(ino, &node) != VFS_OK) {
            problems++;
            continue;
        }

        if (node.type != PFS_TYPE_FILE && node.type != PFS_TYPE_DIR) {
            problems++;
            continue;
        }

        if (node.size > PFS_MAX_FILE_SIZE)
            problems++;

        if (node.type == PFS_TYPE_DIR && (node.size % PFS_SECTOR_SIZE) != 0)
            problems++;

        uint32_t needed = inode_blocks_used(&node);
        if (needed > PFS_DIRECT_BLOCKS)
            needed = PFS_DIRECT_BLOCKS;

        for (uint32_t b = 0; b < PFS_DIRECT_BLOCKS; b++) {
            if (b >= needed) {
                if (node.blocks[b] != 0)
                    problems++;
                continue;
            }

            uint32_t lba = node.blocks[b];
            if (lba < PFS_DATA_LBA || lba >= PFS_DATA_LBA + data_blocks) {
                problems++;
                continue;
            }

            uint32_t index = lba - PFS_DATA_LBA;
            if (!block_used(index))
                problems++;
            if (seen_blocks[index])
                problems++;            /* block claimed twice */
            seen_blocks[index] = 1;
        }

        if (node.type != PFS_TYPE_DIR)
            continue;

        uint32_t entries = 0;

        for (uint32_t b = 0; b < needed; b++) {
            uint8_t sector[PFS_SECTOR_SIZE];

            if (read_sector(node.blocks[b], sector) != VFS_OK) {
                problems++;
                continue;
            }

            for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
                const struct pfs_dirent *entry =
                    (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

                if (entry->name[0] == '\0')
                    continue;

                bool terminated = false;
                size_t length = 0;
                for (size_t k = 0; k < PFS_NAME_MAX; k++) {
                    if (entry->name[k] == '\0') {
                        terminated = true;
                        break;
                    }
                    length++;
                }

                if (!terminated || length == 0 || !name_valid(entry->name)) {
                    problems++;
                    continue;
                }

                if (entry->inode == 0 || entry->inode >= PFS_MAX_INODES) {
                    problems++;
                    continue;
                }

                if (!inode_used(entry->inode))
                    problems++;

                inode_refs[entry->inode]++;

                if (entries < PFS_MAX_ENTRIES) {
                    bytes_zero(dir_names[entries].name, PFS_NAME_MAX);
                    bytes_copy(dir_names[entries].name, entry->name, length);
                    dir_names[entries].inode = entry->inode;
                    entries++;
                }
            }
        }

        for (uint32_t i = 0; i < entries; i++) {
            for (uint32_t j = i + 1; j < entries; j++) {
                if (ascii_strieq(dir_names[i].name, dir_names[j].name))
                    problems++;
            }
        }
    }

    for (uint32_t ino = 1; ino < PFS_MAX_INODES; ino++) {
        if (inode_used(ino) && inode_refs[ino] != 1)
            problems++;                /* orphaned or multiply linked */
    }

    if (inode_refs[PFS_ROOT_INODE] != 0)
        problems++;

    for (uint32_t index = 0; index < data_blocks; index++) {
        if (block_used(index) && !seen_blocks[index])
            problems++;                /* leaked block */
    }

    if (info != 0) {
        info->total_sectors = super.total_sectors;
        info->data_blocks = data_blocks;
        info->free_blocks = count_free_blocks();
        info->used_inodes = used_inodes;
        info->problems = problems;
    }

    if (problems != 0)
        return fail(VFS_EIO);

    last_error = VFS_OK;
    return VFS_OK;
}

/* ---- VFS backend ---- */

static vfs_node_t pfs_vfs_root(void)
{
    return mounted ? (vfs_node_t)PFS_ROOT_INODE : VFS_INVALID;
}

static vfs_node_t pfs_vfs_lookup(vfs_node_t dir, const char *name)
{
    uint32_t found;

    if (!mounted || dir < 0 || dir >= (vfs_node_t)PFS_MAX_INODES || name == 0)
        return VFS_INVALID;

    if (dir_find((uint32_t)dir, name, &found) != VFS_OK)
        return VFS_INVALID;

    return (vfs_node_t)found;
}

static vfs_node_t pfs_vfs_parent(vfs_node_t node)
{
    if (!mounted || node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return VFS_INVALID;

    if (node == (vfs_node_t)PFS_ROOT_INODE)
        return VFS_INVALID;

    return find_parent((uint32_t)node);
}

static vfs_node_t pfs_vfs_first_child(vfs_node_t dir)
{
    struct pfs_inode node;

    if (!mounted || dir < 0 || dir >= (vfs_node_t)PFS_MAX_INODES)
        return VFS_INVALID;

    if (inode_read((uint32_t)dir, &node) != VFS_OK || node.type != PFS_TYPE_DIR)
        return VFS_INVALID;

    for (uint32_t b = 0; b < node.size / PFS_SECTOR_SIZE; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(node.blocks[b], sector) != VFS_OK)
            return VFS_INVALID;

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            const struct pfs_dirent *entry =
                (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] != '\0')
                return (vfs_node_t)entry->inode;
        }
    }

    return VFS_INVALID;
}

static vfs_node_t pfs_vfs_next_sibling(vfs_node_t node)
{
    if (!mounted || node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return VFS_INVALID;

    vfs_node_t parent = find_parent((uint32_t)node);
    if (parent == VFS_INVALID)
        return VFS_INVALID;

    struct pfs_inode dir;
    if (inode_read((uint32_t)parent, &dir) != VFS_OK)
        return VFS_INVALID;

    bool seen = false;

    for (uint32_t b = 0; b < dir.size / PFS_SECTOR_SIZE; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(dir.blocks[b], sector) != VFS_OK)
            return VFS_INVALID;

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            const struct pfs_dirent *entry =
                (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] == '\0')
                continue;

            if (seen)
                return (vfs_node_t)entry->inode;

            if (entry->inode == (uint32_t)node)
                seen = true;
        }
    }

    return VFS_INVALID;
}

static const char *pfs_vfs_name(vfs_node_t node)
{
    bytes_zero(name_buffer, sizeof(name_buffer));

    if (!mounted || node <= (vfs_node_t)PFS_ROOT_INODE)
        return name_buffer;

    vfs_node_t parent = find_parent((uint32_t)node);
    if (parent == VFS_INVALID)
        return name_buffer;

    struct pfs_inode dir;
    if (inode_read((uint32_t)parent, &dir) != VFS_OK)
        return name_buffer;

    for (uint32_t b = 0; b < dir.size / PFS_SECTOR_SIZE; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(dir.blocks[b], sector) != VFS_OK)
            return name_buffer;

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            const struct pfs_dirent *entry =
                (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] == '\0' || entry->inode != (uint32_t)node)
                continue;

            bytes_copy(name_buffer, entry->name, PFS_NAME_MAX);
            name_buffer[PFS_NAME_MAX] = '\0';
            return name_buffer;
        }
    }

    return name_buffer;
}

static bool pfs_vfs_is_dir(vfs_node_t node)
{
    struct pfs_inode ino;

    if (!mounted || node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return false;

    if (inode_read((uint32_t)node, &ino) != VFS_OK)
        return false;

    return ino.type == PFS_TYPE_DIR;
}

static uint32_t pfs_vfs_size(vfs_node_t node)
{
    struct pfs_inode ino;

    if (!mounted || node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return 0;

    if (inode_read((uint32_t)node, &ino) != VFS_OK)
        return 0;

    return ino.size;
}

static vfs_node_t pfs_vfs_mkdir(vfs_node_t parent, const char *name)
{
    if (create_node(parent, name, PFS_TYPE_DIR) != VFS_OK)
        return VFS_INVALID;

    uint32_t found;
    if (dir_find((uint32_t)parent, name, &found) != VFS_OK)
        return VFS_INVALID;

    return (vfs_node_t)found;
}

static vfs_node_t pfs_vfs_create(vfs_node_t parent, const char *name, uint32_t size)
{
    (void)size;

    if (create_node(parent, name, PFS_TYPE_FILE) != VFS_OK)
        return VFS_INVALID;

    uint32_t found;
    if (dir_find((uint32_t)parent, name, &found) != VFS_OK)
        return VFS_INVALID;

    return (vfs_node_t)found;
}

static int pfs_vfs_remove(vfs_node_t node)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);
    if (node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);
    if (!inode_used((uint32_t)node))
        return fail(VFS_ENOENT);

    return destroy_node((uint32_t)node, false);
}

static int pfs_vfs_rmdir(vfs_node_t node)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);
    if (node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);
    if (!inode_used((uint32_t)node))
        return fail(VFS_ENOENT);

    if (node == (vfs_node_t)PFS_ROOT_INODE)
        return fail(VFS_EINVAL);

    struct pfs_inode ino;
    if (inode_read((uint32_t)node, &ino) != VFS_OK)
        return last_error;

    if (ino.type != PFS_TYPE_DIR)
        return fail(VFS_ENOTDIR);

    for (uint32_t b = 0; b < ino.size / PFS_SECTOR_SIZE; b++) {
        uint8_t sector[PFS_SECTOR_SIZE];

        if (read_sector(ino.blocks[b], sector) != VFS_OK)
            return fail(VFS_EIO);

        for (uint32_t e = 0; e < PFS_ENTRIES_PER_SECTOR; e++) {
            const struct pfs_dirent *entry =
                (const struct pfs_dirent *)(sector + e * sizeof(struct pfs_dirent));

            if (entry->name[0] != '\0')
                return fail(VFS_ENOTEMPTY);
        }
    }

    return destroy_node((uint32_t)node, true);
}

static int pfs_vfs_rename(vfs_node_t node, const char *newname)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);
    if (node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);
    if (!inode_used((uint32_t)node))
        return fail(VFS_ENOENT);

    return rename_node((uint32_t)node, newname);
}

static int pfs_vfs_move(vfs_node_t node, vfs_node_t newparent, const char *newname)
{
    if (!mounted)
        return fail(VFS_ENOTFORMATTED);

    if (node < 0 || node >= (vfs_node_t)PFS_MAX_INODES ||
        newparent < 0 || newparent >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    if (!inode_used((uint32_t)node) || !inode_used((uint32_t)newparent))
        return fail(VFS_ENOENT);

    return move_node((uint32_t)node, (uint32_t)newparent, newname);
}

static int pfs_vfs_read(vfs_node_t node, uint32_t offset, void *buffer,
                        uint32_t length)
{
    if (node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    return read_node((uint32_t)node, offset, buffer, length);
}

static int pfs_vfs_write(vfs_node_t node, uint32_t offset, const void *buffer,
                         uint32_t length)
{
    if (node < 0 || node >= (vfs_node_t)PFS_MAX_INODES)
        return fail(VFS_EINVAL);

    return write_node((uint32_t)node, offset, buffer, length);
}

static bool pfs_vfs_stats(uint32_t *free_bytes, uint32_t *total_bytes)
{
    if (!mounted)
        return false;

    if (free_bytes != 0)
        *free_bytes = count_free_blocks() * PFS_SECTOR_SIZE;
    if (total_bytes != 0)
        *total_bytes = data_blocks * PFS_SECTOR_SIZE;

    return true;
}

static void pfs_vfs_reset(void)
{
    /* PavanFS contents are managed by format/mount, not by vfs_init. */
}

static int pfs_vfs_last_error(void)
{
    return last_error;
}

static const struct vfs_backend pfs_backend_instance = {
    .label = "PavanFS",
    .root = pfs_vfs_root,
    .lookup = pfs_vfs_lookup,
    .parent = pfs_vfs_parent,
    .first_child = pfs_vfs_first_child,
    .next_sibling = pfs_vfs_next_sibling,
    .name = pfs_vfs_name,
    .is_dir = pfs_vfs_is_dir,
    .size = pfs_vfs_size,
    .mkdir = pfs_vfs_mkdir,
    .create = pfs_vfs_create,
    .remove = pfs_vfs_remove,
    .rmdir = pfs_vfs_rmdir,
    .rename = pfs_vfs_rename,
    .move = pfs_vfs_move,
    .read = pfs_vfs_read,
    .write = pfs_vfs_write,
    .stats = pfs_vfs_stats,
    .reset = pfs_vfs_reset,
    .last_error = pfs_vfs_last_error,
};

const struct vfs_backend *pfs_backend(void)
{
    return &pfs_backend_instance;
}

int pfs_last_error(void)
{
    return last_error;
}
