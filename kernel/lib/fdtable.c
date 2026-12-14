/* Per-process file descriptor table (pure, host tested). */

#include <fdtable.h>

#include <kstring.h>

void fd_table_init(struct fd_table *table)
{
    if (table == NULL)
        return;

    memset(table, 0, sizeof(*table));
}

int fd_alloc(struct fd_table *table, vfs_node_t node, uint8_t kind,
             uint8_t access, uint8_t flags)
{
    if (table == NULL || node == VFS_INVALID || kind == FD_KIND_NONE)
        return FD_EINVAL;

    for (int fd = 0; fd < FD_MAX; fd++) {
        struct fd_entry *entry = &table->entries[fd];

        if (entry->used)
            continue;

        entry->used = true;
        entry->kind = kind;
        entry->access = access;
        entry->flags = flags;
        entry->node = node;
        entry->offset = 0;
        entry->cursor = VFS_INVALID;
        return fd;
    }

    return FD_ENOSPC;
}

struct fd_entry *fd_get(struct fd_table *table, int fd)
{
    if (table == NULL || fd < 0 || fd >= FD_MAX)
        return NULL;

    struct fd_entry *entry = &table->entries[fd];

    return entry->used ? entry : NULL;
}

const struct fd_entry *fd_get_const(const struct fd_table *table, int fd)
{
    if (table == NULL || fd < 0 || fd >= FD_MAX)
        return NULL;

    const struct fd_entry *entry = &table->entries[fd];

    return entry->used ? entry : NULL;
}

int fd_close(struct fd_table *table, int fd)
{
    if (table == NULL || fd < 0 || fd >= FD_MAX || !table->entries[fd].used)
        return FD_EBADF;

    memset(&table->entries[fd], 0, sizeof(table->entries[fd]));
    return FD_OK;
}

void fd_close_all(struct fd_table *table)
{
    fd_table_init(table);
}

uint32_t fd_table_used(const struct fd_table *table)
{
    uint32_t used = 0;

    if (table == NULL)
        return 0;

    for (int fd = 0; fd < FD_MAX; fd++) {
        if (table->entries[fd].used)
            used++;
    }

    return used;
}
