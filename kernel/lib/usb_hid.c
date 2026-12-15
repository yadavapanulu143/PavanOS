/*
 * HID boot-keyboard report translation.  Pure logic: no USB or kernel device
 * access, so the host tests exercise every key mapping.
 */

#include <usb_hid.h>

#include <kstring.h>
#include <stddef.h>

static bool key_pressed(const uint8_t report[USB_HID_REPORT_BYTES],
                        const uint8_t previous[USB_HID_REPORT_BYTES],
                        bool have_previous, uint8_t usage)
{
    bool now = false;

    for (uint32_t i = 2; i < USB_HID_REPORT_BYTES; i++) {
        if (report[i] == usage)
            now = true;
    }

    if (!now)
        return false;

    if (!have_previous)
        return true;

    for (uint32_t i = 2; i < USB_HID_REPORT_BYTES; i++) {
        if (previous[i] == usage)
            return false;
    }

    return true;
}

static char letter(uint8_t usage, bool shift)
{
    char c = (char)('a' + (usage - 0x04));

    if (shift && c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');

    return c;
}

static char digit(uint8_t usage, bool shift)
{
    static const char normal[] = "1234567890";
    static const char shifted[] = "!@#$%^&*()";
    uint32_t index = usage - 0x1E;

    return shift ? shifted[index] : normal[index];
}

static char punctuation(uint8_t usage, bool shift)
{
    switch (usage) {
    case 0x2D: return shift ? '_' : '-';
    case 0x2E: return shift ? '+' : '=';
    case 0x2F: return shift ? '{' : '[';
    case 0x30: return shift ? '|' : '\\';
    case 0x32: return shift ? ':' : ';';
    case 0x33: return shift ? '"' : '\'';
    case 0x34: return shift ? '~' : '`';
    case 0x35: return shift ? '<' : ',';
    case 0x36: return shift ? '>' : '.';
    case 0x37: return shift ? '?' : '/';
    default:   return 0;
    }
}

static char usage_to_char(uint8_t usage, bool shift)
{
    if (usage >= 0x04 && usage <= 0x1D)
        return letter(usage, shift);

    if (usage >= 0x1E && usage <= 0x27)
        return digit(usage, shift);

    switch (usage) {
    case 0x28: return '\n';
    case 0x2A: return '\b';
    case 0x2B: return '\t';
    case 0x2C: return ' ';
    default:   return punctuation(usage, shift);
    }
}

int usb_hid_translate(const uint8_t report[USB_HID_REPORT_BYTES],
                      const uint8_t previous[USB_HID_REPORT_BYTES],
                      bool have_previous, char *out, size_t capacity)
{
    if (report == NULL || out == NULL || capacity == 0)
        return 0;

    bool shift = (report[0] & (USB_HID_MOD_LEFT_SHIFT |
                               USB_HID_MOD_RIGHT_SHIFT)) != 0;
    int count = 0;

    for (uint32_t i = 2; i < USB_HID_REPORT_BYTES; i++) {
        uint8_t usage = report[i];

        if (usage == 0 || !key_pressed(report, previous, have_previous, usage))
            continue;

        char c = usage_to_char(usage, shift);

        if (c == 0)
            continue;

        if ((size_t)count + 1 >= capacity)
            break;

        out[count++] = c;
    }

    out[count] = '\0';
    return count;
}
