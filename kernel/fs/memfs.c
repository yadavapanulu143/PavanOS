/*
 * In-memory file system backend.
 *
 * Metadata only: there is no file content storage here. It is kept as a test
 * backend and as the fallback when the machine has no ATA disk, so the shell
 * still runs (DIR, CD, MD, RD, REN work; TYPE/COPY report "not supported").
 * Normal operation uses PavanFS on disk (kernel/fs/pfs.c).
 */

#include <memfs.h>

#include <ascii.h>

#define MEMFS_MAX_NODES 64
#define MEMFS_NAME_MAX  32

struct memfs_node {
    bool used;
    bool is_dir;
    char name[MEMFS_NAME_MAX];
    int32_t parent;
    int32_t first_child;
    int32_t next_sibling;
    uint32_t size;
};

static struct memfs_node nodes[MEMFS_MAX_NODES];

static vfs_node_t memfs_lookup(vfs_node_t dir, const char *name);
static vfs_node_t memfs_mkdir(vfs_node_t parent, const char *name);
static vfs_node_t memfs_create(vfs_node_t parent, const char *name, uint32_t size);
static int32_t root_index = VFS_INVALID;
static int last_error = VFS_OK;

static bool valid(vfs_node_t node)
{
    return node >= 0 && node < MEMFS_MAX_NODES && nodes[node].used;
}

static bool valid_name(const char *name)
{
    size_t length = 0;

    if (name == 0 || name[0] == '\0')
        return false;

    while (name[length] != '\0') {
        char c = name[length];

        if (c == '\\' || c == '/')
            return false;
        if (length + 1 >= MEMFS_NAME_MAX)
            return false;
        length++;
    }

    if (ascii_strieq(name, ".") || ascii_strieq(name, ".."))
        return false;

    return true;
}

static int32_t allocate(void)
{
    for (int32_t i = 0; i < MEMFS_MAX_NODES; i++) {
        if (!nodes[i].used) {
            nodes[i].used = true;
            nodes[i].is_dir = false;
            nodes[i].name[0] = '\0';
            nodes[i].parent = VFS_INVALID;
            nodes[i].first_child = VFS_INVALID;
            nodes[i].next_sibling = VFS_INVALID;
            nodes[i].size = 0;
            return i;
        }
    }

    return VFS_INVALID;
}

static void unlink_from_parent(int32_t node)
{
    int32_t parent = nodes[node].parent;

    if (parent == VFS_INVALID)
        return;

    if (nodes[parent].first_child == node) {
        nodes[parent].first_child = nodes[node].next_sibling;
        return;
    }

    for (int32_t child = nodes[parent].first_child; child != VFS_INVALID;
         child = nodes[child].next_sibling) {
        if (nodes[child].next_sibling == node) {
            nodes[child].next_sibling = nodes[node].next_sibling;
            return;
        }
    }
}

static int32_t create_node(int32_t parent, const char *name, bool is_dir,
                           uint32_t size)
{
    if (!valid(parent) || !nodes[parent].is_dir || !valid_name(name)) {
        last_error = valid(parent) ? VFS_EINVAL : VFS_ENOENT;
        return VFS_INVALID;
    }

    if (memfs_lookup(parent, name) != VFS_INVALID) {
        last_error = VFS_EEXIST;
        return VFS_INVALID;
    }

    int32_t node = allocate();
    if (node == VFS_INVALID) {
        last_error = VFS_ENOSPC;
        return VFS_INVALID;
    }

    ascii_upper_copy(nodes[node].name, MEMFS_NAME_MAX, name);
    nodes[node].parent = parent;
    nodes[node].is_dir = is_dir;
    nodes[node].size = is_dir ? 0 : size;

    if (nodes[parent].first_child == VFS_INVALID) {
        nodes[parent].first_child = node;
    } else {
        int32_t sibling = nodes[parent].first_child;
        while (nodes[sibling].next_sibling != VFS_INVALID)
            sibling = nodes[sibling].next_sibling;
        nodes[sibling].next_sibling = node;
    }

    last_error = VFS_OK;
    return node;
}

