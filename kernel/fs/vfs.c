/* VFS dispatcher and backend-independent path helpers. */

#include <vfs.h>

#include <ascii.h>

#define VFS_MAX_DEPTH 16
#define VFS_NAME_MAX  32

static const struct vfs_backend *active;

void vfs_set_backend(const struct vfs_backend *backend)
{
    active = backend;
}

const struct vfs_backend *vfs_backend(void)
{
    return active;
}

const char *vfs_backend_name(void)
{
    return active != 0 ? active->label : "none";
}

void vfs_init(void)
{
    if (active != 0 && active->reset != 0)
        active->reset();
}

int vfs_last_error(void)
{
    if (active != 0 && active->last_error != 0)
        return active->last_error();
    return VFS_EINVAL;
}

const char *vfs_strerror(int error)
{
    switch (error) {
    case VFS_OK:             return "success";
    case VFS_ENOENT:         return "The system cannot find the file specified.";
    case VFS_EEXIST:         return "A subdirectory or file already exists.";
    case VFS_ENOSPC:         return "Insufficient disk space.";
    case VFS_ENOTDIR:        return "The directory name is invalid.";
    case VFS_EISDIR:         return "Access is denied.";
    case VFS_ENOTEMPTY:      return "The directory is not empty.";
    case VFS_EIO:            return "The device reported an I/O error.";
    case VFS_EINVAL:         return "The request is not valid.";
    case VFS_ENAMETOOLONG:   return "The file name is too long.";
    case VFS_EFBIG:          return "The file is too large.";
    case VFS_ENOTSUP:        return "The operation is not supported by this file system.";
    case VFS_ENOTFORMATTED:  return "Drive C: is not formatted. Run FORMAT C: first.";
    default:                 return "Unknown file system error.";
    }
}

vfs_node_t vfs_root(void)
{
    if (active == 0 || active->root == 0)
        return VFS_INVALID;
    return active->root();
}

vfs_node_t vfs_parent(vfs_node_t node)
{
    if (active == 0 || active->parent == 0)
        return VFS_INVALID;
    return active->parent(node);
}

vfs_node_t vfs_first_child(vfs_node_t dir)
{
    if (active == 0 || active->first_child == 0)
        return VFS_INVALID;
    return active->first_child(dir);
}

vfs_node_t vfs_next_sibling(vfs_node_t node)
{
    if (active == 0 || active->next_sibling == 0)
        return VFS_INVALID;
    return active->next_sibling(node);
}

vfs_node_t vfs_lookup(vfs_node_t dir, const char *name)
{
    if (active == 0 || active->lookup == 0)
        return VFS_INVALID;
    return active->lookup(dir, name);
}

vfs_node_t vfs_mkdir(vfs_node_t parent, const char *name)
{
    if (active == 0 || active->mkdir == 0)
        return VFS_INVALID;
    return active->mkdir(parent, name);
}

vfs_node_t vfs_create_file(vfs_node_t parent, const char *name, uint32_t size)
{
    if (active == 0 || active->create == 0)
        return VFS_INVALID;
    return active->create(parent, name, size);
}

const char *vfs_name(vfs_node_t node)
{
    if (active == 0 || active->name == 0)
        return "";
    return active->name(node);
}

bool vfs_is_dir(vfs_node_t node)
{
    if (active == 0 || active->is_dir == 0)
        return false;
    return active->is_dir(node);
}

uint32_t vfs_size(vfs_node_t node)
{
    if (active == 0 || active->size == 0)
        return 0;
    return active->size(node);
}

int vfs_remove(vfs_node_t node)
{
    if (active == 0 || active->remove == 0)
        return VFS_ENOTSUP;
    return active->remove(node);
}

int vfs_rmdir(vfs_node_t node)
{
    if (active == 0 || active->rmdir == 0)
        return VFS_ENOTSUP;
    return active->rmdir(node);
}

