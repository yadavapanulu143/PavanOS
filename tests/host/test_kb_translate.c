/* Host-side unit tests for the PS/2 scancode translator. */

#include <kb_translate.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static int checks;
static int failures;

static void check_char(const char *name, struct kb_state *state, uint8_t scancode,
                       char expected)
{
    struct kb_event event;

    checks++;
    if (!kb_translate(scancode, state, &event)) {
        printf("FAIL %-34s scancode 0x%02X produced no event\n", name, scancode);
        failures++;
        return;
    }

    if (event.kind != KB_EVENT_CHAR || event.ch != expected) {
        printf("FAIL %-34s scancode 0x%02X gave kind=%d ch=0x%02X, expected '%c'\n",
               name, scancode, (int)event.kind, (unsigned char)event.ch, expected);
        failures++;
    }
}

static void check_event(const char *name, struct kb_state *state, uint8_t scancode,
                        enum kb_event_kind expected)
{
    struct kb_event event;

    checks++;
    if (!kb_translate(scancode, state, &event) || event.kind != expected) {
        printf("FAIL %-34s scancode 0x%02X gave kind=%d, expected kind=%d\n",
               name, scancode, (int)event.kind, (int)expected);
        failures++;
    }
}

static void check_none(const char *name, struct kb_state *state, uint8_t scancode)
{
    struct kb_event event;

    checks++;
    if (kb_translate(scancode, state, &event)) {
        printf("FAIL %-34s scancode 0x%02X unexpectedly produced kind=%d\n",
               name, scancode, (int)event.kind);
        failures++;
    }
}

static void test_letters_and_digits(void)
{
    struct kb_state state = {0};

    check_char("letter a", &state, 0x1E, 'a');
    check_char("letter w", &state, 0x11, 'w');
    check_char("letter m", &state, 0x32, 'm');
    check_char("letter q", &state, 0x10, 'q');
    check_char("digit 1", &state, 0x02, '1');
    check_char("digit 0", &state, 0x0B, '0');
    check_char("space", &state, 0x39, ' ');
    check_char("punctuation ;", &state, 0x27, ';');
}

static void test_shift(void)
{
    struct kb_state state = {0};

    check_none("left shift press", &state, 0x2A);
    check_char("shift + a", &state, 0x1E, 'A');
    check_none("left shift release", &state, 0xAA);
    check_char("plain a after release", &state, 0x1E, 'a');

    check_none("right shift press", &state, 0x36);
    check_char("right shift + b", &state, 0x30, 'B');
    check_none("right shift release", &state, 0xB6);
    check_char("plain b after release", &state, 0x30, 'b');

    check_none("left shift again", &state, 0x2A);
    check_char("shift + 2 is @", &state, 0x03, '@');
    check_char("shift + minus is _", &state, 0x0C, '_');
    check_char("shift + bracket is {", &state, 0x1A, '{');
    check_char("shift + quote is dquote", &state, 0x28, '"');
    check_char("shift + backslash is pipe", &state, 0x2B, '|');
    check_char("shift + comma is less", &state, 0x33, '<');
    check_none("left shift release", &state, 0xAA);
    check_char("plain bracket", &state, 0x1A, '[');
    check_char("plain backslash", &state, 0x2B, '\\');
}

static void test_caps_lock(void)
{
    struct kb_state state = {0};

    check_none("caps lock on", &state, 0x3A);
    check_char("caps a is A", &state, 0x1E, 'A');
    check_char("caps digit unchanged", &state, 0x02, '1');
    check_none("caps lock release ignored", &state, 0xBA);
    check_char("caps still on after release", &state, 0x1E, 'A');

    check_none("shift press with caps", &state, 0x2A);
    check_char("caps + shift is lowercase", &state, 0x1E, 'a');
    check_none("shift release with caps", &state, 0xAA);
    check_char("caps still uppercase", &state, 0x1E, 'A');

    check_none("caps lock off", &state, 0x3A);
    check_char("lowercase after caps off", &state, 0x1E, 'a');
}

static void test_control_keys(void)
{
    struct kb_state state = {0};

    check_event("enter", &state, 0x1C, KB_EVENT_ENTER);
    check_event("backspace", &state, 0x0E, KB_EVENT_BACKSPACE);
    check_event("tab", &state, 0x0F, KB_EVENT_TAB);
}

static void test_ignored_scancodes(void)
{
    struct kb_state state = {0};

    check_none("letter release", &state, 0x9E);
    check_none("F1 unmapped", &state, 0x3B);
    check_none("extended prefix", &state, 0xE0);
    check_none("extended arrow up", &state, 0x48);
    check_char("normal key after extended", &state, 0x1E, 'a');
    check_none("ctrl press", &state, 0x1D);
    check_none("alt press", &state, 0x38);
}

int main(void)
{
    test_letters_and_digits();
    test_shift();
    test_caps_lock();
    test_control_keys();
    test_ignored_scancodes();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
