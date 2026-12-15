#ifndef PAVANOS_USB_CORE_H
#define PAVANOS_USB_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include <usb.h>

/*
 * USB device layer on top of the xHCI driver: port scan, address assignment,
 * descriptor reads, configuration and endpoint setup.
 */

#define USB_MAX_DEVICES 8
#define USB_STRING_LENGTH 24

struct usb_device {
    bool present;
    bool configured;
    bool mass_storage;
    uint32_t slot;
    uint8_t port;
    uint8_t speed;
    uint8_t ep_in_id;       /* xHCI endpoint id (DCI) */
    uint8_t ep_out_id;
    uint8_t ep_int_in_id;
    uint16_t ep_in_max;
    uint16_t ep_out_max;
    uint16_t ep_int_in_max;
    uint8_t interface_number;
    uint8_t interface_class;
    uint8_t interface_subclass;
    uint8_t interface_protocol;
    struct usb_device_descriptor descriptor;
    struct usb_config_info config;
    char vendor[USB_STRING_LENGTH];
    char product[USB_STRING_LENGTH];
};

int usb_init(void);
int usb_scan(void);
int usb_poll(void);
int usb_device_count(void);
struct usb_device *usb_device_at(int index);
struct usb_device *usb_device_by_slot(uint32_t slot);
int usb_device_remove(uint32_t slot);

int usb_control(struct usb_device *device, uint8_t request_type, uint8_t request,
                uint16_t value, uint16_t index, void *data, uint16_t length,
                uint32_t *transferred);
int usb_bulk_in(struct usb_device *device, void *data, uint32_t length,
                uint32_t *transferred);
int usb_bulk_out(struct usb_device *device, const void *data, uint32_t length,
                 uint32_t *transferred);

/* Polled interrupt IN: 1 = report ready, 0 = still pending, negative = error. */
int usb_interrupt_poll(struct usb_device *device, void *data, uint32_t length,
                       uint32_t *transferred);

const char *usb_device_class_name(const struct usb_device *device);

#endif
