#ifndef PAVANOS_UPROCESS_H
#define PAVANOS_UPROCESS_H

#include <ustart.h>

/*
 * Process helpers.
 *
 * uspawn() takes a NULL-terminated argv (at most 16 entries including argv[0]).
 * uwaitpid(pid, &status, 0) blocks until that child terminates;
 * UWAIT_NOHANG returns 0 immediately when the child is still running.
 * uwait(&status) blocks for any child. Negative results are SYS_* codes.
 *
 * Reading the console blocks the calling process (the kernel hands the
 * console to the reader until it exits), so a program that reads must expect
 * the shell to stay quiet until it terminates.
 */

#define UWAIT_NOHANG 1

long ugetpid(void);
long ugetppid(void);

long uspawn(const char *program, const char *const *argv);
long uwaitpid(long pid, int *status, int flags);
long uwait(int *status);

int usleep_ms(unsigned long milliseconds);
int uyield(void);

#endif
