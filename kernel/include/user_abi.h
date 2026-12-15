#ifndef PAVANOS_USER_ABI_H
#define PAVANOS_USER_ABI_H

#include <stdint.h>

/*
 * Shared ring 3 ABI: system call numbers, error codes and the structures the
 * kernel copies to and from user buffers.
 *
 * The kernel and the user runtime both include this header, so a layout change
 * is a compile error on both sides instead of a silent mismatch.
 */

#define USER_ABI_VERSION 1u

#define USER_PATH_MAX 128u
#define USER_NAME_MAX 32u
#define USER_FD_MAX   16u

/* struct user_stat.type and struct user_dirent.type. */
#define USER_TYPE_FILE 0u
#define USER_TYPE_DIR  1u

struct user_stat {
    uint32_t size;
    uint32_t type;
    uint32_t links;
    uint32_t reserved[5];
};

struct user_dirent {
    uint32_t size;
    uint32_t type;
    char name[USER_NAME_MAX];
};

/* open() flags. */
#define USER_O_RDONLY 0x0u
#define USER_O_WRONLY 0x1u
#define USER_O_RDWR   0x2u
#define USER_O_APPEND 0x4u

/* System call numbers (int 0x80, number in rax). */
#define SYS_WRITE     1   /* rdi=buffer rsi=length -> bytes written      */
#define SYS_READ      2   /* rdi=buffer rsi=length -> bytes, blocks      */
#define SYS_EXIT      3   /* rdi=status, never returns                    */
#define SYS_YIELD     4   /* reschedule                                   */
#define SYS_SLEEP     5   /* rdi=milliseconds -> 0                        */
#define SYS_GETPID    6   /* -> pid                                       */
#define SYS_OPEN      7   /* rdi=path rsi=flags -> fd                     */
#define SYS_READ_FILE 8   /* reserved, returns -ENOSYS                    */
#define SYS_CLOSE     9   /* rdi=fd -> 0                                  */
#define SYS_FREAD     10  /* rdi=fd rsi=buffer rdx=length -> bytes        */
#define SYS_FWRITE    11  /* rdi=fd rsi=buffer rdx=length -> bytes        */
#define SYS_CREATE    12  /* rdi=path -> fd                               */
#define SYS_DELETE    13  /* rdi=path -> 0                                */
#define SYS_STAT      14  /* rdi=path rsi=struct user_stat * -> 0         */
#define SYS_MKDIR     15  /* rdi=path -> 0                                */
#define SYS_OPENDIR   16  /* rdi=path -> dir fd                           */
#define SYS_READDIR   17  /* rdi=dirfd rsi=struct user_dirent * -> 1/0    */
#define SYS_CLOSEDIR  18  /* rdi=dirfd -> 0                               */
#define SYS_RMDIR     19  /* rdi=path -> 0                                */
#define SYS_SPAWN     20  /* rdi=name/path rsi=argv rdx=argc -> child pid */
#define SYS_WAIT      21  /* rdi=pid rsi=status* rdx=flags -> pid / 0     */
#define SYS_GETPPID   22  /* -> parent pid, 0 when orphaned               */
#define SYS_HEAP_GROW 23  /* rdi=pages -> new heap size in pages          */
#define SYS_READ_TIMEOUT 24 /* rdi=buffer rsi=length rdx=ms -> bytes/EAGAIN */
#define SYS_PIPE        25 /* rdi=int[2] -> 0, read and write descriptors    */
#define SYS_PIPE_READ   26 /* rdi=fd rsi=buffer rdx=length -> bytes/EOF      */
#define SYS_PIPE_WRITE  27 /* rdi=fd rsi=buffer rdx=length -> bytes/EPIPE    */
#define SYS_DUP         28 /* rdi=fd -> lowest free descriptor               */
#define SYS_DUP2        29 /* rdi=fd rsi=newfd -> newfd                      */
#define SYS_MQ_CREATE   30 /* -> message queue descriptor                    */
#define SYS_MQ_SEND     31 /* rdi=fd rsi=buffer rdx=length -> 0              */
#define SYS_MQ_RECV     32 /* rdi=fd rsi=buffer rdx=capacity -> length       */
#define SYS_SPAWN_FDS   33 /* rdi=program rsi=argv rdx=argc r10=spawn_fds*   */
#define SYS_MMAP        34 /* rdi=addr rsi=length rdx=prot r10=flags         */
#define SYS_MUNMAP      35 /* rdi=addr rsi=length -> 0                       */
#define SYS_MPROTECT    36 /* rdi=addr rsi=length rdx=prot -> 0              */
#define SYS_VM_INFO     37 /* rdi=struct user_vm_info * -> 0                 */