static void memfs_reset(void)
{
    for (int32_t i = 0; i < MEMFS_MAX_NODES; i++) {
        nodes[i].used = false;
        nodes[i].is_dir = false;
        nodes[i].name[0] = '\0';
        nodes[i].parent = VFS_INVALID;
        nodes[i].first_child = VFS_INVALID;
        nodes[i].next_sibling = VFS_INVALID;
        nodes[i].size = 0;
    }

    root_index = allocate();
    nodes[root_index].is_dir = true;

    vfs_node_t windows = memfs_mkdir(root_index, "WINDOWS");
    memfs_mkdir(windows, "SYSTEM32");
    vfs_node_t docs = memfs_mkdir(root_index, "DOCS");
    memfs_create(root_index, "README.TXT", 512);
    memfs_create(root_index, "AUTOEXEC.BAT", 96);
    memfs_create(docs, "NOTES.TXT", 128);
    memfs_mkdir(root_index, "TEMP");

    last_error = VFS_OK;
}

static vfs_node_t memfs_root(void)
{
    return root_index;
}

static vfs_node_t memfs_parent(vfs_node_t node)
{
    if (!valid(node))
        return VFS_INVALID;
    return nodes[node].parent;
}

static vfs_node_t memfs_first_child(vfs_node_t dir)
{
    if (!valid(dir) || !nodes[dir].is_dir)
        return VFS_INVALID;
    return nodes[dir].first_child;
}

static vfs_node_t memfs_next_sibling(vfs_node_t node)
{
    if (!valid(node))
        return VFS_INVALID;
    return nodes[node].next_sibling;
}

static vfs_node_t memfs_lookup(vfs_node_t dir, const char *name)
{
    if (!valid(dir) || !nodes[dir].is_dir || name == 0)
        return VFS_INVALID;

    for (int32_t child = nodes[dir].first_child; child != VFS_INVALID;
         child = nodes[child].next_sibling) {
        if (ascii_strieq(nodes[child].name, name))
            return child;
    }

    return VFS_INVALID;
}

static vfs_node_t memfs_mkdir(vfs_node_t parent, const char *name)
{
    return create_node(parent, name, true, 0);
}

static vfs_node_t memfs_create(vfs_node_t parent, const char *name, uint32_t size)
{
    return create_node(parent, name, false, size);
}

static const char *memfs_name(vfs_node_t node)
{
    if (!valid(node))
        return "";
    return nodes[node].name;
}

static bool memfs_is_dir(vfs_node_t node)
{
    return valid(node) && nodes[node].is_dir;
}

static uint32_t memfs_size(vfs_node_t node)
{
    if (!valid(node))
        return 0;
    return nodes[node].size;
}

static int memfs_remove(vfs_node_t node)
{
    if (!valid(node)) {
        last_error = VFS_ENOENT;
        return VFS_ENOENT;
    }

    if (nodes[node].is_dir) {
        last_error = VFS_EISDIR;
        return VFS_EISDIR;
    }

    if (node == root_index) {
        last_error = VFS_EINVAL;
        return VFS_EINVAL;
    }

    unlink_from_parent(node);
    nodes[node].used = false;
    last_error = VFS_OK;
    return VFS_OK;
}

static int memfs_rmdir(vfs_node_t node)
{
    if (!valid(node)) {
        last_error = VFS_ENOENT;
        return VFS_ENOENT;
    }

    if (!nodes[node].is_dir) {
        last_error = VFS_ENOTDIR;
        return VFS_ENOTDIR;
    }

    if (node == root_index) {
        last_error = VFS_EINVAL;
        return VFS_EINVAL;
    }

    if (nodes[node].first_child != VFS_INVALID) {
        last_error = VFS_ENOTEMPTY;
        return VFS_ENOTEMPTY;
    }

    unlink_from_parent(node);
    nodes[node].used = false;
    last_error = VFS_OK;
    return VFS_OK;
}

