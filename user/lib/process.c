/* Process helpers; see <uprocess.h> for the blocking rules. */

#include <stddef.h>

#include <uprocess.h>
#include <usys.h>

#define USPAWN_MAX_ARGS 16

long ugetpid(void)
{
    return sys_getpid();
}

long ugetppid(void)
{
    return sys_getppid();
}

long uspawn(const char *program, const char *const *argv)
{
    if (program == NULL)
        return -SYS_EINVAL;

    long argc = 0;

    if (argv != NULL) {
        while (argc < USPAWN_MAX_ARGS && argv[argc] != NULL)
            argc++;
    }

    return sys_spawn(program, argv, argc);
}

long uwaitpid(long pid, int *status, int flags)
{
    if ((flags & ~UWAIT_NOHANG) != 0)
        return -SYS_EINVAL;

    return sys_waitpid(pid, status, (long)(flags & UWAIT_NOHANG));
}

long uwait(int *status)
{
    return sys_waitpid(USER_WAIT_ANY, status, 0);
}

int usleep_ms(unsigned long milliseconds)
{
    return (int)sys_sleep(milliseconds);
}

int uyield(void)
{
    return (int)sys_yield();
}
