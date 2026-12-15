#include <keyboard.h>

#include <char_queue.h>
#include <io.h>
#include <kb_translate.h>
#include <pic.h>
#include <stdint.h>
#include <thread.h>
#include <usb_hid.h>
#include <wait_queue.h>

#define KB_DATA_PORT   0x60
#define KB_STATUS_PORT 0x64
#define KB_OUTPUT_FULL 0x01
#define KB_IRQ         1

static struct kb_state state;
static struct char_queue queue;
static struct wait_queue keyboard_waiters;

/* pid of the user process that owns the console, -1 for the shell. */
static int console_reader = -1;

static void keyboard_wake_reader(void);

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
    wait_queue_init(&keyboard_waiters);

    pic_clear_mask(KB_IRQ);
}

/* The console owner is the only reader allowed to consume input.  When it is
 * blocked in a read, wake it; otherwise one waiter may take over a free
 * console.  Input stays queued until the owner runs again. */
static void keyboard_wake_reader(void)
{
    if (!thread_active())
        return;

    if (console_reader >= 0) {
        struct process *owner =
            proc_lookup(thread_table(), (uint32_t)console_reader);

        if (owner != NULL && owner->state == PROC_BLOCKED &&
            owner->wait_queue == &keyboard_waiters)
            thread_wake_process(owner);

        return;
    }

    (void)thread_wake_queue_one(&keyboard_waiters);
}

void keyboard_handler(void)
{
    if ((inb(KB_STATUS_PORT) & KB_OUTPUT_FULL) == 0)
        return;

    uint8_t scancode = inb(KB_DATA_PORT);
    struct kb_event event;

    if (!kb_translate(scancode, &state, &event))
        return;

    /* Ctrl+C is the foreground interrupt: it terminates the user process that
     * owns the console, which is the only way to regain the keyboard when that
     * process is blocked in a read. */
    if (state.ctrl && event.kind == KB_EVENT_CHAR &&
        (event.ch == 'c' || event.ch == 'C')) {
        int owner = console_reader;

        if (owner >= 0) {
            (void)thread_kill_from_irq((uint32_t)owner);
            keyboard_release_reader(owner);
        }

        return;
    }

    if (char_queue_push(&queue, event_to_char(&event)))
        keyboard_wake_reader();
}

bool keyboard_has_input(void)
{
    return !char_queue_empty(&queue);
}

int keyboard_console_owner(void)
{
    return console_reader;
}

void keyboard_release_reader(int pid)
{
    if (console_reader != pid)
        return;

    console_reader = -1;

    /* Let one waiter take over the free console.  The released process may be
     * exiting; its address space is released by the reaper afterwards. */
    if (thread_active())
        (void)thread_wake_queue_one(&keyboard_waiters);
}

void keyboard_reset_reader(void)
{
    console_reader = -1;
}

struct wait_queue *keyboard_wait_queue(void)
{
    return &keyboard_waiters;
}

void keyboard_wait_for_input(void)
{
    /* USB keyboards are polled from this path: the shell is the console
     * owner, and polling here cannot race a storage transfer in another
     * thread.  A queued character makes the caller's next read succeed. */
    if (usb_hid_poll() > 0)
        return;

    if (!thread_active()) {
        __asm__ volatile("sti; hlt");
        return;
    }

    uint64_t deadline = usb_hid_count() > 0 ? thread_now_ticks() + 1 : 0;

    /* If the insertion fails the caller re-checks the queue and yields; a
     * spurious wake-up only costs one loop iteration. */
    (void)thread_block_on_queue(&keyboard_waiters, deadline);
    thread_yield();
}

bool keyboard_inject_char(char c)
{
    if (!char_queue_push(&queue, c))
        return false;

    keyboard_wake_reader();
    return true;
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
