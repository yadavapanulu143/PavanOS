#ifndef PAVANOS_USB_H
#define PAVANOS_USB_H

#include <stdbool.h>
#include <stdint.h>

/*
 * USB descriptors.
 *
 * Descriptor layout and the configuration walk live in kernel/lib/usb.c and
 * have no hardware dependency, so the host tests can feed them real captures.
 */

#define USB_MAX_INTERFACES 4
#define USB_MAX_ENDPOINTS 4
#define USB_MAX_CONFIG_BYTES 512

/* Descriptor types. */
#define USB_DESC_DEVICE 0x01
#define USB_DESC_CONFIGURATION 0x02
#define USB_DESC_STRING 0x03
#define USB_DESC_INTERFACE 0x04
#define USB_DESC_ENDPOINT 0x05

/* Standard requests. */
#define USB_REQ_GET_STATUS 0x00
#define USB_REQ_CLEAR_FEATURE 0x01
#define USB_REQ_SET_ADDRESS 0x05
#define USB_REQ_GET_DESCRIPTOR 0x06
#define USB_REQ_SET_CONFIGURATION 0x09
#define USB_REQ_GET_CONFIGURATION 0x08
#define USB_REQ_GET_INTERFACE 0x0A
#define USB_REQ_SET_INTERFACE 0x0B

/* bmRequestType pieces. */
#define USB_REQ_DIR_IN 0x80
#define USB_REQ_DIR_OUT 0x00
#define USB_REQ_TYPE_STANDARD 0x00
#define USB_REQ_TYPE_CLASS 0x20
#define USB_REQ_TYPE_VENDOR 0x40
#define USB_REQ_RECIP_DEVICE 0x00
#define USB_REQ_RECIP_INTERFACE 0x01
#define USB_REQ_RECIP_ENDPOINT 0x02

/* Endpoint attributes. */
#define USB_EP_TYPE_CONTROL 0
#define USB_EP_TYPE_ISOCHRONOUS 1
#define USB_EP_TYPE_BULK 2
#define USB_EP_TYPE_INTERRUPT 3

/* Endpoint direction helper: bit 7 of bEndpointAddress. */
#define USB_EP_DIR_IN 0x80
#define USB_EP_NUMBER_MASK 0x0Fu

/* Class codes. */
#define USB_CLASS_PER_INTERFACE 0x00
#define USB_CLASS_MASS_STORAGE 0x08
#define USB_CLASS_HUB 0x09
#define USB_CLASS_HID 0x03

/* HID boot subclass and keyboard protocol. */
#define USB_HID_SUBCLASS_BOOT 0x01
#define USB_HID_PROTOCOL_KEYBOARD 0x01

/* Mass storage subclass/protocol. */
#define USB_MSC_SUBCLASS_SCSI 0x06
#define USB_MSC_PROTOCOL_BOT 0x50

/* Speeds as reported by the host controller (xHCI PORTSC). */
#define USB_SPEED_LOW 1
#define USB_SPEED_FULL 2
#define USB_SPEED_HIGH 3
#define USB_SPEED_SUPER 4

struct usb_device_descriptor {
    uint8_t length;
    uint8_t descriptor_type;
    uint16_t bcd_usb;
    uint8_t device_class;
    uint8_t device_subclass;
    uint8_t device_protocol;
    uint8_t max_packet_size0;
    uint16_t vendor_id;
    uint16_t product_id;
    uint16_t bcd_device;
    uint8_t manufacturer;
    uint8_t product;
    uint8_t serial_number;
    uint8_t configuration_count;
} __attribute__((packed));

struct usb_config_descriptor {
    uint8_t length;
    uint8_t descriptor_type;
    uint16_t total_length;
    uint8_t interface_count;
    uint8_t configuration_value;
    uint8_t configuration;
    uint8_t attributes;
    uint8_t max_power;
} __attribute__((packed));

struct usb_interface_descriptor {
    uint8_t length;
    uint8_t descriptor_type;
    uint8_t interface_number;
    uint8_t alternate_setting;
    uint8_t endpoint_count;
    uint8_t interface_class;
    uint8_t interface_subclass;
    uint8_t interface_protocol;
    uint8_t interface_string;
} __attribute__((packed));

struct usb_endpoint_descriptor {
    uint8_t length;
    uint8_t descriptor_type;
    uint8_t endpoint_address;
    uint8_t attributes;
    uint16_t max_packet_size;
    uint8_t interval;
} __attribute__((packed));

struct usb_endpoint_info {
    uint8_t address;        /* bEndpointAddress, bit 7 set for IN */
    uint8_t attributes;     /* transfer type in the low two bits */
    uint16_t max_packet;
    uint8_t interval;
};

struct usb_interface_info {
    uint8_t number;
    uint8_t alternate;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t protocol;
    uint32_t endpoint_count;
    struct usb_endpoint_info endpoints[USB_MAX_ENDPOINTS];
};

struct usb_config_info {
    uint8_t value;
    uint8_t attributes;
    uint8_t max_power;
    uint32_t interface_count;
    struct usb_interface_info interfaces[USB_MAX_INTERFACES];
};

/* Walk a configuration descriptor blob. Returns 0, or a negative USB_E* code. */
enum {
    USB_OK = 0,
    USB_EINVAL = -1,
    USB_ETRUNCATED = -2,
    USB_EFULL = -3,
    USB_ENODEV = -4,
    USB_ETIMEOUT = -5,
    USB_EIO = -6,
    USB_ESTALL = -7,
    USB_ENOSPC = -8,
    USB_ENOSYS = -9,
};

int usb_parse_config(const uint8_t *data, uint32_t length,
                     struct usb_config_info *out);

/* Find a bulk endpoint pair in an interface. Returns false when absent. */
bool usb_find_bulk_pair(const struct usb_interface_info *interface,
                        struct usb_endpoint_info *in,
                        struct usb_endpoint_info *out);

/* Find an interrupt IN endpoint in an interface. Returns false when absent. */
bool usb_find_interrupt_in(const struct usb_interface_info *interface,
                           struct usb_endpoint_info *in);

const char *usb_class_name(uint8_t class_code);
const char *usb_speed_name(uint8_t speed);
const char *usb_speed_short_name(uint8_t speed);
const char *usb_status_string(int status);

#endif
