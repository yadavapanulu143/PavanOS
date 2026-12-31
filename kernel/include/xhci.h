#ifndef PAVANOS_XHCI_H
#define PAVANOS_XHCI_H

#include <stdbool.h>
#include <stdint.h>
#include <usb.h>

/*
 * xHCI host controller driver.
 *
 * The controller runs in polled mode: USBCMD.INTE is cleared, so the hardware
 * never raises an interrupt, and every event is drained from the event ring by
 * the waiting code. That keeps the driver independent of MSI/APIC support,
 * which PavanOS does not have yet. The event ring handling itself is the same
 * code an interrupt handler would run (consume, advance ERDP, clear EHB).
 */

#define XHCI_MAX_SLOTS 64
#define XHCI_MAX_PORTS 32
#define XHCI_RING_TRBS 256
#define XHCI_EVENT_TRBS 256
#define XHCI_DEFAULT_TIMEOUT_MS 1000
#define XHCI_RESET_TIMEOUT_MS 500

/* PORTSC bits. */
#define XHCI_PORTSC_CCS 0x00000001u
#define XHCI_PORTSC_PED 0x00000002u
#define XHCI_PORTSC_PR 0x00000010u
#define XHCI_PORTSC_PLS_MASK 0x000001E0u
#define XHCI_PORTSC_PP 0x00000200u
#define XHCI_PORTSC_SPEED_MASK 0x00003C00u
#define XHCI_PORTSC_SPEED_SHIFT 10
#define XHCI_PORTSC_CSC 0x00020000u
#define XHCI_PORTSC_PEC 0x00040000u
#define XHCI_PORTSC_WRC 0x00080000u
#define XHCI_PORTSC_OCC 0x00100000u
#define XHCI_PORTSC_PRC 0x00200000u
#define XHCI_PORTSC_PLC 0x00400000u
#define XHCI_PORTSC_CEC 0x00800000u
#define XHCI_PORTSC_WRITE_CLEAR 0x00FE0000u

enum {
    XHCI_OK = 0,
    XHCI_EINVAL = -1,
    XHCI_ENODEV = -2,
    XHCI_ENOMEM = -3,
    XHCI_ETIMEOUT = -4,
    XHCI_EIO = -5,
    XHCI_ESTALL = -6,
    XHCI_ENOTREADY = -7,
    XHCI_EFULL = -8,
    XHCI_EBUSY = -9,
};

struct xhci_info {
    bool present;
    bool running;
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint16_t vendor_id;
    uint16_t device_id;
    uint64_t mmio_phys;
    uint64_t mmio_size;
    uint8_t version_major;
    uint8_t version_minor;
    uint32_t max_slots;
    uint32_t max_ports;
    uint32_t max_interrupters;
    uint32_t scratchpad_buffers;
    bool address64;
    bool context64;
    uint32_t port_power_control;
    uint8_t stage;          /* enum xhci_stage: how far init() got */
    int last_status;        /* XHCI_* result of the last init step */
    bool legacy_handoff;    /* firmware handed the controller over */
    bool halt_wait;         /* the controller reached Halted before reset */
    uint64_t events;
    uint64_t commands;
    uint64_t transfers;
    uint64_t timeouts;
    uint64_t errors;
};

/* Init progress, reported by USBINFO so a physical failure is diagnosable. */
enum xhci_stage {
    XHCI_STAGE_NONE = 0,
    XHCI_STAGE_BAR,         /* BAR probed and mapped */
    XHCI_STAGE_POWER,       /* PCI power state D0 requested */
    XHCI_STAGE_CAPS,        /* CAPLENGTH/RTSOFF/DBOFF validated */
    XHCI_STAGE_HANDOFF,     /* BIOS/OS ownership handoff */
    XHCI_STAGE_HALT,        /* controller halted before the reset */
    XHCI_STAGE_RESET,       /* HCRST completed */
    XHCI_STAGE_RINGS,       /* DCBAA, command and event rings programmed */
    XHCI_STAGE_START,       /* USBCMD.RS accepted */
    XHCI_STAGE_COMMAND,     /* first No-Op command completed */
    XHCI_STAGE_READY,
};

struct xhci_port {
    uint32_t index;
    uint32_t portsc;
    bool connected;
    bool enabled;
    bool powered;
    uint8_t speed;
    bool changed;
};

int xhci_init(void);
bool xhci_ready(void);
const struct xhci_info *xhci_info(void);
uint32_t xhci_port_count(void);
int xhci_port_status(uint32_t port, struct xhci_port *out);
int xhci_port_reset(uint32_t port, uint8_t *speed);
void xhci_port_clear_changes(uint32_t port);

int xhci_slot_enable(uint32_t *slot);
int xhci_slot_disable(uint32_t slot);
int xhci_address_device(uint32_t slot, uint8_t port, uint8_t speed,
                        uint8_t max_packet0);
int xhci_update_ep0_packet(uint32_t slot, uint8_t max_packet0);
int xhci_ep_configure(uint32_t slot, const struct usb_endpoint_info *in,
                      const struct usb_endpoint_info *out,
                      const struct usb_endpoint_info *interrupt_in,
                      uint8_t *in_id, uint8_t *out_id);
int xhci_control(uint32_t slot, uint8_t request_type, uint8_t request,
                 uint16_t value, uint16_t index, void *data, uint16_t length,
                 uint32_t *transferred);
int xhci_bulk(uint32_t slot, uint8_t endpoint_id, void *data, uint32_t length,
              uint32_t *transferred);

/* Polled interrupt IN.  The first call queues a transfer and returns 0; later
 * calls return 0 while the device NAKs, 1 when a report arrived, or a negative
 * XHCI_* error. */
int xhci_interrupt_poll(uint32_t slot, uint8_t endpoint_id, void *data,
                        uint32_t length, uint32_t *transferred);
int xhci_endpoint_reset(uint32_t slot, uint8_t endpoint_id);

/* Endpoint 0 max packet size for a port speed, as a power of two. */
uint8_t xhci_default_ep0_packet(uint8_t speed);

const char *xhci_status_string(int status);
const char *xhci_stage_string(uint8_t stage);
void xhci_dump_registers(void);

#endif
