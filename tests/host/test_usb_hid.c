/* Host tests for USB HID boot-keyboard report translation. */

#include <usb_hid.h>

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

static void report(uint8_t out[USB_HID_REPORT_BYTES], uint8_t modifiers,
                   uint8_t key1, uint8_t key2)
{
    memset(out, 0, USB_HID_REPORT_BYTES);
    out[0] = modifiers;
    out[2] = key1;
    out[3] = key2;
}

static void test_letters_and_digits(void)
{
    uint8_t zero[USB_HID_REPORT_BYTES] = { 0 };
    uint8_t now[USB_HID_REPORT_BYTES];
    char text[16];

    report(now, 0, 0x04, 0);            /* a */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(strcmp(text, "a") == 0);

    report(now, USB_HID_MOD_LEFT_SHIFT, 0x04, 0);
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(strcmp(text, "A") == 0);

    report(now, USB_HID_MOD_RIGHT_SHIFT, 0x1E, 0);   /* ! */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(strcmp(text, "!") == 0);

    report(now, 0, 0x1E, 0x27);         /* 1 and 0 */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 2);
    CHECK(strcmp(text, "10") == 0);

    report(now, 0, 0x2C, 0);            /* space */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(strcmp(text, " ") == 0);
}

static void test_press_release(void)
{
    uint8_t previous[USB_HID_REPORT_BYTES];
    uint8_t now[USB_HID_REPORT_BYTES];
    char text[8];

    report(previous, 0, 0x04, 0);
    report(now, 0, 0x04, 0);
    CHECK(usb_hid_translate(now, previous, true, text, sizeof(text)) == 0);

    report(now, 0, 0x05, 0);            /* b while a is held */
    CHECK(usb_hid_translate(now, previous, true, text, sizeof(text)) == 1);
    CHECK(strcmp(text, "b") == 0);

    report(previous, 0, 0x05, 0);
    report(now, 0, 0, 0);               /* release */
    CHECK(usb_hid_translate(now, previous, true, text, sizeof(text)) == 0);

    report(previous, 0, 0, 0);
    report(now, 0, 0x05, 0);            /* press again */
    CHECK(usb_hid_translate(now, previous, true, text, sizeof(text)) == 1);
    CHECK(strcmp(text, "b") == 0);
}

static void test_special_and_punctuation(void)
{
    uint8_t zero[USB_HID_REPORT_BYTES] = { 0 };
    uint8_t now[USB_HID_REPORT_BYTES];
    char text[8];

    report(now, 0, 0x28, 0);            /* enter */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '\n');

    report(now, 0, 0x2A, 0);            /* backspace */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '\b');

    report(now, 0, 0x2B, 0);            /* tab */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '\t');

    report(now, 0, 0x2D, 0);            /* - */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '-');

    report(now, USB_HID_MOD_LEFT_SHIFT, 0x2F, 0);   /* { */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '{');

    report(now, 0, 0x30, 0);            /* backslash */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '\\');

    report(now, USB_HID_MOD_LEFT_SHIFT, 0x33, 0);   /* quote */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '"');

    report(now, USB_HID_MOD_LEFT_SHIFT, 0x37, 0);   /* ? */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 1);
    CHECK(text[0] == '?');
}

static void test_edges(void)
{
    uint8_t zero[USB_HID_REPORT_BYTES] = { 0 };
    uint8_t now[USB_HID_REPORT_BYTES];
    char text[8];

    report(now, 0, 0x39, 0);            /* caps lock is ignored */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 0);

    report(now, 0, 0xE0, 0);            /* modifier usage is ignored */
    CHECK(usb_hid_translate(now, zero, false, text, sizeof(text)) == 0);

    report(now, 0, 0x04, 0);
    CHECK(usb_hid_translate(now, zero, false, text, 1) == 0);
    CHECK(usb_hid_translate(now, zero, false, text, 2) == 1);
    CHECK(strcmp(text, "a") == 0);

    CHECK(usb_hid_translate(NULL, zero, false, text, sizeof(text)) == 0);
    CHECK(usb_hid_translate(now, zero, false, NULL, sizeof(text)) == 0);
    CHECK(usb_hid_translate(now, zero, false, text, 0) == 0);
}

int main(void)
{
    test_letters_and_digits();
    test_press_release();
    test_special_and_punctuation();
    test_edges();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
