#ifndef PAVANOS_USER_RUNTIME_H
#define PAVANOS_USER_RUNTIME_H

/* Minimal ring 3 runtime: system call wrappers and console output. */

#define SYS_WRITE     1
#define SYS_READ      2
#define SYS_EXIT      3
#define SYS_YIELD     4
#define SYS_SLEEP     5
#define SYS_GETPID    6

/* Private data page, mapped RW/NX in every user process. */
#define USER_DATA_ADDR ((volatile long *)0x0000008000100000UL)

long sys_write(const char *buffer, unsigned long length);
long sys_read(char *buffer, unsigned long length);
long sys_yield(void);
long sys_sleep(unsigned long milliseconds);
long sys_getpid(void);
void sys_exit(int status) __attribute__((noreturn));

void uputc(char c);
void uputs(const char *text);
void uputn(long value);
void uputhex(unsigned long value);

#endif