int vfs_rename(vfs_node_t node, const char *newname)
{
    if (active == 0 || active->rename == 0)
        return VFS_ENOTSUP;
    return active->rename(node, newname);
}

int vfs_move(vfs_node_t node, vfs_node_t newparent, const char *newname)
{
    if (active == 0 || active->move == 0)
        return VFS_ENOTSUP;
    return active->move(node, newparent, newname);
}

int vfs_read(vfs_node_t node, uint32_t offset, void *buffer, uint32_t length)
{
    if (active == 0 || active->read == 0)
        return VFS_ENOTSUP;
    return active->read(node, offset, buffer, length);
}

int vfs_write(vfs_node_t node, uint32_t offset, const void *buffer, uint32_t length)
{
    if (active == 0 || active->write == 0)
        return VFS_ENOTSUP;
    return active->write(node, offset, buffer, length);
}

bool vfs_stats(uint32_t *free_bytes, uint32_t *total_bytes)
{
    if (active == 0 || active->stats == 0)
        return false;
    return active->stats(free_bytes, total_bytes);
}

static bool is_separator(char c)
{
    return c == '\\' || c == '/';
}

vfs_node_t vfs_walk(vfs_node_t start, const char *path)
{
    const char *p = path != 0 ? path : "";
    vfs_node_t current = start;

    if (current == VFS_INVALID)
        return VFS_INVALID;

    if (p[0] != '\0' && p[1] == ':')
        p += 2;

    if (is_separator(*p))
        current = vfs_root();

    while (*p != '\0') {
        while (is_separator(*p))
            p++;

        if (*p == '\0')
            break;

        const char *begin = p;
        while (*p != '\0' && !is_separator(*p))
            p++;

        size_t length = (size_t)(p - begin);

        if (length == 1 && begin[0] == '.')
            continue;

        if (length == 2 && begin[0] == '.' && begin[1] == '.') {
            current = vfs_parent(current);
            if (current == VFS_INVALID)
                return VFS_INVALID;
            continue;
        }

        if (!vfs_is_dir(current) || length >= VFS_NAME_MAX)
            return VFS_INVALID;

        char name[VFS_NAME_MAX];
        for (size_t i = 0; i < length; i++)
            name[i] = begin[i];
        name[length] = '\0';

        current = vfs_lookup(current, name);
        if (current == VFS_INVALID)
            return VFS_INVALID;
    }

    return current;
}

/* Append "\\NAME" to out, adding the separator only when one is missing. */
static bool append_name(char *out, size_t out_size, size_t *used, const char *name)
{
    if (*used > 0 && out[*used - 1] != '\\') {
        if (*used + 2 > out_size)
            return false;
        out[(*used)++] = '\\';
    }

    for (size_t i = 0; name[i] != '\0'; i++) {
        if (*used + 2 > out_size)
            return false;
        out[(*used)++] = ascii_toupper(name[i]);
    }

    out[*used] = '\0';
    return true;
}

/* Append the path of node (relative to the root) to out. */
static bool append_path(vfs_node_t node, char *out, size_t out_size, size_t *used,
                        unsigned depth)
{
    if (node == vfs_root())
        return true;

    if (depth == 0)
        return false;

    vfs_node_t parent = vfs_parent(node);
    if (parent == VFS_INVALID)
        return false;

    if (!append_path(parent, out, out_size, used, depth - 1))
        return false;

    return append_name(out, out_size, used, vfs_name(node));
}

bool vfs_path_of(vfs_node_t node, char *out, size_t out_size)
{
    size_t used = 0;

    if (out == 0 || out_size < 2 || node == VFS_INVALID)
        return false;

    out[used++] = '\\';
    out[used] = '\0';

    if (node == vfs_root())
        return true;

    vfs_node_t parent = vfs_parent(node);
    if (parent == VFS_INVALID)
        return false;

    if (!append_path(parent, out, out_size, &used, VFS_MAX_DEPTH))
        return false;

    return append_name(out, out_size, &used, vfs_name(node));
}
