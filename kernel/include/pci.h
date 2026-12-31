#ifndef PAVANOS_PCI_H
#define PAVANOS_PCI_H

#include <stdbool.h>
#include <stdint.h>

/*
 * PCI configuration space access and enumeration.
 *
 * The scanning, decoding and naming logic lives in kernel/lib/pci.c and talks
 * to the bus through struct pci_bus_ops, so it can be driven by the real
 * 0xCF8/0xCFC CAM backend in the kernel and by a fake backend in the host
 * tests. Nothing in this header touches I/O ports.
 */

#define PCI_MAX_DEVICES 64
#define PCI_MAX_BARS 6
#define PCI_VENDOR_ID 0x00
#define PCI_DEVICE_ID 0x02
#define PCI_COMMAND 0x04
#define PCI_REVISION 0x08
#define PCI_PROG_IF 0x09
#define PCI_SUBCLASS 0x0A
#define PCI_CLASS 0x0B
#define PCI_HEADER_TYPE 0x0E
#define PCI_BAR0 0x10
#define PCI_INTERRUPT_LINE 0x3C
#define PCI_STATUS 0x06
#define PCI_CAPABILITY_LIST 0x34

#define PCI_STATUS_CAPABILITIES 0x0010u
#define PCI_CAP_ID_PM 0x01u
#define PCI_CAP_ID_MAX 48u
#define PCI_PM_CTRL 0x04u
#define PCI_PM_CTRL_STATE_MASK 0x0003u
#define PCI_PM_STATE_D0 0x0000u

#define PCI_COMMAND_IO 0x0001u
#define PCI_COMMAND_MEMORY 0x0002u
#define PCI_COMMAND_BUS_MASTER 0x0004u
#define PCI_COMMAND_INTX_DISABLE 0x0400u

#define PCI_HEADER_MULTI_FUNCTION 0x80u
#define PCI_HEADER_TYPE_MASK 0x7Fu
#define PCI_HEADER_DEVICE 0x00u
#define PCI_HEADER_BRIDGE 0x01u
#define PCI_HEADER_CARDBUS 0x02u

/* Class codes the kernel cares about. */
#define PCI_CLASS_STORAGE 0x01u
#define PCI_CLASS_NETWORK 0x02u
#define PCI_CLASS_DISPLAY 0x03u
#define PCI_CLASS_BRIDGE 0x06u
#define PCI_CLASS_SERIAL_BUS 0x0Cu

#define PCI_SUBCLASS_USB 0x03u
#define PCI_SUBCLASS_SATA 0x06u
#define PCI_SATA_PROG_IF_AHCI 0x01u
#define PCI_SUBCLASS_NVME 0x08u
#define PCI_NVME_PROG_IF 0x02u

/* Programming interfaces of the USB serial bus subclass. */
#define PCI_USB_PROG_IF_UHCI 0x00u
#define PCI_USB_PROG_IF_OHCI 0x10u
#define PCI_USB_PROG_IF_EHCI 0x20u
#define PCI_USB_PROG_IF_XHCI 0x30u
#define PCI_USB_PROG_IF_OTHER 0x80u
#define PCI_USB_PROG_IF_NONE 0xFEu

#define PCI_MAX_BUS 256u
#define PCI_MAX_SLOT 32u
#define PCI_MAX_FUNCTION 8u

struct pci_address {
    uint8_t bus;
    uint8_t device;
    uint8_t function;
};

struct pci_bar {
    uint64_t address;
    uint64_t size;          /* 0 when the BAR is not implemented */
    bool is_io;
    bool is_64bit;
    bool prefetchable;
};

struct pci_device {
    struct pci_address address;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t revision;
    uint8_t prog_if;
    uint8_t subclass;
    uint8_t class_code;
    uint8_t header_type;
    uint8_t interrupt_line;
    uint8_t interrupt_pin;
    struct pci_bar bars[PCI_MAX_BARS];
};

struct pci_table {
    struct pci_device devices[PCI_MAX_DEVICES];
    uint32_t count;
    uint32_t scanned;       /* functions that answered, including the ones
                             * dropped because the table was full */
    bool truncated;
};

/* Bus access backend: 32-bit configuration reads and writes. */
struct pci_bus_ops {
    uint32_t (*read32)(void *ctx, struct pci_address address, uint8_t offset);
    void (*write32)(void *ctx, struct pci_address address, uint8_t offset,
                    uint32_t value);
    void *ctx;
};

/* Configuration address word for the legacy 0xCF8/0xCFC mechanism. */
uint32_t pci_config_address(struct pci_address address, uint8_t offset);

/* Accessors: unaligned offsets are rounded down to the dword boundary. */
uint32_t pci_read32(const struct pci_bus_ops *ops, struct pci_address address,
                    uint8_t offset);
uint16_t pci_read16(const struct pci_bus_ops *ops, struct pci_address address,
                    uint8_t offset);
uint8_t pci_read8(const struct pci_bus_ops *ops, struct pci_address address,
                  uint8_t offset);
void pci_write32(const struct pci_bus_ops *ops, struct pci_address address,
                 uint8_t offset, uint32_t value);
void pci_write16(const struct pci_bus_ops *ops, struct pci_address address,
                 uint8_t offset, uint16_t value);

bool pci_address_equal(struct pci_address a, struct pci_address b);
bool pci_device_present(const struct pci_bus_ops *ops, struct pci_address address);

/* Decode a BAR pair (the second word is used for 64-bit memory BARs). */
struct pci_bar pci_bar_decode(uint32_t bar, uint32_t bar_next);

/* Size a BAR by writing all ones. Restores the original value. */
int pci_bar_probe(const struct pci_bus_ops *ops, struct pci_address address,
                  uint32_t index, struct pci_bar *out);

/* Scan the bus tree. Returns the number of devices stored in the table. */
int pci_enumerate(const struct pci_bus_ops *ops, struct pci_table *table);

/* Enable memory decoding, bus mastering and clear INTx disable. */
int pci_enable_device(const struct pci_bus_ops *ops,
                      const struct pci_device *device);

/*
 * Walk the capability list for `id`.  Returns the configuration offset of the
 * capability, or -1 when the device has no capability list or no match.  The
 * walk is bounded and never follows a pointer outside 0x40..0xFF.
 */
int pci_find_capability(const struct pci_bus_ops *ops,
                        struct pci_address address, uint8_t id);

/*
 * Put the function into PCI power state D0 when it advertises a PM
 * capability.  Returns 0 when the device is in D0 (or has no PM capability).
 */
int pci_set_power_d0(const struct pci_bus_ops *ops, struct pci_address address);

/* Lookup helpers. */
const struct pci_device *pci_find_class(const struct pci_table *table,
                                        uint8_t class_code, uint8_t subclass);
const struct pci_device *pci_find_device(const struct pci_table *table,
                                         uint16_t vendor_id, uint16_t device_id);
bool pci_is_usb_controller(const struct pci_device *device);
bool pci_is_ahci_controller(const struct pci_device *device);
const struct pci_device *pci_find_class_prog_if(const struct pci_table *table,
                                                uint8_t class_code,
                                                uint8_t subclass,
                                                uint8_t prog_if);
const char *pci_class_name(uint8_t class_code, uint8_t subclass);
const char *pci_usb_prog_if_name(uint8_t prog_if);
const char *pci_header_type_name(uint8_t header_type);

/* Format "00:1d.0" into buffer; returns buffer. */
char *pci_format_address(struct pci_address address, char *buffer,
                         uint32_t size);

#endif
