/*
 * USB device enumeration.
 *
 * For every connected root port: reset the port, enable a slot, address the
 * device, read its descriptors, set the configuration and configure the bulk
 * endpoint pair. Hubs are not supported, so only root ports are scanned.
 */

#include <console.h>
#include <kstring.h>
#include <usb_core.h>
#include <xhci.h>

static struct usb_device devices[USB_MAX_DEVICES];
static bool ready;

static struct usb_device *free_device(void)
{
    for (int i = 0; i < USB_MAX_DEVICES; i++) {
        if (!devices[i].present)
            return &devices[i];
    }

    return 0;
}

static void copy_string(char *target, uint32_t size, const char *source)
{
    uint32_t i = 0;

    while (i + 1 < size && source[i] != '\0') {
        target[i] = source[i];
        i++;
    }

    target[i] = '\0';
}

/* UTF-16LE string descriptor to ASCII, best effort. */
static void read_string(struct usb_device *device, uint8_t index, char *target,
                        uint32_t size)
{
    target[0] = '\0';

    if (index == 0 || size < 2)
        return;

    uint8_t buffer[64];
    uint32_t transferred = 0;

    int rc = usb_control(device, USB_REQ_DIR_IN | USB_REQ_TYPE_STANDARD,
                         USB_REQ_GET_DESCRIPTOR,
                         (uint16_t)((USB_DESC_STRING << 8) | index), 0x0409,
                         buffer, sizeof(buffer), &transferred);

    if (rc != USB_OK || transferred < 2)
        return;

    uint32_t characters = (transferred - 2) / 2;

    if (characters > size - 1)
        characters = size - 1;

    for (uint32_t i = 0; i < characters; i++) {
        uint16_t value = (uint16_t)(buffer[2 + i * 2] |
                                    (buffer[3 + i * 2] << 8));

        target[i] = value < 0x80 ? (char)value : '?';
    }

    target[characters] = '\0';
}

int usb_control(struct usb_device *device, uint8_t request_type, uint8_t request,
                uint16_t value, uint16_t index, void *data, uint16_t length,
                uint32_t *transferred)
{
    if (device == 0 || !device->present)
        return USB_ENODEV;

    int rc = xhci_control(device->slot, request_type, request, value, index, data,
                          length, transferred);

    switch (rc) {
    case XHCI_OK:
        return USB_OK;
    case XHCI_ESTALL:
        return USB_ESTALL;
    case XHCI_ETIMEOUT:
        return USB_ETIMEOUT;
    case XHCI_ENOMEM:
        return USB_ENOSPC;
    default:
        return USB_EIO;
    }
}

int usb_bulk_in(struct usb_device *device, void *data, uint32_t length,
                uint32_t *transferred)
{
    if (device == 0 || !device->present || device->ep_in_id == 0)
        return USB_ENODEV;

    int rc = xhci_bulk(device->slot, device->ep_in_id, data, length, transferred);

    if (rc == XHCI_OK)
        return USB_OK;

    return rc == XHCI_ESTALL ? USB_ESTALL
                             : (rc == XHCI_ETIMEOUT ? USB_ETIMEOUT : USB_EIO);
}

int usb_bulk_out(struct usb_device *device, const void *data, uint32_t length,
                 uint32_t *transferred)
{
    if (device == 0 || !device->present || device->ep_out_id == 0)
        return USB_ENODEV;

    int rc = xhci_bulk(device->slot, device->ep_out_id, (void *)data, length,
                       transferred);

    if (rc == XHCI_OK)
        return USB_OK;

    return rc == XHCI_ESTALL ? USB_ESTALL
                             : (rc == XHCI_ETIMEOUT ? USB_ETIMEOUT : USB_EIO);
}

int usb_interrupt_poll(struct usb_device *device, void *data, uint32_t length,
                       uint32_t *transferred)
{
    if (device == 0 || !device->present || device->ep_int_in_id == 0)
        return USB_ENODEV;

    int rc = xhci_interrupt_poll(device->slot, device->ep_int_in_id, data,
                                 length, transferred);

    if (rc < 0)
        return rc == XHCI_ESTALL ? USB_ESTALL : USB_EIO;

    return rc;
}

