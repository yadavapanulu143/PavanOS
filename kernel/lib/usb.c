/*
 * USB descriptor parsing. No hardware access, so the host tests can drive it
 * with descriptor blobs captured from real devices.
 */

#include <usb.h>

#include <kstring.h>

static bool length_ok(uint32_t offset, uint32_t length, uint32_t need)
{
    return offset + need <= length;
}

int usb_parse_config(const uint8_t *data, uint32_t length,
                     struct usb_config_info *out)
{
    if (data == NULL || out == NULL)
        return USB_EINVAL;

    memset(out, 0, sizeof(*out));

    if (length < sizeof(struct usb_config_descriptor))
        return USB_ETRUNCATED;

    const struct usb_config_descriptor *config =
        (const struct usb_config_descriptor *)data;

    if (config->descriptor_type != USB_DESC_CONFIGURATION || config->length < 9)
        return USB_EINVAL;

    uint32_t total = config->total_length;

    if (total < config->length)
        return USB_ETRUNCATED;

    if (total > length)
        total = length;

    out->value = config->configuration_value;
    out->attributes = config->attributes;
    out->max_power = config->max_power;

    struct usb_interface_info *current = NULL;
    uint32_t offset = config->length;

    while (offset + 2 <= total) {
        const uint8_t *descriptor = data + offset;
        uint8_t descriptor_length = descriptor[0];
        uint8_t descriptor_type = descriptor[1];

        if (descriptor_length < 2)
            return USB_ETRUNCATED;

        if (!length_ok(offset, total, descriptor_length))
            return USB_ETRUNCATED;

        if (descriptor_type == USB_DESC_INTERFACE) {
            if (descriptor_length < sizeof(struct usb_interface_descriptor))
                return USB_ETRUNCATED;

            if (out->interface_count >= USB_MAX_INTERFACES)
                return USB_EFULL;

            const struct usb_interface_descriptor *ifd =
                (const struct usb_interface_descriptor *)descriptor;

            current = &out->interfaces[out->interface_count++];
            current->number = ifd->interface_number;
            current->alternate = ifd->alternate_setting;
            current->class_code = ifd->interface_class;
            current->subclass = ifd->interface_subclass;
            current->protocol = ifd->interface_protocol;
        } else if (descriptor_type == USB_DESC_ENDPOINT) {
            if (descriptor_length < sizeof(struct usb_endpoint_descriptor))
                return USB_ETRUNCATED;

            if (current == NULL)
                return USB_EINVAL;

            if (current->endpoint_count >= USB_MAX_ENDPOINTS)
                return USB_EFULL;

            const struct usb_endpoint_descriptor *epd =
                (const struct usb_endpoint_descriptor *)descriptor;
            struct usb_endpoint_info *endpoint =
                &current->endpoints[current->endpoint_count++];

            endpoint->address = epd->endpoint_address;
            endpoint->attributes = epd->attributes;
            endpoint->max_packet = epd->max_packet_size;
            endpoint->interval = epd->interval;
        }

        offset += descriptor_length;
    }

    return USB_OK;
}

bool usb_find_bulk_pair(const struct usb_interface_info *interface,
                        struct usb_endpoint_info *in,
                        struct usb_endpoint_info *out)
{
    bool have_in = false;
    bool have_out = false;

    if (interface == NULL)
        return false;

    for (uint32_t i = 0; i < interface->endpoint_count; i++) {
        const struct usb_endpoint_info *endpoint = &interface->endpoints[i];

        if ((endpoint->attributes & 0x3u) != USB_EP_TYPE_BULK)
            continue;

        if ((endpoint->address & USB_EP_DIR_IN) != 0) {
            if (in != NULL && !have_in) {
                *in = *endpoint;
                have_in = true;
            }
        } else if (out != NULL && !have_out) {
            *out = *endpoint;
            have_out = true;
        }
    }

    if (in != NULL && !have_in)
        return false;

    if (out != NULL && !have_out)
        return false;

    return true;
}

bool usb_find_interrupt_in(const struct usb_interface_info *interface,
                           struct usb_endpoint_info *in)
{
    if (interface == NULL || in == NULL)
        return false;

    for (uint32_t i = 0; i < interface->endpoint_count; i++) {
        const struct usb_endpoint_info *endpoint = &interface->endpoints[i];

        if ((endpoint->attributes & 0x3u) == USB_EP_TYPE_INTERRUPT &&
            (endpoint->address & USB_EP_DIR_IN) != 0) {
            *in = *endpoint;
            return true;
        }
    }

    return false;
}

const char *usb_class_name(uint8_t class_code)
{
    switch (class_code) {
    case 0x00: return "per interface";
    case 0x01: return "audio";
    case 0x02: return "communications";
    case 0x03: return "human interface";
    case 0x05: return "physical";
    case 0x06: return "image";
    case 0x07: return "printer";
    case 0x08: return "mass storage";
    case 0x09: return "hub";
    case 0x0A: return "CDC data";
    case 0x0B: return "smart card";
    case 0x0D: return "content security";
    case 0x0E: return "video";
    case 0x0F: return "personal healthcare";
    case 0x10: return "audio/video";
    case 0x11: return "billboard";
    case 0x12: return "USB bridge";
    case 0xDC: return "diagnostic";
    case 0xE0: return "wireless";
    case 0xEF: return "miscellaneous";
    case 0xFE: return "application specific";
    case 0xFF: return "vendor specific";
    default:   return "unknown";
    }
}

const char *usb_speed_name(uint8_t speed)
{
    switch (speed) {
    case USB_SPEED_LOW:   return "1.5 Mbit/s (low)";
    case USB_SPEED_FULL:  return "12 Mbit/s (full)";
    case USB_SPEED_HIGH:  return "480 Mbit/s (high)";
    case USB_SPEED_SUPER: return "5 Gbit/s (super)";
    default:              return "unknown";
    }
}

const char *usb_speed_short_name(uint8_t speed)
{
    switch (speed) {
    case USB_SPEED_LOW:   return "low";
    case USB_SPEED_FULL:  return "full";
    case USB_SPEED_HIGH:  return "high";
    case USB_SPEED_SUPER: return "super";
    default:              return "?";
    }
}

const char *usb_status_string(int status)
{
    switch (status) {
    case USB_OK:        return "ok";
    case USB_EINVAL:    return "invalid argument";
    case USB_ETRUNCATED: return "truncated descriptor";
    case USB_EFULL:     return "descriptor table full";
    case USB_ENODEV:    return "no such device";
    case USB_ETIMEOUT:  return "transfer timed out";
    case USB_EIO:       return "transfer error";
    case USB_ESTALL:    return "endpoint stalled";
    case USB_ENOSPC:    return "out of space";
    case USB_ENOSYS:    return "not supported";
    default:            return "unknown error";
    }
}
