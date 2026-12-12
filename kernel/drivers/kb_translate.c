#include <kb_translate.h>

/* US layout, PS/2 scancode set 1. Index is the scancode without the release bit. */
static const char map_normal[128] = {
    [0x01] = 27,                                    /* Esc */
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5',
    [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0',
    [0x0C] = '-', [0x0D] = '=',
    [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l',
    [0x27] = ';', [0x28] = '\'', [0x29] = '`',
    [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm',
    [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x37] = '*',
    [0x39] = ' ',
    [0x4A] = '-', [0x4E] = '+',
};

static const char map_shifted[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
    [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
    [0x0C] = '_', [0x0D] = '+',
    [0x1A] = '{', [0x1B] = '}',
    [0x27] = ':', [0x28] = '"', [0x29] = '~',
    [0x2B] = '|',
    [0x33] = '<', [0x34] = '>', [0x35] = '?',
};

#define SCANCODE_EXTENDED 0xE0
#define SCANCODE_RELEASE  0x80

bool kb_translate(uint8_t scancode, struct kb_state *state, struct kb_event *event)
{
    event->kind = KB_EVENT_NONE;
    event->ch = 0;

    if (scancode == SCANCODE_EXTENDED) {
        state->extended = true;
        return false;
    }

    bool released = (scancode & SCANCODE_RELEASE) != 0;
    uint8_t code = (uint8_t)(scancode & 0x7F);

    if (state->extended) {
        state->extended = false;
        return false;              /* arrows and keypad extras are not mapped yet */
    }

    switch (code) {
    case 0x2A: state->left_shift = !released; return false;
    case 0x36: state->right_shift = !released; return false;
    case 0x1D: state->ctrl = !released; return false;
    case 0x38: state->alt = !released; return false;
    case 0x3A:
        if (!released)
            state->caps_lock = !state->caps_lock;
        return false;
    default:
        break;
    }

    if (released)
        return false;

    switch (code) {
    case 0x0E: event->kind = KB_EVENT_BACKSPACE; return true;
    case 0x0F: event->kind = KB_EVENT_TAB; return true;
    case 0x1C: event->kind = KB_EVENT_ENTER; return true;
    default: break;
    }

    bool shift = state->left_shift || state->right_shift;
    char base = map_normal[code];
    char shifted = map_shifted[code];
    char ch = (shift && shifted != 0) ? shifted : base;

    if (ch >= 'a' && ch <= 'z') {
        bool uppercase = state->caps_lock ? !shift : shift;
        if (uppercase)
            ch = (char)(ch - 'a' + 'A');
    }

    if (ch == 0)
        return false;

    event->kind = KB_EVENT_CHAR;
    event->ch = ch;
    return true;
}
