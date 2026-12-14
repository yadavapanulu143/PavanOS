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
        entry->object = FD_OBJECT_NONE;
        entry->offset = 0;
        entry->cursor = VFS_INVALID;
        return fd;
    }

    return FD_ENOSPC;
}

int fd_alloc_object(struct fd_table *table, int32_t object, uint8_t kind,
                    uint8_t access, uint8_t flags)
{
    if (table == NULL || object < 0 ||
        (kind != FD_KIND_PIPE && kind != FD_KIND_MQ) ||
        (access & (FD_ACCESS_READ | FD_ACCESS_WRITE)) == 0)
        return FD_EINVAL;

    for (int fd = 0; fd < FD_MAX; fd++) {
        struct fd_entry *entry = &table->entries[fd];

        if (entry->used)
            continue;

        entry->used = true;
        entry->kind = kind;
        entry->access = access;
        entry->flags = flags;
        entry->node = VFS_INVALID;
        entry->object = object;
        entry->offset = 0;
        entry->cursor = VFS_INVALID;
        return fd;
    }

    return FD_ENOSPC;
}

int fd_install(struct fd_table *table, int fd, const struct fd_entry *entry)
{
    if (table == NULL || entry == NULL || entry->kind == FD_KIND_NONE ||
        fd < 0 || fd >= FD_MAX || table->entries[fd].used)
        return FD_EINVAL;

    table->entries[fd] = *entry;
    table->entries[fd].used = true;
    return FD_OK;
}

int fd_install_copy(struct fd_table *table, int fd,
                    const struct fd_entry *entry)
{
    if (table == NULL || entry == NULL || entry->kind == FD_KIND_NONE ||
        fd < 0 || fd >= FD_MAX)
        return FD_EINVAL;

    table->entries[fd] = *entry;
    table->entries[fd].used = true;
    return FD_OK;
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
