/*
 * In-memory file system backend.
 *
 * This is deliberately a fixed-size tree in kernel memory: no disk driver, no
 * persistence, no allocation. Replace this file with a block-device backend
 * that implements kernel/include/vfs.h when real storage arrives.
 */

#include <vfs.h>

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
static int32_t root_index = VFS_INVALID;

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

static int32_t create_node(int32_t parent, const char *name, bool is_dir,
                           uint32_t size)
{
    if (!valid(parent) || !nodes[parent].is_dir || !valid_name(name))
        return VFS_INVALID;

    if (vfs_lookup(parent, name) != VFS_INVALID)
        return VFS_INVALID;

    int32_t node = allocate();
    if (node == VFS_INVALID)
        return VFS_INVALID;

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

    return node;
}

void vfs_init(void)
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

    vfs_node_t windows = vfs_mkdir(root_index, "WINDOWS");
    vfs_mkdir(windows, "SYSTEM32");
    vfs_node_t docs = vfs_mkdir(root_index, "DOCS");
    vfs_create_file(docs, "NOTES.TXT", 128);
    vfs_mkdir(root_index, "TEMP");
    vfs_create_file(root_index, "README.TXT", 512);
    vfs_create_file(root_index, "AUTOEXEC.BAT", 96);
}

vfs_node_t vfs_root(void)
{
    return root_index;
}

vfs_node_t vfs_parent(vfs_node_t node)
{
    if (!valid(node))
        return VFS_INVALID;
    return nodes[node].parent;
}

vfs_node_t vfs_first_child(vfs_node_t dir)
{
    if (!valid(dir) || !nodes[dir].is_dir)
        return VFS_INVALID;
    return nodes[dir].first_child;
}

vfs_node_t vfs_next_sibling(vfs_node_t node)
{
    if (!valid(node))
        return VFS_INVALID;
    return nodes[node].next_sibling;
}

vfs_node_t vfs_lookup(vfs_node_t dir, const char *name)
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

vfs_node_t vfs_mkdir(vfs_node_t parent, const char *name)
{
    return create_node(parent, name, true, 0);
}

vfs_node_t vfs_create_file(vfs_node_t parent, const char *name, uint32_t size)
{
    return create_node(parent, name, false, size);
}

const char *vfs_name(vfs_node_t node)
{
    if (!valid(node))
        return "";
    return nodes[node].name;
}

bool vfs_is_dir(vfs_node_t node)
{
    return valid(node) && nodes[node].is_dir;
}

uint32_t vfs_size(vfs_node_t node)
{
    if (!valid(node))
        return 0;
    return nodes[node].size;
}