#define SYS_FS_LAST   SYS_RMDIR      /* last file system call             */
#define SYS_MAX_NUMBER SYS_VM_INFO   /* highest defined call              */

/* Descriptor inheritance for SYS_SPAWN_FDS.  The parent names at most
 * USER_SPAWN_FD_MAX open descriptors; the child receives copies at the same
 * numbers, and stdin_fd/stdout_fd select which descriptors SYS_READ/SYS_WRITE
 * use (a value of -1 keeps the console). */
#define USER_SPAWN_FD_MAX 8u

struct user_spawn_fds {
    uint32_t count;
    int32_t fds[USER_SPAWN_FD_MAX];
    int32_t stdin_fd;
    int32_t stdout_fd;
};

/*
 * Per-process user heap.
 *
 * The heap is a fixed window inside PML4[1], above the program image, the
 * private data page and the stack.  It starts empty and grows upward in 4 KiB
 * pages; SYS_HEAP_GROW maps the next pages into the calling process only and
 * returns the new total.  Nothing else can be mapped at these addresses, so
 * the user allocator can treat [USER_HEAP_BASE, base + total * page) as one
 * contiguous arena.
 */
#define USER_HEAP_BASE      0x0000008000400000ull
#define USER_HEAP_PAGE_SIZE 4096ull
#define USER_HEAP_MAX_PAGES 4096u                 /* 16 MiB per process */
#define USER_HEAP_MAX_SIZE  (USER_HEAP_MAX_PAGES * USER_HEAP_PAGE_SIZE)

/* Fixed user stack and its one-page guard.  The stack grows down from the
 * top; the page immediately below the mapped stack is never mapped. */
#define USER_STACK_TOP      0x0000008000200000ull
#define USER_STACK_PAGES    4u
#define USER_STACK_SIZE     (USER_STACK_PAGES * USER_HEAP_PAGE_SIZE)
#define USER_STACK_BASE     (USER_STACK_TOP - USER_STACK_SIZE)
#define USER_STACK_GUARD    (USER_STACK_BASE - USER_HEAP_PAGE_SIZE)

/* Anonymous user mappings live in a separate fixed window above the heap.
 * Addresses in this window are never used by the image, data page, stack or
 * heap, so mmap()/munmap() cannot collide with them. */
#define USER_MMAP_BASE      0x0000008010000000ull
#define USER_MMAP_MAX_PAGES 16384u                /* 64 MiB per process */
#define USER_MMAP_MAX_SIZE  (USER_MMAP_MAX_PAGES * USER_HEAP_PAGE_SIZE)

/* SYS_MMAP/SYS_MPROTECT protection bits.  READ is mandatory; WRITE and EXEC
 * are mutually exclusive so a user mapping is never writable and executable. */
#define USER_PROT_READ  0x1u
#define USER_PROT_WRITE 0x2u
#define USER_PROT_EXEC  0x4u

/* SYS_VM_INFO snapshot.  Addresses are virtual; counts are pages. */
struct user_vm_info {
    uint64_t page_size;
    uint64_t heap_base;
    uint64_t heap_pages;
    uint64_t heap_max_pages;
    uint64_t mmap_base;
    uint64_t mmap_pages;
    uint64_t mmap_max_pages;
    uint64_t mmap_free_bytes;
    uint64_t mmap_largest_free;
    uint64_t mmap_mappings;
    uint64_t stack_base;
    uint64_t stack_top;
    uint64_t stack_guard;
    uint64_t user_pages;
    uint64_t table_pages;
    uint64_t map_calls;
    uint64_t unmap_calls;
    uint64_t protect_calls;
};

/* SYS_WAIT arguments. */
#define USER_WAIT_ANY (-1)   /* wait for any child                        */
#define USER_WNOHANG  1u     /* return 0 instead of blocking              */

/* Errors are returned negated. */
#define SYS_EPERM        1
#define SYS_ENOENT       2
#define SYS_EIO          5
#define SYS_ENOEXEC      8
#define SYS_EBADF        9
#define SYS_ECHILD      10
#define SYS_EAGAIN      11
#define SYS_ENOMEM      12
#define SYS_EFAULT      14
#define SYS_EEXIST      17
#define SYS_ENODEV      19
#define SYS_ENOTDIR     20
#define SYS_EISDIR      21
#define SYS_EINVAL      22
#define SYS_EMFILE      24
#define SYS_EFBIG       27
#define SYS_ENOSPC      28
#define SYS_EROFS       30
#define SYS_ERANGE      34
#define SYS_ENAMETOOLONG 36
#define SYS_ENOSYS      38
#define SYS_ENOTEMPTY   39
#define SYS_EPIPE       32
#define SYS_EMSGSIZE    90
#define SYS_ENOTSUP     95

#endif