static int read_descriptor(struct usb_device *device, uint8_t type, uint8_t index,
                           void *buffer, uint16_t length, uint32_t *transferred)
{
    return usb_control(device, USB_REQ_DIR_IN | USB_REQ_TYPE_STANDARD,
                       USB_REQ_GET_DESCRIPTOR,
                       (uint16_t)((type << 8) | index), 0, buffer, length,
                       transferred);
}

static int enumerate_port(uint32_t port, uint8_t speed)
{
    struct usb_device *device = free_device();

    if (device == 0)
        return USB_ENOSPC;

    memset(device, 0, sizeof(*device));

    uint32_t slot = 0;
    int rc = xhci_slot_enable(&slot);


    if (rc != XHCI_OK)
        return USB_EIO;

    rc = xhci_address_device(slot, (uint8_t)port, speed,
                             xhci_default_ep0_packet(speed));


    if (rc != XHCI_OK) {
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    device->present = true;
    device->slot = slot;
    device->port = (uint8_t)port;
    device->speed = speed;

    /* The first descriptor read also tells us whether the default max packet
     * size guessed from the port speed was right. */
    uint8_t header[8];
    uint32_t transferred = 0;

    rc = read_descriptor(device, USB_DESC_DEVICE, 0, header, sizeof(header),
                         &transferred);


    if (rc != USB_OK) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    if (header[7] != 0 && header[7] != 8 && speed == USB_SPEED_FULL) {
        uint8_t exponent = 3;

        while ((1u << exponent) < header[7] && exponent < 9)
            exponent++;

        if (xhci_update_ep0_packet(slot, exponent) != XHCI_OK) {
            device->present = false;
            xhci_slot_disable(slot);
            return USB_EIO;
        }
    }

    rc = read_descriptor(device, USB_DESC_DEVICE, 0, &device->descriptor,
                         sizeof(device->descriptor), &transferred);


    if (rc != USB_OK) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    /* Configuration: read the header first, then the whole blob. */
    struct usb_config_descriptor config_header;

    rc = read_descriptor(device, USB_DESC_CONFIGURATION, 0, &config_header,
                         sizeof(config_header), &transferred);


    if (rc != USB_OK || config_header.total_length < sizeof(config_header)) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    uint8_t blob[USB_MAX_CONFIG_BYTES];
    uint16_t total = config_header.total_length;

    if (total > sizeof(blob))
        total = sizeof(blob);

    rc = read_descriptor(device, USB_DESC_CONFIGURATION, 0, blob, total,
                         &transferred);

    if (rc != USB_OK) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    if (usb_parse_config(blob, total, &device->config) != USB_OK) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    /* Pick the first interface that is not an alternate setting. */
    const struct usb_interface_info *interface = 0;

    for (uint32_t i = 0; i < device->config.interface_count; i++) {
        if (device->config.interfaces[i].alternate == 0) {
            interface = &device->config.interfaces[i];
            break;
        }
    }

    if (interface == 0) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    device->interface_number = interface->number;
    device->interface_class = interface->class_code;
    device->interface_subclass = interface->subclass;
    device->interface_protocol = interface->protocol;

    rc = usb_control(device, USB_REQ_DIR_OUT | USB_REQ_TYPE_STANDARD,
                     USB_REQ_SET_CONFIGURATION, device->config.value, 0, 0, 0, 0);


    if (rc != USB_OK) {
        device->present = false;
        xhci_slot_disable(slot);
        return USB_EIO;
    }

    struct usb_endpoint_info bulk_in;
    struct usb_endpoint_info bulk_out;
    struct usb_endpoint_info interrupt_in;
    bool have_bulk = usb_find_bulk_pair(interface, &bulk_in, &bulk_out);
    bool have_interrupt = usb_find_interrupt_in(interface, &interrupt_in);

    if (have_bulk || have_interrupt) {
        int ep_rc = xhci_ep_configure(slot,
                                      have_bulk ? &bulk_in : 0,
                                      have_bulk ? &bulk_out : 0,
                                      have_interrupt ? &interrupt_in : 0,
                                      &device->ep_in_id, &device->ep_out_id);

        if (ep_rc != XHCI_OK) {
            device->present = false;
            xhci_slot_disable(slot);
            return USB_EIO;
        }

        if (have_bulk) {
            device->ep_in_max = bulk_in.max_packet;
            device->ep_out_max = bulk_out.max_packet;
        }

        if (have_interrupt) {
            device->ep_int_in_id = (uint8_t)((interrupt_in.address &
                                              USB_EP_NUMBER_MASK) * 2u + 1u);
            device->ep_int_in_max = interrupt_in.max_packet;
        }
    }

    device->mass_storage = interface->class_code == USB_CLASS_MASS_STORAGE &&
                           interface->subclass == USB_MSC_SUBCLASS_SCSI &&
                           interface->protocol == USB_MSC_PROTOCOL_BOT;

    read_string(device, device->descriptor.manufacturer, device->vendor,
                sizeof(device->vendor));
    read_string(device, device->descriptor.product, device->product,
                sizeof(device->product));

    if (device->vendor[0] == '\0')
        copy_string(device->vendor, sizeof(device->vendor), "unknown");

    if (device->product[0] == '\0')
        copy_string(device->product, sizeof(device->product), "USB device");

    device->configured = true;
    return USB_OK;
}

int usb_init(void)
{
    memset(devices, 0, sizeof(devices));
    ready = xhci_ready();

    return ready ? USB_OK : USB_ENODEV;
}

int usb_scan(void)
{
    if (!ready && !xhci_ready())
        return USB_ENODEV;

    ready = true;

    uint32_t ports = xhci_port_count();
    int found = 0;

    for (uint32_t port = 1; port <= ports; port++) {
        struct xhci_port status;

        if (xhci_port_status(port, &status) != XHCI_OK)
            continue;

        if (!status.connected)
            continue;

        bool known = false;

        for (int i = 0; i < USB_MAX_DEVICES; i++) {
            if (devices[i].present && devices[i].port == port) {
                known = true;
                break;
            }
        }

        if (known)
            continue;

        uint8_t speed = 0;
        int reset_rc = xhci_port_reset(port, &speed);


        if (reset_rc != XHCI_OK)
            continue;

        int enum_rc = enumerate_port(port, speed);


        if (enum_rc == USB_OK)
            found++;
    }

    return found;
}

int usb_poll(void)
{
    if (!ready)
        return 0;

    int removed = 0;

    for (int i = 0; i < USB_MAX_DEVICES; i++) {
        struct usb_device *device = &devices[i];

        if (!device->present)
            continue;

        struct xhci_port status;

        if (xhci_port_status(device->port, &status) != XHCI_OK ||
            !status.connected) {
            uint32_t slot = device->slot;

            memset(device, 0, sizeof(*device));
            xhci_slot_disable(slot);
            removed++;
        }
    }

    return removed;
}

int usb_device_count(void)
{
    int count = 0;

    for (int i = 0; i < USB_MAX_DEVICES; i++) {
        if (devices[i].present)
            count++;
    }

    return count;
}

struct usb_device *usb_device_at(int index)
{
    int seen = 0;

    for (int i = 0; i < USB_MAX_DEVICES; i++) {
        if (!devices[i].present)
            continue;

        if (seen == index)
            return &devices[i];

        seen++;
    }

    return 0;
}

struct usb_device *usb_device_by_slot(uint32_t slot)
{
    for (int i = 0; i < USB_MAX_DEVICES; i++) {
        if (devices[i].present && devices[i].slot == slot)
            return &devices[i];
    }

    return 0;
}

int usb_device_remove(uint32_t slot)
{
    struct usb_device *device = usb_device_by_slot(slot);

    if (device == 0)
        return USB_ENODEV;

    memset(device, 0, sizeof(*device));
    xhci_slot_disable(slot);

    return USB_OK;
}

const char *usb_device_class_name(const struct usb_device *device)
{
    if (device == 0)
        return "unknown";

    return usb_class_name(device->interface_class);
}
