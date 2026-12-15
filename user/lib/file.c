/*
 * File streams over the ring 3 file system calls.
 *
 * Streams come from a fixed pool rather than the heap so a failed malloc
 * cannot break console I/O. Every process owns its own copy of the pool (the
 * loader maps a private data page per process), which is what keeps file
 * state per process.
 */

#include <ufile.h>
#include <ustdio.h>
#include <ustring.h>
#include <usys.h>

#define UFILE_MAX 8
#define UDIR_MAX 4
#define UFILE_IO_MAX 4096u

#define UFILE_READ 0x1u
#define UFILE_WRITE 0x2u
#define UFILE_APPEND 0x4u
#define UFILE_CONSOLE 0x8u
#define UFILE_EOF 0x10u
#define UFILE_ERROR 0x20u

struct ufile {
    int used;
    int fd;
    unsigned flags;
    long offset;
    char path[USER_PATH_MAX];
};

struct udir {
    int used;
    int fd;
    struct user_dirent entry;
};

static struct ufile streams[UFILE_MAX];
static struct udir directories[UDIR_MAX];
static int last_error;

static struct ufile stdin_stream = {
    1, -1, UFILE_READ | UFILE_CONSOLE, 0, ""
};
static struct ufile stdout_stream = {
    1, -1, UFILE_WRITE | UFILE_CONSOLE, 0, ""
};
static struct ufile stderr_stream = {
    1, -1, UFILE_WRITE | UFILE_CONSOLE, 0, ""
};

FILE *stdin = &stdin_stream;
FILE *stdout = &stdout_stream;
FILE *stderr = &stderr_stream;

static int fail(int error)
{
    last_error = error;
    return error;
}

int ufile_errno(void)
{
    return last_error;
}

static FILE *alloc_stream(void)
{
    for (int i = 0; i < UFILE_MAX; i++) {
        if (!streams[i].used) {
            streams[i].used = 1;
            streams[i].fd = -1;
            streams[i].flags = 0;
            streams[i].offset = 0;
            streams[i].path[0] = '\0';
            return &streams[i];
        }
    }

    fail(-SYS_EMFILE);
    return NULL;
}

static void copy_path(char *dst, const char *src)
{
    size_t used = 0;

    if (src != NULL) {
        while (src[used] != '\0' && used + 1 < USER_PATH_MAX) {
            dst[used] = src[used];
            used++;
        }
    }

    dst[used] = '\0';
}

/* Modes: r, w, a, r+, w+, a+; a trailing 'b' is ignored. */
static int parse_mode(const char *mode, int *access, int *append,
                      int *create, int *truncate)
{
    if (mode == NULL || mode[0] == '\0')
        return -1;

    int plus = 0;

    for (const char *p = mode + 1; *p != '\0'; p++) {
        if (*p == '+')
            plus = 1;
        else if (*p != 'b')
            return -1;
    }

    switch (mode[0]) {
    case 'r':
        *access = plus ? 2 : 0;
        *append = 0;
        *create = 0;
        *truncate = 0;
        return 0;
    case 'w':
        *access = 2;
        *append = 0;
        *create = 1;
        *truncate = 1;
        return 0;
    case 'a':
        *access = plus ? 2 : 1;
        *append = 1;
        *create = 1;
        *truncate = 0;
        return 0;
    default:
        return -1;
    }
}

static long open_flags(int access, int append)
{
    long flags = access == 0 ? USER_O_RDONLY
                            : (access == 1 ? USER_O_WRONLY : USER_O_RDWR);

    if (append)
        flags |= USER_O_APPEND;

    return flags;
}

static long stream_size(const char *path)
{
    struct user_stat status;

    if (sys_stat(path, &status) < 0)
        return 0;

    return (long)status.size;
}

