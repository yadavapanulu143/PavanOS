#ifndef PAVANOS_USB_HID_H
#define PAVANOS_USB_HID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * USB HID boot keyboard.
 *
 * Only the boot-protocol report is used: 8 bytes, one modifier byte, one
 * reserved byte and six key slots.  Reports arrive on the interrupt IN endpoint
 * and are polled from the shell wait path, so the driver stays independent of
 * MSI and interrupt-controller support.  The report parser is pure logic and
 * is shared with the host tests.
 */

#define USB_HID_REPORT_BYTES 8
#define USB_HID_MAX 2
#define USB_HID_REPORT_ID 0x0100u

#define USB_HID_REQUEST_GET_REPORT 0x01
#define USB_HID_REQUEST_SET_IDLE 0x0A
#define USB_HID_REQUEST_SET_PROTOCOL 0x0B

#define USB_HID_MOD_LEFT_CTRL   0x01
#define USB_HID_MOD_LEFT_SHIFT  0x02
#define USB_HID_MOD_LEFT_ALT    0x04
#define USB_HID_MOD_LEFT_GUI    0x08
#define USB_HID_MOD_RIGHT_CTRL  0x10
#define USB_HID_MOD_RIGHT_SHIFT 0x20
#define USB_HID_MOD_RIGHT_ALT   0x40
#define USB_HID_MOD_RIGHT_GUI   0x80

struct usb_hid_state {
    uint8_t previous[USB_HID_REPORT_BYTES];
    bool have_previous;
};

struct usb_hid_info {
    bool present;
    bool ready;
    uint32_t slot;
    uint8_t port;
    uint8_t interface;
    uint64_t reports;
    uint64_t keys;
    uint64_t errors;
    uint32_t consecutive_errors;
    char last_error[40];
};

/* Translate one boot report into newly pressed characters.  Returns the number
 * of characters written, or 0 when nothing changed. */
int usb_hid_translate(const uint8_t report[USB_HID_REPORT_BYTES],
                      const uint8_t previous[USB_HID_REPORT_BYTES],
                      bool have_previous, char *out, size_t capacity);

int usb_hid_init(void);
int usb_hid_poll(void);
int usb_hid_count(void);
const struct usb_hid_info *usb_hid_at(int index);
void usb_hid_reset(void);

const char *usb_hid_status_string(int status);

#endif
