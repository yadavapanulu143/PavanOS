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

int keyboard_read_char(void)
{
    char c;

    if (!char_queue_pop(&queue, &c))
        return -1;

    return (int)(unsigned char)c;
}

size_t keyboard_read(char *dst, size_t max)
{
    size_t count = 0;

    while (count < max && char_queue_pop(&queue, &dst[count]))
        count++;

    return count;
}

void keyboard_clear(void)
{
    char discarded;

    while (char_queue_pop(&queue, &discarded))
        ;
}
