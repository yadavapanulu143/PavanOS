/* Host tests for the per-process descriptor table (kernel/lib/fdtable.c). */

#include <fdtable.h>

#include <stdio.h>
#include <string.h>
#include <user_abi.h>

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

_Static_assert(sizeof(struct user_stat) == 32, "user_stat ABI size");
_Static_assert(sizeof(struct user_dirent) == 40, "user_dirent ABI size");
_Static_assert(FD_MAX == (int)USER_FD_MAX, "descriptor limit matches the ABI");

static void test_empty(void)
{
    struct fd_table table;

    fd_table_init(&table);
    CHECK(fd_table_used(&table) == 0);
    CHECK(fd_get(&table, 0) == NULL);
    CHECK(fd_get(&table, -1) == NULL);
    CHECK(fd_get(&table, FD_MAX) == NULL);
    CHECK(fd_close(&table, 0) == FD_EBADF);
}

static void test_allocate_and_close(void)
{
    struct fd_table table;

    fd_table_init(&table);

    int first = fd_alloc(&table, 3, FD_KIND_FILE,
                         FD_ACCESS_READ | FD_ACCESS_WRITE, 0);
    int second = fd_alloc(&table, 4, FD_KIND_DIR, FD_ACCESS_READ, 0);

    CHECK(first == 0);
    CHECK(second == 1);
    CHECK(fd_table_used(&table) == 2);

    struct fd_entry *entry = fd_get(&table, first);
    CHECK(entry != NULL);
    CHECK(entry->node == 3);
    CHECK(entry->kind == FD_KIND_FILE);
    CHECK(entry->access == (FD_ACCESS_READ | FD_ACCESS_WRITE));
    CHECK(entry->offset == 0);
    CHECK(entry->cursor == VFS_INVALID);

    entry->offset = 7;
    entry->cursor = 9;

    CHECK(fd_close(&table, first) == FD_OK);
    CHECK(fd_get(&table, first) == NULL);
    CHECK(fd_table_used(&table) == 1);

    int reused = fd_alloc(&table, 5, FD_KIND_FILE, FD_ACCESS_READ,
                          FD_FLAG_APPEND);

    CHECK(reused == first);
    entry = fd_get(&table, reused);
    CHECK(entry != NULL);
    CHECK(entry->node == 5);
    CHECK(entry->offset == 0);
    CHECK(entry->cursor == VFS_INVALID);
    CHECK(entry->flags == FD_FLAG_APPEND);

    CHECK(fd_close(&table, second) == FD_OK);
    CHECK(fd_table_used(&table) == 1);
}

static void test_limits(void)
{
    struct fd_table table;

    fd_table_init(&table);

    for (int i = 0; i < FD_MAX; i++)
        CHECK(fd_alloc(&table, i, FD_KIND_FILE, FD_ACCESS_READ, 0) == i);

    CHECK(fd_table_used(&table) == FD_MAX);
    CHECK(fd_alloc(&table, 99, FD_KIND_FILE, FD_ACCESS_READ, 0) == FD_ENOSPC);

    CHECK(fd_alloc(&table, VFS_INVALID, FD_KIND_FILE, FD_ACCESS_READ, 0) ==
          FD_EINVAL);
    CHECK(fd_alloc(NULL, 1, FD_KIND_FILE, FD_ACCESS_READ, 0) == FD_EINVAL);

    fd_close_all(&table);
    CHECK(fd_table_used(&table) == 0);
    CHECK(fd_get(&table, 0) == NULL);
}

int main(void)
{
    test_empty();
    test_allocate_and_close();
    test_limits();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
