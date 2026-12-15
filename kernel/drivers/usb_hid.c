/*
 * USB HID boot keyboard over a polled interrupt IN endpoint.
 *
 * The xHCI controller is polled, not interrupt driven: a transfer is queued and
 * its completion is checked from a background USBHID task and from the shell
 * wait path.  GET_REPORT was rejected because QEMU NAKs it while no key is
 * pressed, which turns every idle poll into a timeout and eventually leaves a
 * stale transfer behind.
 */

#include <usb_hid.h>

#include <keyboard.h>
#include <kstring.h>
#include <pit.h>
#include <sched.h>
#include <usb_core.h>

static struct usb_hid_info hids[USB_HID_MAX];
static struct usb_hid_state states[USB_HID_MAX];
static int hid_count;
static uint64_t last_poll_tick;

static void set_error(struct usb_hid_info *hid, const char *text)
{
    size_t i = 0;

    if (text != NULL) {
        while (text[i] != '\0' && i + 1 < sizeof(hid->last_error)) {
            hid->last_error[i] = text[i];
            i++;
        }
    }

    hid->last_error[i] = '\0';
}

static bool is_boot_keyboard(const struct usb_device *device)
{
    return device != NULL && device->present &&
           device->interface_class == USB_CLASS_HID &&
           device->interface_subclass == USB_HID_SUBCLASS_BOOT &&
           device->interface_protocol == USB_HID_PROTOCOL_KEYBOARD;
}

void usb_hid_reset(void)
{
    memset(hids, 0, sizeof(hids));
    memset(states, 0, sizeof(states));
    hid_count = 0;
    last_poll_tick = 0;
}

int usb_hid_init(void)
{
    usb_hid_reset();

    int devices = usb_device_count();

    for (int i = 0; i < devices && hid_count < USB_HID_MAX; i++) {
        struct usb_device *device = usb_device_at(i);

        if (!is_boot_keyboard(device))
            continue;

        if (device->ep_int_in_id == 0) {
            struct usb_hid_info *hid = &hids[hid_count++];

            hid->present = true;
            hid->slot = device->slot;
            hid->port = device->port;
            hid->interface = device->interface_number;
            hid->errors = 1;
            set_error(hid, "no interrupt IN endpoint");
            continue;
        }

        uint32_t transferred = 0;
        int rc = usb_control(device,
                             USB_REQ_DIR_OUT | USB_REQ_TYPE_CLASS |
                                 USB_REQ_RECIP_INTERFACE,
                             USB_HID_REQUEST_SET_PROTOCOL,
                             1, device->interface_number, NULL, 0,
                             &transferred);

        if (rc != USB_OK) {
            struct usb_hid_info *hid = &hids[hid_count++];

            hid->present = true;
            hid->slot = device->slot;
            hid->port = device->port;
            hid->interface = device->interface_number;
            hid->errors = 1;
            set_error(hid, "SET_PROTOCOL failed");
            continue;
        }

        (void)usb_control(device,
                          USB_REQ_DIR_OUT | USB_REQ_TYPE_CLASS |
                              USB_REQ_RECIP_INTERFACE,
                          USB_HID_REQUEST_SET_IDLE, 0,
                          device->interface_number, NULL, 0, &transferred);

        struct usb_hid_info *hid = &hids[hid_count++];

        hid->present = true;
        hid->ready = true;
        hid->slot = device->slot;
        hid->port = device->port;
        hid->interface = device->interface_number;
        set_error(hid, "ready");
    }

    return hid_count;
}

static struct usb_device *device_for(const struct usb_hid_info *hid)
{
    struct usb_device *device = usb_device_by_slot(hid->slot);

    if (device == NULL || !device->present)
        return NULL;

    return device;
}

int usb_hid_poll(void)
{
    if (hid_count == 0)
        return 0;

    /* A background poller and the shell can both call this; keep the
     * interrupt-transfer state and the report parser atomic. */
    sched_preempt_disable();

    uint64_t now = pit_ticks();

    /* One poll per scheduler tick is enough for a boot keyboard. */
    if (last_poll_tick != 0 && now == last_poll_tick) {
        sched_preempt_enable();
        return 0;
    }

    last_poll_tick = now;

    int injected = 0;

    for (int i = 0; i < hid_count; i++) {
        struct usb_hid_info *hid = &hids[i];

        if (!hid->present || !hid->ready)
            continue;

        struct usb_device *device = device_for(hid);

        if (device == NULL) {
            hid->present = false;
            hid->ready = false;
            set_error(hid, "device removed");
            continue;
        }

        uint8_t report[USB_HID_REPORT_BYTES];
        uint32_t transferred = 0;
        int rc = usb_interrupt_poll(device, report, sizeof(report),
                                    &transferred);

        if (rc < 0) {
            hid->errors++;
            hid->consecutive_errors++;
            set_error(hid, usb_status_string(rc));

            if (hid->consecutive_errors >= 16) {
                hid->ready = false;
                set_error(hid, "disabled after repeated errors");
            }

            continue;
        }

        if (rc == 0)
            continue;

        if (transferred < USB_HID_REPORT_BYTES) {
            hid->errors++;
            set_error(hid, "short report");
            continue;
        }

        hid->consecutive_errors = 0;
        hid->reports++;

        char chars[USB_HID_REPORT_BYTES];
        int count = usb_hid_translate(report, states[i].previous,
                                      states[i].have_previous, chars,
                                      sizeof(chars));

        memcpy(states[i].previous, report, USB_HID_REPORT_BYTES);
        states[i].have_previous = true;

        for (int k = 0; k < count; k++) {
            if (keyboard_inject_char(chars[k])) {
                hid->keys++;
                injected++;
            }
        }
    }

    sched_preempt_enable();
    return injected;
}

int usb_hid_count(void)
{
    return hid_count;
}

const struct usb_hid_info *usb_hid_at(int index)
{
    if (index < 0 || index >= hid_count)
        return NULL;

    return &hids[index];
}

const char *usb_hid_status_string(int status)
{
    switch (status) {
    case 0:  return "ok";
    case -1: return "invalid argument";
    case -2: return "no device";
    case -3: return "out of space";
    case -4: return "timeout";
    case -5: return "transfer error";
    case -6: return "stalled";
    case -7: return "not ready";
    default: return "unknown error";
    }
}
