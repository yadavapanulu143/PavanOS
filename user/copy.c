/* COPY: copy one file to another through the file API. */

#include <uapp.h>

#define COPY_CHUNK 256

int uapp_main(int argc, char **argv)
{
    if (argc != 3) {
        puts("Usage: COPY <source> <destination>");
        return 2;
    }

    FILE *source = fopen(argv[1], "r");

    if (source == NULL) {
        printf("COPY: cannot open %s: %s\n", argv[1], uerrstr(ufile_errno()));
        return 1;
    }

    FILE *destination = fopen(argv[2], "w");

    if (destination == NULL) {
        printf("COPY: cannot create %s: %s\n", argv[2],
               uerrstr(ufile_errno()));
        fclose(source);
        return 1;
    }

    char buffer[COPY_CHUNK];
    unsigned long total = 0;
    int status = 0;
    size_t got;

    while ((got = fread(buffer, 1, sizeof(buffer), source)) > 0) {
        if (fwrite(buffer, 1, got, destination) != got) {
            printf("COPY: write failed: %s\n", uerrstr(ufile_errno()));
            status = 1;
            break;
        }

        total += got;
    }

    if (status == 0 && ferror(source)) {
        printf("COPY: read failed: %s\n", uerrstr(ufile_errno()));
        status = 1;
    }

    if (fclose(destination) != 0 && status == 0) {
        printf("COPY: close failed: %s\n", uerrstr(ufile_errno()));
        status = 1;
    }

    fclose(source);

    if (status == 0)
        printf("COPY: copied %lu bytes from %s to %s\n", total, argv[1],
               argv[2]);

    return status;
}
