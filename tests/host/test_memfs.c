/* Host-side unit tests for the in-memory file system backend. */

#include <memfs.h>
#include <vfs.h>

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define EXPECT(cond, message)                                  \
    do {                                                       \
        checks++;                                              \
        if (!(cond)) {                                         \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, message); \
            failures++;                                        \
        }                                                      \
    } while (0)

static void test_sample_tree(void)
{
    vfs_init();

    vfs_node_t root = vfs_root();
    EXPECT(root != VFS_INVALID, "root exists");
    EXPECT(vfs_is_dir(root), "root is a directory");
    EXPECT(strcmp(vfs_name(root), "") == 0, "root name is empty");
    EXPECT(vfs_parent(root) == VFS_INVALID, "root has no parent");

    vfs_node_t windows = vfs_lookup(root, "WINDOWS");
    EXPECT(windows != VFS_INVALID, "WINDOWS exists");
    EXPECT(vfs_is_dir(windows), "WINDOWS is a directory");
    EXPECT(vfs_lookup(root, "windows") == windows, "lookup is case-insensitive");

    vfs_node_t system32 = vfs_lookup(windows, "SYSTEM32");
    EXPECT(system32 != VFS_INVALID, "SYSTEM32 exists");
    EXPECT(vfs_parent(system32) == windows, "SYSTEM32 parent is WINDOWS");

    vfs_node_t readme = vfs_lookup(root, "README.TXT");
    EXPECT(readme != VFS_INVALID, "README.TXT exists");
    EXPECT(!vfs_is_dir(readme), "README.TXT is a file");
    EXPECT(vfs_size(readme) == 512, "README.TXT size is 512");
}

static void test_iteration(void)
{
    vfs_init();
    vfs_node_t root = vfs_root();
    int children = 0;

    for (vfs_node_t child = vfs_first_child(root); child != VFS_INVALID;
         child = vfs_next_sibling(child)) {
        children++;
        EXPECT(vfs_parent(child) == root, "child points back to root");
    }

    EXPECT(children == 5, "root has five children");

    vfs_node_t docs = vfs_lookup(root, "DOCS");
    EXPECT(vfs_first_child(docs) != VFS_INVALID, "DOCS has a child");
    EXPECT(vfs_next_sibling(vfs_lookup(docs, "NOTES.TXT")) == VFS_INVALID,
           "NOTES.TXT is the last sibling");
}

static void test_mutation(void)
{
    vfs_init();
    vfs_node_t root = vfs_root();

    vfs_node_t made = vfs_mkdir(root, "PROJECTS");
    EXPECT(made != VFS_INVALID, "mkdir creates a directory");
    EXPECT(vfs_is_dir(made), "new node is a directory");
    EXPECT(vfs_lookup(root, "projects") == made, "new directory is case-insensitive");

    EXPECT(vfs_mkdir(root, "PROJECTS") == VFS_INVALID, "duplicate name rejected");
    EXPECT(vfs_create_file(made, "MAIN.C", 42) != VFS_INVALID, "create file");
    EXPECT(vfs_size(vfs_lookup(made, "MAIN.C")) == 42, "file size stored");

    EXPECT(vfs_mkdir(root, "") == VFS_INVALID, "empty name rejected");
    EXPECT(vfs_mkdir(root, "A\\B") == VFS_INVALID, "separator in name rejected");
    EXPECT(vfs_mkdir(root, ".") == VFS_INVALID, "dot name rejected");
    EXPECT(vfs_mkdir(root, "..") == VFS_INVALID, "dot-dot name rejected");
    EXPECT(vfs_mkdir(root, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == VFS_INVALID,
           "overlong name rejected");
    EXPECT(vfs_mkdir(VFS_INVALID, "X") == VFS_INVALID, "invalid parent rejected");
    EXPECT(vfs_mkdir(vfs_lookup(root, "README.TXT"), "X") == VFS_INVALID,
           "cannot mkdir inside a file");
}

static void test_capacity(void)
{
    vfs_init();

    int created = 0;
    char name[16];

    for (;;) {
        snprintf(name, sizeof(name), "D%d", created);
        if (vfs_mkdir(vfs_root(), name) == VFS_INVALID)
            break;
        created++;
    }

    EXPECT(created > 50, "many directories fit in the node table");
    EXPECT(created < 64, "node table is bounded");
    EXPECT(vfs_mkdir(vfs_root(), "OVERFLOW") == VFS_INVALID, "table exhaustion reported");
}

static void test_walk_and_path(void)
{
    vfs_init();
    char path[128];

    EXPECT(vfs_walk(vfs_root(), "\\WINDOWS\\SYSTEM32") != VFS_INVALID,
           "walk absolute path");
    EXPECT(vfs_walk(vfs_root(), "windows\\system32") != VFS_INVALID,
           "walk is case-insensitive");
    EXPECT(vfs_walk(vfs_root(), "\\DOCS\\..\\WINDOWS") != VFS_INVALID,
           "walk honours ..");
    EXPECT(vfs_walk(vfs_root(), "\\") == vfs_root(), "walk root");
    EXPECT(vfs_walk(vfs_root(), "") == vfs_root(), "walk empty path");
    EXPECT(vfs_walk(vfs_root(), "\\MISSING") == VFS_INVALID, "walk missing path");
    EXPECT(vfs_walk(vfs_root(), "\\README.TXT\\SUB") == VFS_INVALID,
           "walk through a file fails");

    vfs_node_t docs = vfs_lookup(vfs_root(), "DOCS");
    EXPECT(vfs_walk(docs, "..") == vfs_root(), "relative walk with ..");
    EXPECT(vfs_walk(docs, "NOTES.TXT") != VFS_INVALID, "relative walk to file");

    EXPECT(vfs_path_of(vfs_root(), path, sizeof(path)) && strcmp(path, "\\") == 0,
           "path of root");
    EXPECT(vfs_path_of(vfs_lookup(vfs_root(), "DOCS"), path, sizeof(path))
           && strcmp(path, "\\DOCS") == 0, "path of DOCS");

    vfs_node_t system32 = vfs_walk(vfs_root(), "\\WINDOWS\\SYSTEM32");
    EXPECT(vfs_path_of(system32, path, sizeof(path))
           && strcmp(path, "\\WINDOWS\\SYSTEM32") == 0, "path of SYSTEM32");

    EXPECT(!vfs_path_of(vfs_root(), path, 1), "path buffer too small is reported");
    EXPECT(!vfs_path_of(VFS_INVALID, path, sizeof(path)), "path of invalid node fails");
}

int main(void)
{
    vfs_set_backend(&memfs_backend);

    test_sample_tree();
    test_iteration();
    test_mutation();
    test_capacity();
    test_walk_and_path();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
