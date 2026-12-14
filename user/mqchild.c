/* MQCHILD: receive one message on the request queue and acknowledge it on the
 * reply queue.  Both descriptors were inherited from the parent. */

#include <uapp.h>

static int parse_fd(const char *text)
{
    int value = 0;

    if (text == NULL || text[0] == '\0')
        return -1;

    for (size_t i = 0; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9')
            return -1;

        value = value * 10 + (text[i] - '0');
    }

    return value;
}

int uapp_main(int argc, char **argv)
{
    if (argc < 3) {
        printf("MQCHILD: missing descriptors\n");
        return 1;
    }

    int receive_fd = parse_fd(argv[1]);
    int send_fd = parse_fd(argv[2]);

    if (receive_fd < 0 || send_fd < 0) {
        printf("MQCHILD: bad descriptors\n");
        return 1;
    }

    char message[UIPC_MESSAGE_MAX];
    long got = mq_receive(receive_fd, message, sizeof(message));

    if (got < 0) {
        printf("MQCHILD: receive failed %ld\n", got);
        return 1;
    }

    printf("MQCHILD: got '%.*s'\n", (int)got, message);

    if (mq_send(send_fd, "pong", 4) != 0) {
        printf("MQCHILD: ack failed\n");
        return 1;
    }

    return 0;
}