static int memfs_rename(vfs_node_t node, const char *newname)
{
    if (!valid(node)) {
        last_error = VFS_ENOENT;
        return VFS_ENOENT;
    }

    if (!valid_name(newname)) {
        last_error = VFS_EINVAL;
        return VFS_EINVAL;
    }

    vfs_node_t parent = nodes[node].parent;
    vfs_node_t clash = memfs_lookup(parent, newname);

    if (clash != VFS_INVALID && clash != node) {
        last_error = VFS_EEXIST;
        return VFS_EEXIST;
    }

    ascii_upper_copy(nodes[node].name, MEMFS_NAME_MAX, newname);
    last_error = VFS_OK;
    return VFS_OK;
}

static int memfs_move(vfs_node_t node, vfs_node_t newparent, const char *newname)
{
    if (!valid(node)) {
        last_error = VFS_ENOENT;
        return VFS_ENOENT;
    }

    if (!valid(newparent) || !nodes[newparent].is_dir) {
        last_error = VFS_ENOTDIR;
        return VFS_ENOTDIR;
    }

    if (!valid_name(newname)) {
        last_error = VFS_EINVAL;
        return VFS_EINVAL;
    }

    if (node == root_index) {
        last_error = VFS_EINVAL;
        return VFS_EINVAL;
    }

    vfs_node_t clash = memfs_lookup(newparent, newname);
    if (clash != VFS_INVALID && clash != node) {
        last_error = VFS_EEXIST;
        return VFS_EEXIST;
    }

    unlink_from_parent(node);
    ascii_upper_copy(nodes[node].name, MEMFS_NAME_MAX, newname);
    nodes[node].parent = newparent;
    nodes[node].next_sibling = VFS_INVALID;

    if (nodes[newparent].first_child == VFS_INVALID) {
        nodes[newparent].first_child = node;
    } else {
        int32_t sibling = nodes[newparent].first_child;
        while (nodes[sibling].next_sibling != VFS_INVALID)
            sibling = nodes[sibling].next_sibling;
        nodes[sibling].next_sibling = node;
    }

    last_error = VFS_OK;
    return VFS_OK;
}

static int memfs_read(vfs_node_t node, uint32_t offset, void *buffer,
                      uint32_t length)
{
    (void)node;
    (void)offset;
    (void)buffer;
    (void)length;
    last_error = VFS_ENOTSUP;
    return VFS_ENOTSUP;
}

static int memfs_write(vfs_node_t node, uint32_t offset, const void *buffer,
                       uint32_t length)
{
    (void)node;
    (void)offset;
    (void)buffer;
    (void)length;
    last_error = VFS_ENOTSUP;
    return VFS_ENOTSUP;
}

static bool memfs_stats(uint32_t *free_bytes, uint32_t *total_bytes)
{
    (void)free_bytes;
    (void)total_bytes;
    return false;
}

static int memfs_last_error(void)
{
    return last_error;
}

const struct vfs_backend memfs_backend = {
    .label = "memfs (in-memory)",
    .root = memfs_root,
    .lookup = memfs_lookup,
    .parent = memfs_parent,
    .first_child = memfs_first_child,
    .next_sibling = memfs_next_sibling,
    .name = memfs_name,
    .is_dir = memfs_is_dir,
    .size = memfs_size,
    .mkdir = memfs_mkdir,
    .create = memfs_create,
    .remove = memfs_remove,
    .rmdir = memfs_rmdir,
    .rename = memfs_rename,
    .move = memfs_move,
    .read = memfs_read,
    .write = memfs_write,
    .stats = memfs_stats,
    .reset = memfs_reset,
    .last_error = memfs_last_error,
};
