/* Backend-independent path helpers on top of kernel/include/vfs.h. */

#include <vfs.h>

#include <ascii.h>

#define VFS_MAX_DEPTH  16
#define VFS_NAME_MAX   32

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

bool vfs_path_of(vfs_node_t node, char *out, size_t out_size)
{
    const char *parts[VFS_MAX_DEPTH];
    size_t depth = 0;
    vfs_node_t current = node;

    if (out == 0 || out_size < 2 || node == VFS_INVALID)
        return false;

    while (current != vfs_root()) {
        if (depth == VFS_MAX_DEPTH)
            return false;
        parts[depth++] = vfs_name(current);
        current = vfs_parent(current);
        if (current == VFS_INVALID)
            return false;
    }

    size_t length = 0;
    out[length++] = '\\';

    for (size_t i = depth; i > 0; i--) {
        const char *name = parts[i - 1];

        for (size_t k = 0; name[k] != '\0'; k++) {
            if (length + 2 > out_size)
                return false;
            out[length++] = ascii_toupper(name[k]);
        }

        if (i > 1) {
            if (length + 2 > out_size)
                return false;
            out[length++] = '\\';
        }
    }

    out[length] = '\0';
    return true;
}
