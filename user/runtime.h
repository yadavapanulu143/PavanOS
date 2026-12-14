#ifndef PAVANOS_USER_RUNTIME_H
#define PAVANOS_USER_RUNTIME_H

/*
 * Legacy ring 3 runtime header.
 *
 * The syscall wrappers now live in <usys.h> and the helpers delegate to the
 * standard library (user/lib). This header is kept so the milestone 9-12
 * programs keep compiling unchanged.
 */

#include <usys.h>

/* Private data page, mapped RW/NX in every user process. */
#define USER_DATA_ADDR ((volatile long *)0x0000008000100000UL)

/* Console output (unbuffered, same order as printf). */
void uputc(char c);
void uputs(const char *text);
void uputn(long value);
void uputhex(unsigned long value);

/* Console input: reads until newline or the buffer is full, keeps the '\n'. */
long ureadline(char *buffer, unsigned long size);

/* String and memory helpers, kept for the existing programs. */
unsigned long ustrlen(const char *text);
int ustrcmp(const char *left, const char *right);
char *ustrcpy(char *dst, const char *src);
char *ustrncpy(char *dst, const char *src, unsigned long size);
char *ustrcat(char *dst, const char *src);
char *ustrstr(const char *text, const char *needle);
char *uitoa(long value, char *buffer);
const char *uerrstr(long error);

void *umemset(void *dst, int value, unsigned long length);
void *umemcpy(void *dst, const void *src, unsigned long length);
int umemcmp(const void *left, const void *right, unsigned long length);

#endif