FILE *fopen(const char *path, const char *mode)
{
    int access = 0;
    int append = 0;
    int create = 0;
    int truncate = 0;

    last_error = 0;

    if (path == NULL) {
        fail(-SYS_EINVAL);
        return NULL;
    }

    if (parse_mode(mode, &access, &append, &create, &truncate) != 0) {
        fail(-SYS_EINVAL);
        return NULL;
    }

    /* "w" has to delete first: the kernel create rejects an existing name and
     * the ABI has no truncate call. */
    if (truncate) {
        long rc = sys_delete(path);

        if (rc < 0 && rc != -SYS_ENOENT) {
            fail((int)rc);
            return NULL;
        }
    }

    long fd = sys_open(path, open_flags(access, append));

    if (fd < 0) {
        if (create && fd == -SYS_ENOENT)
            fd = sys_create(path);

        if (fd < 0) {
            fail((int)fd);
            return NULL;
        }
    }

    FILE *file = alloc_stream();

    if (file == NULL) {
        sys_close(fd);
        return NULL;
    }

    file->fd = (int)fd;
    file->flags = (access != 1 ? UFILE_READ : 0) |
                  (access != 0 ? UFILE_WRITE : 0) |
                  (append ? UFILE_APPEND : 0);
    file->offset = append ? stream_size(path) : 0;
    copy_path(file->path, path);

    return file;
}

int fclose(FILE *file)
{
    if (file == NULL) {
        fail(-SYS_EINVAL);
        return -1;
    }

    if ((file->flags & UFILE_CONSOLE) != 0)
        return 0;

    if (file->fd >= 0) {
        long rc = sys_close(file->fd);

        if (rc < 0) {
            fail((int)rc);
            return -1;
        }
    }

    file->used = 0;
    file->fd = -1;
    file->flags = 0;
    file->offset = 0;
    file->path[0] = '\0';
    return 0;
}

static long console_read(char *buffer, size_t length)
{
    size_t done = 0;

    while (done < length) {
        int c = getchar();

        if (c == EOF)
            return done > 0 ? (long)done : -SYS_EIO;

        buffer[done++] = (char)c;
    }

    return (long)done;
}

static long stream_read(FILE *file, char *buffer, size_t length)
{
    if ((file->flags & UFILE_READ) == 0)
        return -SYS_EBADF;

    if ((file->flags & UFILE_CONSOLE) != 0)
        return console_read(buffer, length);

    return sys_fread(file->fd, buffer, (unsigned long)length);
}

size_t fread(void *buffer, size_t size, size_t count, FILE *file)
{
    if (buffer == NULL || file == NULL || size == 0 || count == 0)
        return 0;

    if (count > (size_t)-1 / size) {
        fail(-SYS_EINVAL);
        return 0;
    }

    size_t want = size * count;
    size_t done = 0;
    char *out = buffer;

    while (done < want) {
        size_t chunk = want - done;

        if (chunk > UFILE_IO_MAX)
            chunk = UFILE_IO_MAX;

        long got = stream_read(file, out + done, chunk);

        if (got < 0) {
            fail((int)got);
            file->flags |= UFILE_ERROR;
            break;
        }

        if (got == 0) {
            file->flags |= UFILE_EOF;
            break;
        }

        done += (size_t)got;
        file->offset += got;
    }

    return size > 0 ? done / size : 0;
}

static long console_write_all(const char *text, size_t length)
{
    size_t done = 0;

    while (done < length) {
        size_t chunk = length - done;

        if (chunk > UFILE_IO_MAX)
            chunk = UFILE_IO_MAX;

        long written = sys_write(text + done, (unsigned long)chunk);

        if (written <= 0)
            return written < 0 ? written : -SYS_EIO;

        done += (size_t)written;
    }

    return (long)done;
}

size_t fwrite(const void *buffer, size_t size, size_t count, FILE *file)
{
    if (buffer == NULL || file == NULL || size == 0 || count == 0)
        return 0;

    if ((file->flags & UFILE_WRITE) == 0) {
        fail(-SYS_EBADF);
        file->flags |= UFILE_ERROR;
        return 0;
    }

    if (count > (size_t)-1 / size) {
        fail(-SYS_EINVAL);
        return 0;
    }

    size_t want = size * count;
    size_t done = 0;
    const char *in = buffer;

    while (done < want) {
        size_t chunk = want - done;

        if (chunk > UFILE_IO_MAX)
            chunk = UFILE_IO_MAX;

        long written = (file->flags & UFILE_CONSOLE) != 0
            ? console_write_all(in + done, chunk)
            : sys_fwrite(file->fd, in + done, (unsigned long)chunk);

        if (written <= 0) {
            fail(written < 0 ? (int)written : -SYS_EIO);
            file->flags |= UFILE_ERROR;
            break;
        }

        done += (size_t)written;
        file->offset += written;
    }

    return size > 0 ? done / size : 0;
}

