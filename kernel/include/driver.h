#ifndef PAVANOS_DRIVER_H
#define PAVANOS_DRIVER_H

#include <pci.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Small driver registry for the devices PavanOS actually drives.
 *
 * A descriptor is static data: name, bus, optional PCI match and an optional
 * probe callback.  The registry copies the descriptor and owns only the small
 * run-time state (bound device, status and counters), so no allocation is
 * needed during boot and a failed probe cannot leave a dangling pointer.
 */

#define DRIVER_MAX 16
#define DRIVER_NAME_MAX 16
#define DRIVER_DETAIL_MAX 48

enum driver_bus {
    DRIVER_BUS_NONE = 0,
    DRIVER_BUS_PCI = 1,
    DRIVER_BUS_PLATFORM = 2,
    DRIVER_BUS_USB = 3,
    DRIVER_BUS_ACPI = 4,
};

enum driver_state {
    DRIVER_EMPTY = 0,
    DRIVER_REGISTERED = 1,  /* descriptor known, no device bound yet */
    DRIVER_MATCHED = 2,     /* a device matched but no probe was supplied */
    DRIVER_ACTIVE = 3,      /* probe succeeded and the device is usable */
    DRIVER_FAILED = 4,      /* probe ran and reported an error */
    DRIVER_REMOVED = 5,
};

#define DRIVER_MATCH_VENDOR   0x01u
#define DRIVER_MATCH_DEVICE   0x02u
#define DRIVER_MATCH_CLASS    0x04u
#define DRIVER_MATCH_SUBCLASS 0x08u
#define DRIVER_MATCH_PROG_IF  0x10u

struct driver_match {
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
    uint8_t mask;           /* DRIVER_MATCH_* bits; zero matches anything */
};

struct driver_device {
    enum driver_bus bus;
    uint8_t bus_number;
    uint8_t device;
    uint8_t function;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
};

struct driver {
    const char *name;
    const char *description;
    enum driver_bus bus;
    struct driver_match match;
    int (*probe)(const struct driver_device *device);
    int (*remove)(const struct driver_device *device);
};

struct driver_entry {
    struct driver driver;
    enum driver_state state;
    int status;
    bool has_device;
    struct driver_device device;
    uint32_t probes;
    uint32_t failures;
    char detail[DRIVER_DETAIL_MAX];
};

void driver_reset(void);
int driver_register(const struct driver *driver);
uint32_t driver_count(void);
const struct driver_entry *driver_at(uint32_t index);
const struct driver_entry *driver_find(const char *name);

bool driver_match_device(const struct driver_match *match,
                         const struct driver_device *device);
struct driver_device driver_device_from_pci(const struct pci_device *pci);

/* Match registered PCI drivers against a scanned table and run each probe
 * once.  Returns the number of drivers that became ACTIVE. */
int driver_probe_all(const struct pci_table *table);

/* Record a result for a driver that initialises itself (platform/USB/ACPI). */
int driver_bind(const char *name, const struct driver_device *device, int status,
                const char *detail);
int driver_note(const char *name, int status, const char *detail);

const char *driver_state_name(enum driver_state state);
const char *driver_bus_name(enum driver_bus bus);
const char *driver_status_string(int status);

#endif
