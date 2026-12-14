/* DIRLIST: list a directory through opendir/readdir. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "\\";

    UDIR *dir = opendir(path);

    if (dir == NULL) {
        printf("DIRLIST: cannot open %s: %s\n", path, uerrstr(ufile_errno()));
        return 1;
    }

    unsigned long files = 0;
    unsigned long directories = 0;
    struct user_dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (entry->type == USER_TYPE_DIR) {
            printf("DIRLIST: D %s\n", entry->name);
            directories++;
        } else {
            printf("DIRLIST: F %s %u\n", entry->name, entry->size);
            files++;
        }
    }

    closedir(dir);

    printf("DIRLIST: %lu files, %lu directories\n", files, directories);
    return 0;
}