int fgetc(FILE *file)
{
    char c;

    if (file == NULL) {
        fail(-SYS_EINVAL);
        return EOF;
    }

    long got = stream_read(file, &c, 1);

    if (got < 0) {
        fail((int)got);
        file->flags |= UFILE_ERROR;
        return EOF;
    }

    if (got == 0) {
        file->flags |= UFILE_EOF;
        return EOF;
    }

    file->offset += 1;
    return (unsigned char)c;
}

int fputc(int c, FILE *file)
{
    char value = (char)c;

    if (fwrite(&value, 1, 1, file) != 1)
        return EOF;

    return (unsigned char)value;
}

char *fgets(char *buffer, int size, FILE *file)
{
    if (buffer == NULL || size <= 0 || file == NULL)
        return NULL;

    int used = 0;

    while (used + 1 < size) {
        int c = fgetc(file);

        if (c == EOF)
            break;

        buffer[used++] = (char)c;

        if (c == '\n')
            break;
    }

    if (used == 0 && (file->flags & (UFILE_EOF | UFILE_ERROR)) != 0)
        return NULL;

    buffer[used] = '\0';
    return buffer;
}

int fputs(const char *text, FILE *file)
{
    if (text == NULL || file == NULL) {
        fail(-SYS_EINVAL);
        return EOF;
    }

    size_t length = strlen(text);

    if (fwrite(text, 1, length, file) != length)
        return EOF;

    return 0;
}

int feof(FILE *file)
{
    return file != NULL && (file->flags & UFILE_EOF) != 0;
}

int ferror(FILE *file)
{
    return file != NULL && (file->flags & UFILE_ERROR) != 0;
}

void clearerr(FILE *file)
{
    if (file != NULL)
        file->flags &= ~(unsigned)(UFILE_EOF | UFILE_ERROR);
}

long ftell(FILE *file)
{
    if (file == NULL) {
        fail(-SYS_EINVAL);
        return -1;
    }

    return file->offset;
}

int fflush(FILE *file)
{
    (void)file;   /* every write already reached the kernel */
    return 0;
}

int remove(const char *path)
{
    last_error = 0;

    long rc = sys_delete(path);

    if (rc < 0)
        return fail((int)rc);

    return 0;
}

int mkdir(const char *path)
{
    last_error = 0;

    long rc = sys_mkdir(path);

    if (rc < 0)
        return fail((int)rc);

    return 0;
}

int ustat(const char *path, struct user_stat *status)
{
    last_error = 0;

    if (status == NULL)
        return fail(-SYS_EINVAL);

    long rc = sys_stat(path, status);

    if (rc < 0)
        return fail((int)rc);

    return 0;
}

UDIR *opendir(const char *path)
{
    last_error = 0;

    if (path == NULL) {
        fail(-SYS_EINVAL);
        return NULL;
    }

    long fd = sys_opendir(path);

    if (fd < 0) {
        fail((int)fd);
        return NULL;
    }

    for (int i = 0; i < UDIR_MAX; i++) {
        if (!directories[i].used) {
            directories[i].used = 1;
            directories[i].fd = (int)fd;
            return &directories[i];
        }
    }

    sys_closedir(fd);
    fail(-SYS_EMFILE);
    return NULL;
}

struct user_dirent *readdir(UDIR *dir)
{
    if (dir == NULL || !dir->used) {
        fail(-SYS_EINVAL);
        return NULL;
    }

    long rc = sys_readdir(dir->fd, &dir->entry);

    if (rc < 0) {
        fail((int)rc);
        return NULL;
    }

    if (rc == 0)
        return NULL;

    return &dir->entry;
}

int closedir(UDIR *dir)
{
    if (dir == NULL || !dir->used) {
        fail(-SYS_EINVAL);
        return -1;
    }

    long rc = sys_closedir(dir->fd);

    dir->used = 0;
    dir->fd = -1;

    if (rc < 0) {
        fail((int)rc);
        return -1;
    }

    return 0;
}
