/* CAT: copy files to the console. */

#include <uapp.h>

#define CAT_CHUNK 256

int uapp_main(int argc, char **argv)
{
    if (argc < 2) {
        puts("Usage: CAT <file> [file...]");
        return 2;
    }

    char buffer[CAT_CHUNK];
    int status = 0;

    for (int i = 1; i < argc; i++) {
        FILE *file = fopen(argv[i], "r");

        if (file == NULL) {
            printf("CAT: cannot open %s: %s\n", argv[i],
                   uerrstr(ufile_errno()));
            status = 1;
            continue;
        }

        size_t got;

        while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0) {
            if (fwrite(buffer, 1, got, stdout) != got) {
                puts("CAT: write failed");
                status = 1;
                break;
            }
        }

        if (ferror(file)) {
            printf("CAT: read failed on %s: %s\n", argv[i],
                   uerrstr(ufile_errno()));
            status = 1;
        }

        fclose(file);
    }

    return status;
}
