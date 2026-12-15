/*
 * Driver registry and PCI matching.  Pure logic; hardware probes are supplied
 * by the driver modules through the descriptor callback.
 */

#include <driver.h>

#include <kstring.h>
#include <stddef.h>

static struct driver_entry entries[DRIVER_MAX];

static void copy_text(char *target, size_t size, const char *source)
{
    size_t i = 0;

    if (size == 0)
        return;

    while (source != NULL && source[i] != '\0' && i + 1 < size) {
        target[i] = source[i];
        i++;
    }

    target[i] = '\0';
}

void driver_reset(void)
{
    memset(entries, 0, sizeof(entries));
}

int driver_register(const struct driver *driver)
{
    if (driver == NULL || driver->name == NULL || driver->name[0] == '\0')
        return -1;

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        if (entries[i].state != DRIVER_EMPTY &&
            strcmp(entries[i].driver.name, driver->name) == 0)
            return -1;
    }

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        if (entries[i].state != DRIVER_EMPTY)
            continue;

        entries[i].driver = *driver;
        entries[i].state = DRIVER_REGISTERED;
        entries[i].status = 0;
        entries[i].has_device = false;
        entries[i].probes = 0;
        entries[i].failures = 0;
        entries[i].detail[0] = '\0';
        return (int)i;
    }

    return -1;
}

uint32_t driver_count(void)
{
    uint32_t count = 0;

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        if (entries[i].state != DRIVER_EMPTY)
            count++;
    }

    return count;
}

const struct driver_entry *driver_at(uint32_t index)
{
    uint32_t seen = 0;

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        if (entries[i].state == DRIVER_EMPTY)
            continue;

        if (seen == index)
            return &entries[i];

        seen++;
    }

    return NULL;
}

const struct driver_entry *driver_find(const char *name)
{
    if (name == NULL)
        return NULL;

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        if (entries[i].state != DRIVER_EMPTY &&
            strcmp(entries[i].driver.name, name) == 0)
            return &entries[i];
    }

    return NULL;
}

bool driver_match_device(const struct driver_match *match,
                         const struct driver_device *device)
{
    if (match == NULL || device == NULL)
        return false;

    if ((match->mask & DRIVER_MATCH_VENDOR) != 0 &&
        match->vendor_id != device->vendor_id)
        return false;

    if ((match->mask & DRIVER_MATCH_DEVICE) != 0 &&
        match->device_id != device->device_id)
        return false;

    if ((match->mask & DRIVER_MATCH_CLASS) != 0 &&
        match->class_code != device->class_code)
        return false;

    if ((match->mask & DRIVER_MATCH_SUBCLASS) != 0 &&
        match->subclass != device->subclass)
        return false;

    if ((match->mask & DRIVER_MATCH_PROG_IF) != 0 &&
        match->prog_if != device->prog_if)
        return false;

    return true;
}

struct driver_device driver_device_from_pci(const struct pci_device *pci)
{
    struct driver_device device;

    memset(&device, 0, sizeof(device));
    device.bus = DRIVER_BUS_PCI;

    if (pci == NULL)
        return device;

    device.bus_number = pci->address.bus;
    device.device = pci->address.device;
    device.function = pci->address.function;
    device.vendor_id = pci->vendor_id;
    device.device_id = pci->device_id;
    device.class_code = pci->class_code;
    device.subclass = pci->subclass;
    device.prog_if = pci->prog_if;

    return device;
}

static int bind_entry(struct driver_entry *entry,
                      const struct driver_device *device, int status,
                      const char *detail)
{
    entry->has_device = device != NULL;

    if (device != NULL)
        entry->device = *device;

    entry->status = status;
    copy_text(entry->detail, sizeof(entry->detail), detail);

    if (status == 0) {
        entry->state = DRIVER_ACTIVE;
    } else {
        entry->state = DRIVER_FAILED;
        entry->failures++;
    }

    return status;
}

int driver_probe_all(const struct pci_table *table)
{
    int active = 0;

    if (table == NULL)
        return 0;

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        struct driver_entry *entry = &entries[i];

        if (entry->state != DRIVER_REGISTERED ||
            entry->driver.bus != DRIVER_BUS_PCI)
            continue;

        for (uint32_t j = 0; j < table->count; j++) {
            struct driver_device device =
                driver_device_from_pci(&table->devices[j]);

            if (!driver_match_device(&entry->driver.match, &device))
                continue;

            entry->has_device = true;
            entry->device = device;
            entry->probes++;

            if (entry->driver.probe == NULL) {
                entry->state = DRIVER_MATCHED;
                entry->status = 0;
                copy_text(entry->detail, sizeof(entry->detail),
                          "matched, no probe");
                break;
            }

            int rc = entry->driver.probe(&device);

            if (rc == 0) {
                entry->state = DRIVER_ACTIVE;
                entry->status = 0;
                entry->detail[0] = '\0';
                active++;
            } else {
                entry->state = DRIVER_FAILED;
                entry->status = rc;
                entry->failures++;
                copy_text(entry->detail, sizeof(entry->detail),
                          driver_status_string(rc));
            }

            break;
        }
    }

    return active;
}

int driver_bind(const char *name, const struct driver_device *device,
                int status, const char *detail)
{
    struct driver_entry *entry = NULL;

    for (uint32_t i = 0; i < DRIVER_MAX; i++) {
        if (entries[i].state != DRIVER_EMPTY &&
            strcmp(entries[i].driver.name, name) == 0) {
            entry = &entries[i];
            break;
        }
    }

    if (entry == NULL)
        return -1;

    entry->probes++;
    return bind_entry(entry, device, status, detail);
}

int driver_note(const char *name, int status, const char *detail)
{
    return driver_bind(name, NULL, status, detail);
}

const char *driver_state_name(enum driver_state state)
{
    switch (state) {
    case DRIVER_EMPTY:      return "empty";
    case DRIVER_REGISTERED: return "registered";
    case DRIVER_MATCHED:    return "matched";
    case DRIVER_ACTIVE:     return "active";
    case DRIVER_FAILED:     return "failed";
    case DRIVER_REMOVED:    return "removed";
    default:                return "unknown";
    }
}

const char *driver_bus_name(enum driver_bus bus)
{
    switch (bus) {
    case DRIVER_BUS_NONE:     return "none";
    case DRIVER_BUS_PCI:      return "pci";
    case DRIVER_BUS_PLATFORM: return "platform";
    case DRIVER_BUS_USB:      return "usb";
    case DRIVER_BUS_ACPI:     return "acpi";
    default:                  return "?";
    }
}

const char *driver_status_string(int status)
{
    if (status == 0)
        return "ok";
    if (status > 0)
        return "error";

    switch (status) {
    case -1: return "invalid argument";
    case -2: return "no device";
    case -3: return "out of memory";
    case -4: return "timeout";
    case -5: return "I/O error";
    case -6: return "not supported";
    case -7: return "not ready";
    case -8: return "table full";
    case -9: return "busy";
    default: return "error";
    }
}
