/* MQDEMO: parent and child exchange messages through two inherited queues. */

#include <uapp.h>

static int format_fd(char *buffer, int fd)
{
    int used = 0;

    if (fd == 0) {
        buffer[used++] = '0';
    } else {
        char reversed[12];
        int count = 0;

        while (fd > 0) {
            reversed[count++] = (char)('0' + fd % 10);
            fd /= 10;
        }

        while (count > 0)
            buffer[used++] = reversed[--count];
    }

    buffer[used] = '\0';
    return used;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    int request = mq_create();
    int reply = mq_create();

    if (request < 0 || reply < 0) {
        printf("MQDEMO: mq_create failed\n");
        return 1;
    }

    char request_text[16];
    char reply_text[16];
    format_fd(request_text, request);
    format_fd(reply_text, reply);

    const char *child_argv[] = { "MQCHILD", request_text, reply_text, NULL };
    int seeds[2] = { request, reply };
    long pid = uspawn_fds("MQCHILD", child_argv, seeds, 2, -1, -1);

    if (pid < 0) {
        printf("MQDEMO: spawn failed %ld\n", pid);
        mq_close(request);
        mq_close(reply);
        return 1;
    }

    if (mq_send(request, "ping", 4) != 0) {
        printf("MQDEMO: send failed\n");
        mq_close(request);
        mq_close(reply);
        (void)uwaitpid(pid, NULL, 0);
        return 1;
    }

    char message[UIPC_MESSAGE_MAX];
    long got = mq_receive(reply, message, sizeof(message));

    int status = -1;
    long waited = uwaitpid(pid, &status, 0);

    if (got != 4 || memcmp(message, "pong", 4) != 0 || waited != pid ||
        status != 0) {
        printf("MQDEMO: FAIL\n");
        mq_close(request);
        mq_close(reply);
        return 1;
    }

    mq_close(request);
    mq_close(reply);
    printf("MQDEMO: PASS\n");
    return 0;
}
