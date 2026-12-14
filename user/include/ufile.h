#ifndef PAVANOS_UFILE_H
#define PAVANOS_UFILE_H

#include <stddef.h>

#include <user_abi.h>

/*
 * Small file API on top of the ring 3 file system calls.
 *
 * Streams come from a fixed pool (8 FILE, 4 UDIR per process) because there is
 * no user-space heap. Each process has its own pool, so one process can never
 * see another process's stream.
 *
 * Modes: "r", "w", "a", "r+", "w+", "a+" (a trailing 'b' is ignored).
 * "w" is delete-then-create: the ABI has no truncate call, and the kernel's
 * create rejects an existing name. That also invalidates other processes'
 * handles to the same file, which is the documented VFS behaviour.
 * There is no fseek(): the ABI has no seek call, so ftell() only reports the
 * sequential offset the stream has reached.
 *
 * Errors are reported as a negative SYS_* code from ufile_errno(); the
 * functions themselves return NULL, EOF, 0 or a short count like the C
 * library.
 */

typedef struct ufile FILE;
typedef struct udir UDIR;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *file);

size_t fread(void *buffer, size_t size, size_t count, FILE *file);
size_t fwrite(const void *buffer, size_t size, size_t count, FILE *file);
int fgetc(FILE *file);
int fputc(int c, FILE *file);
char *fgets(char *buffer, int size, FILE *file);
int fputs(const char *text, FILE *file);

int feof(FILE *file);
int ferror(FILE *file);
void clearerr(FILE *file);
long ftell(FILE *file);
int fflush(FILE *file);

int remove(const char *path);
int mkdir(const char *path);
int ustat(const char *path, struct user_stat *status);

/* Negative SYS_* code of the last failed file operation, 0 after a success. */
int ufile_errno(void);

UDIR *opendir(const char *path);
/* The entry is owned by the UDIR and is valid until the next readdir(). */
struct user_dirent *readdir(UDIR *dir);
int closedir(UDIR *dir);

#endif
