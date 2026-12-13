#include <keyboard.h>

#include <char_queue.h>
#include <io.h>
#include <kb_translate.h>
#include <pic.h>
#include <stdint.h>

#define KB_DATA_PORT   0x60
#define KB_STATUS_PORT 0x64
#define KB_OUTPUT_FULL 0x01
#define KB_IRQ         1

static struct kb_state state;
static struct char_queue queue;

static char event_to_char(const struct kb_event *event)
{
    switch (event->kind) {
    case KB_EVENT_CHAR:      return event->ch;
    case KB_EVENT_ENTER:     return '\n';
    case KB_EVENT_BACKSPACE: return '\b';
    case KB_EVENT_TAB:       return '\t';
    default:                 return 0;
    }
}

void keyboard_init(void)
{
    /* Drop anything the firmware left in the controller buffer. */
    while ((inb(KB_STATUS_PORT) & KB_OUTPUT_FULL) != 0)
        (void)inb(KB_DATA_PORT);

    state = (struct kb_state){0};
    char_queue_init(&queue);

    pic_clear_mask(KB_IRQ);
}

void keyboard_handler(void)
{
    if ((inb(KB_STATUS_PORT) & KB_OUTPUT_FULL) == 0)
        return;

    uint8_t scancode = inb(KB_DATA_PORT);
    struct kb_event event;

    if (kb_translate(scancode, &state, &event))
        (void)char_queue_push(&queue, event_to_char(&event));
}

bool keyboard_has_input(void)
{
    return !char_queue_empty(&queue);
}

/* pid of the user process that owns the console, -1 for the shell. */
static int console_reader = -1;

int keyboard_console_owner(void)
{
    return console_reader;
}

void keyboard_release_reader(int pid)
{
    if (console_reader == pid)
        console_reader = -1;
}

void keyboard_reset_reader(void)
{
    console_reader = -1;
}

size_t keyboard_read_for(int pid, char *dst, size_t max)
{
    if (console_reader >= 0 && console_reader != pid)
        return 0;

    console_reader = pid;

    size_t count = 0;

    while (count < max && char_queue_pop(&queue, &dst[count]))
        count++;

    return count;
}

int keyboard_read_char(void)
{
    char c;

    if (console_reader >= 0)
        return -1;                  /* the console belongs to a user process */

    if (!char_queue_pop(&queue, &c))
        return -1;

    return (int)(unsigned char)c;
}

void keyboard_clear(void)
{
    char discarded;

    while (char_queue_pop(&queue, &discarded))
        ;
}
