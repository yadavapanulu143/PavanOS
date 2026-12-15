/* USB diagnostics and volume management: USB, USBINFO and MOUNT. */

#include <ascii.h>
#include <block.h>
#include <console.h>
#include <kstring.h>
#include <memfs.h>
#include <pfs.h>
#include <shell_cmds.h>
#include <stdint.h>
#include <usb_core.h>
#include <usb_hid.h>
#include <usb_storage.h>
#include <volumes.h>
#include <vfs.h>
#include <xhci.h>

static void put_text(const char *text, uint32_t width)
{
    uint32_t length = 0;

    while (text[length] != '\0') {
        console_putc(text[length]);
        length++;
    }

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void format_size(uint32_t sectors, char *buffer, uint32_t size)
{
    uint64_t bytes = (uint64_t)sectors * BLOCK_SECTOR_SIZE;
    char digits[24];
    uint32_t used = 0;

    uint64_t value;
    const char *unit;

    if (bytes >= 1024u * 1024u) {
        value = bytes / (1024u * 1024u);
        unit = " MiB";
    } else if (bytes >= 1024u) {
        value = bytes / 1024u;
        unit = " KiB";
    } else {
        value = bytes;
        unit = " bytes";
    }

    if (value == 0) {
        digits[used++] = '0';
    } else {
        while (value > 0 && used < sizeof(digits)) {
            digits[used++] = (char)('0' + (value % 10));
            value /= 10;
        }
    }

    uint32_t position = 0;

    while (used > 0 && position + 1 < size)
        buffer[position++] = digits[--used];

    for (uint32_t i = 0; unit[i] != '\0' && position + 1 < size; i++)
        buffer[position++] = unit[i];

    buffer[position] = '\0';
}

int cmd_usb(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (args->count >= 2 && ascii_strieq(args->argv[1], "RESCAN")) {
        int removed = usb_poll();
        int found = usb_scan();
        int volumes = usb_storage_init();

        kprintf("Rescan: %d removed, %d new device%s, %d new volume%s\n",
                removed, found, found == 1 ? "" : "s", volumes,
                volumes == 1 ? "" : "s");
        return SHELL_CONTINUE;
    }

    if (!xhci_ready()) {
        kprintf("No xHCI controller. USB storage is unavailable.\n");
        return SHELL_CONTINUE;
    }

    const struct xhci_info *info = xhci_info();

    kprintf("xHCI %u.%u at %02x:%02x.%x, %u ports, %u slots, polled\n\n",
            info->version_major, info->version_minor, info->bus, info->device,
            info->function, (unsigned)info->max_ports,
            (unsigned)info->max_slots);

    int devices = usb_device_count();

    if (devices == 0) {
        kprintf("No USB devices attached.\n");
        return SHELL_CONTINUE;
    }

    kprintf("Port  Speed   Slot  Class          Vendor / Product\n");

    for (int i = 0; i < devices; i++) {
        const struct usb_device *device = usb_device_at(i);

        if (device == 0)
            continue;

        char port[8];
        uint32_t used = 0;
        uint32_t value = device->port;

        if (value == 0)
            port[used++] = '0';

        while (value > 0) {
            port[used++] = (char)('0' + (value % 10));
            value /= 10;
        }

        for (uint32_t k = 0; k < used; k++)
            console_putc(port[used - 1 - k]);

        for (uint32_t k = used; k < 6; k++)
            console_putc(' ');

        put_text(usb_speed_short_name(device->speed), 8);

        char slot[8];
        used = 0;
        value = device->slot;

        if (value == 0)
            slot[used++] = '0';

        while (value > 0) {
            slot[used++] = (char)('0' + (value % 10));
            value /= 10;
        }

        for (uint32_t k = 0; k < used; k++)
            console_putc(slot[used - 1 - k]);

        for (uint32_t k = used; k < 6; k++)
            console_putc(' ');

        put_text(usb_device_class_name(device), 16);
        kprintf("%s / %s\n", device->vendor, device->product);
    }

    if (volumes_count() > 0) {
        kprintf("\nVolumes:\n");
        shell_volumes_print();
    }

    return SHELL_CONTINUE;
}

int cmd_usbinfo(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (args->count < 2) {
        kprintf("Usage: USBINFO <device>\n");
        return SHELL_CONTINUE;
    }

    int index = 0;

    for (const char *p = args->argv[1]; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            kprintf("Invalid device number: %s\n", args->argv[1]);
            return SHELL_CONTINUE;
        }

        index = index * 10 + (*p - '0');
    }

    const struct usb_device *device = usb_device_at(index);

    if (device == 0) {
        kprintf("No USB device %d.\n", index);
        return SHELL_CONTINUE;
    }

    kprintf("Device %d (port %u, slot %u, %s)\n\n", index,
            (unsigned)device->port, (unsigned)device->slot,
            usb_speed_name(device->speed));

    kprintf("  Vendor          %04x (%s)\n", device->descriptor.vendor_id,
            device->vendor);
    kprintf("  Product         %04x (%s)\n", device->descriptor.product_id,
            device->product);
    kprintf("  USB version     %x.%02x\n", device->descriptor.bcd_usb >> 8,
            device->descriptor.bcd_usb & 0xFF);
    kprintf("  Device class    %u (%s)\n", device->descriptor.device_class,
            usb_class_name(device->descriptor.device_class));
    uint32_t packet0 = device->descriptor.max_packet_size0;

    if (device->speed == USB_SPEED_SUPER)
        packet0 = 1u << packet0;

    kprintf("  EP0 packet      %u bytes\n", packet0);
    kprintf("  Configurations  %u\n", device->descriptor.configuration_count);
    kprintf("  Interface       %u: class %u (%s), subclass %u, protocol %02x\n",
            device->interface_number, device->interface_class,
            usb_device_class_name(device), device->interface_subclass,
            device->interface_protocol);

    if (device->ep_in_id != 0)
        kprintf("  Bulk IN         DCI %u, %u-byte packets\n",
                device->ep_in_id, device->ep_in_max);

    if (device->ep_out_id != 0)
        kprintf("  Bulk OUT        DCI %u, %u-byte packets\n",
                device->ep_out_id, device->ep_out_max);

    for (int i = 0; i < usb_hid_count(); i++) {
        const struct usb_hid_info *hid = usb_hid_at(i);

        if (hid == 0 || hid->slot != device->slot)
            continue;

        kprintf("\nHID keyboard\n");
        kprintf("  State           %s\n", hid->ready ? "ready" : "unavailable");
        kprintf("  Reports         %u, keys %u, errors %u\n",
                (unsigned)hid->reports, (unsigned)hid->keys,
                (unsigned)hid->errors);
        kprintf("  Last error      %s\n",
                hid->last_error[0] ? hid->last_error : "none");
    }

    for (int i = 0; i < usb_storage_count(); i++) {
        const struct usb_storage_info *storage = usb_storage_at(i);

        if (storage == 0 || storage->slot != device->slot)
            continue;

        char size[20];

        format_size(storage->sector_count, size, sizeof(size));

        kprintf("\nStorage\n");
        kprintf("  Capacity        %u sectors of %u bytes (%s)\n",
                (unsigned)storage->sector_count,
                (unsigned)storage->sector_size, size);
        kprintf("  Transfers       %u reads, %u writes\n",
                (unsigned)storage->reads, (unsigned)storage->writes);
        kprintf("  Errors          %u, retries %u, last: %s\n",
                (unsigned)storage->errors, (unsigned)storage->retries,
                storage->last_error[0] ? storage->last_error : "none");
    }

    kprintf("\nController registers\n");
    xhci_dump_registers();

    return SHELL_CONTINUE;
}
