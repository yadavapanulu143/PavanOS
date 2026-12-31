/*
 * PCI configuration space: scanning, BAR decoding and naming.
 *
 * Pure logic: every bus access goes through struct pci_bus_ops, so the same
 * code runs on the real CAM backend in the kernel and on a fake backend in
 * the host tests.
 */

#include <pci.h>

#include <kstring.h>

uint32_t pci_config_address(struct pci_address address, uint8_t offset)
{
    return 0x80000000u |
           ((uint32_t)address.bus << 16) |
           ((uint32_t)(address.device & 0x1Fu) << 11) |
           ((uint32_t)(address.function & 0x07u) << 8) |
           ((uint32_t)offset & 0xFCu);
}

bool pci_address_equal(struct pci_address a, struct pci_address b)
{
    return a.bus == b.bus && a.device == b.device && a.function == b.function;
}

uint32_t pci_read32(const struct pci_bus_ops *ops, struct pci_address address,
                    uint8_t offset)
{
    if (ops == NULL || ops->read32 == NULL)
        return 0xFFFFFFFFu;

    return ops->read32(ops->ctx, address, (uint8_t)(offset & 0xFCu));
}

uint16_t pci_read16(const struct pci_bus_ops *ops, struct pci_address address,
                    uint8_t offset)
{
    uint32_t value = pci_read32(ops, address, offset);

    return (uint16_t)(value >> ((offset & 2u) * 8u));
}

uint8_t pci_read8(const struct pci_bus_ops *ops, struct pci_address address,
                  uint8_t offset)
{
    uint32_t value = pci_read32(ops, address, offset);

    return (uint8_t)(value >> ((offset & 3u) * 8u));
}

void pci_write32(const struct pci_bus_ops *ops, struct pci_address address,
                 uint8_t offset, uint32_t value)
{
    if (ops != NULL && ops->write32 != NULL)
        ops->write32(ops->ctx, address, (uint8_t)(offset & 0xFCu), value);
}

void pci_write16(const struct pci_bus_ops *ops, struct pci_address address,
                 uint8_t offset, uint16_t value)
{
    uint32_t shift = (offset & 2u) * 8u;
    uint32_t current = pci_read32(ops, address, offset);
    uint32_t mask = 0xFFFFu << shift;

    pci_write32(ops, address, offset,
                (current & ~mask) | ((uint32_t)value << shift));
}

bool pci_device_present(const struct pci_bus_ops *ops, struct pci_address address)
{
    return pci_read32(ops, address, PCI_VENDOR_ID) != 0xFFFFFFFFu;
}

struct pci_bar pci_bar_decode(uint32_t bar, uint32_t bar_next)
{
    struct pci_bar decoded;

    memset(&decoded, 0, sizeof(decoded));

    if ((bar & 1u) != 0) {
        decoded.is_io = true;
        decoded.address = bar & ~0x3u;
        return decoded;
    }

    switch ((bar >> 1) & 3u) {
    case 0:
        decoded.address = bar & ~0x0Fu;
        break;
    case 2:
        decoded.is_64bit = true;
        decoded.address = ((uint64_t)bar_next << 32) | (bar & ~0x0Fu);
        break;
    default:
        /* Type 1 (below 1 MiB) and type 3 are reserved: report no address. */
        decoded.address = 0;
        return decoded;
    }

    decoded.prefetchable = (bar & 0x8u) != 0;
    return decoded;
}

int pci_bar_probe(const struct pci_bus_ops *ops, struct pci_address address,
                  uint32_t index, struct pci_bar *out)
{
    if (ops == NULL || out == NULL || index >= PCI_MAX_BARS)
        return -1;

    uint8_t offset = (uint8_t)(PCI_BAR0 + index * 4u);
    uint32_t original = pci_read32(ops, address, offset);

    if (original == 0) {
        memset(out, 0, sizeof(*out));
        return 1;       /* not implemented */
    }

    bool is_io = (original & 1u) != 0;
    bool is_64bit = !is_io && ((original >> 1) & 3u) == 2;
    uint32_t original_next = 0;
    uint32_t next = 0;

    pci_write32(ops, address, offset, 0xFFFFFFFFu);

    uint32_t sized = pci_read32(ops, address, offset);

    if (is_64bit && index + 1 < PCI_MAX_BARS) {
        uint8_t next_offset = (uint8_t)(offset + 4u);

        original_next = pci_read32(ops, address, next_offset);
        pci_write32(ops, address, next_offset, 0xFFFFFFFFu);
        next = pci_read32(ops, address, next_offset);
        pci_write32(ops, address, next_offset, original_next);
    }

    pci_write32(ops, address, offset, original);

    if (sized == 0 || sized == 0xFFFFFFFFu) {
        memset(out, 0, sizeof(*out));
        return 1;
    }

    /* Bits the device does not implement read back as zero after the all-ones
     * write, so the unimplemented part of the address space has to be treated
     * as ones when the size is derived from the lowest clear bit. */
    uint32_t mask32 = is_io ? (sized & ~0x3u) | 0xFFFF0000u : (sized & ~0x0Fu);
    uint64_t mask = mask32;

    /* A 32-bit memory BAR lives in the low 4 GiB, so its unimplemented upper
     * half must read as ones when the size is derived. An I/O BAR addresses
     * 16 bits of port space, so its upper bits are simply zero. */
    if (is_64bit)
        mask |= (uint64_t)next << 32;
    else
        mask |= 0xFFFFFFFF00000000ull;

    uint64_t size = (~mask) + 1u;

    /* A 64-bit BAR keeps its upper half in the next register, which firmware
     * may place above 4 GiB. */
    *out = pci_bar_decode(original, original_next);
    out->size = size;

    return 0;
}

static int add_device(const struct pci_bus_ops *ops, struct pci_table *table,
                      struct pci_address address)
{
    struct pci_device *device;

    table->scanned++;

    if (table->count >= PCI_MAX_DEVICES) {
        table->truncated = true;
        return 0;
    }

    device = &table->devices[table->count];

    memset(device, 0, sizeof(*device));
    device->address = address;

    uint32_t id = pci_read32(ops, address, PCI_VENDOR_ID);
    uint32_t class_rev = pci_read32(ops, address, PCI_REVISION);
    uint8_t header = pci_read8(ops, address, PCI_HEADER_TYPE);
    uint32_t interrupt = pci_read32(ops, address, PCI_INTERRUPT_LINE);

    device->vendor_id = (uint16_t)(id & 0xFFFFu);
    device->device_id = (uint16_t)(id >> 16);
    device->revision = (uint8_t)(class_rev & 0xFFu);
    device->prog_if = (uint8_t)((class_rev >> 8) & 0xFFu);
    device->subclass = (uint8_t)((class_rev >> 16) & 0xFFu);
    device->class_code = (uint8_t)((class_rev >> 24) & 0xFFu);
    device->header_type = header;
    device->interrupt_line = (uint8_t)(interrupt & 0xFFu);
    device->interrupt_pin = (uint8_t)((interrupt >> 8) & 0xFFu);

    if ((device->header_type & PCI_HEADER_TYPE_MASK) == PCI_HEADER_DEVICE) {
        for (uint32_t i = 0; i < PCI_MAX_BARS; i++) {
            uint32_t bar = pci_read32(ops, address,
                                      (uint8_t)(PCI_BAR0 + i * 4u));

            if (bar == 0) {
                continue;
            }

            device->bars[i] = pci_bar_decode(bar, 0);

            /* A 64-bit memory BAR consumes the next slot. */
            if (!device->bars[i].is_io && device->bars[i].is_64bit &&
                i + 1 < PCI_MAX_BARS) {
                uint32_t high = pci_read32(ops, address,
                                           (uint8_t)(PCI_BAR0 + (i + 1) * 4u));

                device->bars[i].address |= (uint64_t)high << 32;
                i++;
            }
        }
    }

    table->count++;
    return 0;
}

int pci_enumerate(const struct pci_bus_ops *ops, struct pci_table *table)
{
    if (ops == NULL || table == NULL)
        return -1;

    memset(table, 0, sizeof(*table));

    for (uint32_t bus = 0; bus < PCI_MAX_BUS; bus++) {
        for (uint32_t slot = 0; slot < PCI_MAX_SLOT; slot++) {
            struct pci_address address = { (uint8_t)bus, (uint8_t)slot, 0 };

            if (!pci_device_present(ops, address))
                continue;

            add_device(ops, table, address);

            uint8_t header = pci_read8(ops, address, PCI_HEADER_TYPE);

            if ((header & PCI_HEADER_MULTI_FUNCTION) == 0)
                continue;

            for (uint32_t function = 1; function < PCI_MAX_FUNCTION; function++) {
                struct pci_address fn = { (uint8_t)bus, (uint8_t)slot,
                                          (uint8_t)function };

                if (pci_device_present(ops, fn))
                    add_device(ops, table, fn);
            }
        }
    }

    return (int)table->count;
}

int pci_enable_device(const struct pci_bus_ops *ops,
                      const struct pci_device *device)
{
    if (ops == NULL || device == NULL)
        return -1;

    uint16_t command = pci_read16(ops, device->address, PCI_COMMAND);

    command |= PCI_COMMAND_MEMORY | PCI_COMMAND_IO | PCI_COMMAND_BUS_MASTER;
    command &= (uint16_t)~PCI_COMMAND_INTX_DISABLE;

    pci_write16(ops, device->address, PCI_COMMAND, command);

    return 0;
}

int pci_find_capability(const struct pci_bus_ops *ops,
                        struct pci_address address, uint8_t id)
{
    if (ops == NULL)
        return -1;

    uint16_t status = pci_read16(ops, address, PCI_STATUS);

    if ((status & PCI_STATUS_CAPABILITIES) == 0)
        return -1;

    uint8_t offset = (uint8_t)(pci_read16(ops, address, PCI_CAPABILITY_LIST) &
                               0xFFu);

    for (uint32_t walk = 0; walk < PCI_CAP_ID_MAX; walk++) {
        if (offset < 0x40)
            return -1;

        uint8_t header = pci_read8(ops, address, offset);

        if (header == id)
            return offset;
        if (header == 0xFF)
            return -1;

        uint8_t next = pci_read8(ops, address, (uint8_t)(offset + 1u));

        if (next == 0 || next == offset)
            return -1;

        offset = next;
    }

    return -1;
}

int pci_set_power_d0(const struct pci_bus_ops *ops, struct pci_address address)
{
    int cap = pci_find_capability(ops, address, PCI_CAP_ID_PM);

    if (cap < 0)
        return 0;

    uint16_t control = pci_read16(ops, address, (uint8_t)(cap + PCI_PM_CTRL));

    if ((control & PCI_PM_CTRL_STATE_MASK) == PCI_PM_STATE_D0)
        return 0;

    control &= (uint16_t)~PCI_PM_CTRL_STATE_MASK;
    control |= PCI_PM_STATE_D0;
    pci_write16(ops, address, (uint8_t)(cap + PCI_PM_CTRL), control);

    return 0;
}

const struct pci_device *pci_find_class(const struct pci_table *table,
                                        uint8_t class_code, uint8_t subclass)
{
    if (table == NULL)
        return NULL;

    for (uint32_t i = 0; i < table->count; i++) {
        if (table->devices[i].class_code == class_code &&
            table->devices[i].subclass == subclass)
            return &table->devices[i];
    }

    return NULL;
}

const struct pci_device *pci_find_device(const struct pci_table *table,
                                         uint16_t vendor_id, uint16_t device_id)
{
    if (table == NULL)
        return NULL;

    for (uint32_t i = 0; i < table->count; i++) {
        if (table->devices[i].vendor_id == vendor_id &&
            table->devices[i].device_id == device_id)
            return &table->devices[i];
    }

    return NULL;
}

bool pci_is_usb_controller(const struct pci_device *device)
{
    return device != NULL && device->class_code == PCI_CLASS_SERIAL_BUS &&
           device->subclass == PCI_SUBCLASS_USB;
}

bool pci_is_ahci_controller(const struct pci_device *device)
{
    return device != NULL && device->class_code == PCI_CLASS_STORAGE &&
           device->subclass == PCI_SUBCLASS_SATA &&
           device->prog_if == PCI_SATA_PROG_IF_AHCI;
}

const struct pci_device *pci_find_class_prog_if(const struct pci_table *table,
                                                uint8_t class_code,
                                                uint8_t subclass,
                                                uint8_t prog_if)
{
    if (table == NULL)
        return NULL;

    for (uint32_t i = 0; i < table->count; i++) {
        if (table->devices[i].class_code == class_code &&
            table->devices[i].subclass == subclass &&
            table->devices[i].prog_if == prog_if)
            return &table->devices[i];
    }

    return NULL;
}

const char *pci_class_name(uint8_t class_code, uint8_t subclass)
{
    switch (class_code) {
    case 0x00:
        return "Unclassified";
    case 0x01:
        switch (subclass) {
        case 0x00: return "Storage (SCSI)";
        case 0x01: return "Storage (IDE)";
        case 0x02: return "Storage (floppy)";
        case 0x04: return "Storage (RAID)";
        case 0x05: return "Storage (ATA)";
        case 0x06: return "Storage (SATA)";
        case 0x07: return "Storage (SAS)";
        case 0x08: return "Storage (NVMe)";
        default:   return "Storage";
        }
    case 0x02:
        return "Network";
    case 0x03:
        return "Display";
    case 0x04:
        return "Multimedia";
    case 0x05:
        return "Memory controller";
    case 0x06:
        switch (subclass) {
        case 0x00: return "Bridge (host)";
        case 0x01: return "Bridge (ISA)";
        case 0x04: return "Bridge (PCI-PCI)";
        case 0x80: return "Bridge (other)";
        default:   return "Bridge";
        }
    case 0x07:
        return "Serial port";
    case 0x08:
        return "System peripheral";
    case 0x09:
        return "Input device";
    case 0x0A:
        return "Docking station";
    case 0x0B:
        return "Processor";
    case 0x0C:
        switch (subclass) {
        case 0x00: return "Serial bus (FireWire)";
        case 0x01: return "Serial bus (ACCESS)";
        case 0x02: return "Serial bus (SSA)";
        case 0x03: return "Serial bus (USB)";
        case 0x04: return "Serial bus (Fibre Channel)";
        case 0x05: return "Serial bus (SMBus)";
        default:   return "Serial bus";
        }
    case 0x0D:
        return "Wireless";
    case 0x0E:
        return "Intelligent I/O";
    case 0x0F:
        return "Satellite";
    case 0x10:
        return "Encryption";
    case 0x11:
        return "Signal processing";
    default:
        return "Unknown class";
    }
}

const char *pci_usb_prog_if_name(uint8_t prog_if)
{
    switch (prog_if) {
    case PCI_USB_PROG_IF_UHCI:
        return "UHCI";
    case PCI_USB_PROG_IF_OHCI:
        return "OHCI";
    case PCI_USB_PROG_IF_EHCI:
        return "EHCI";
    case PCI_USB_PROG_IF_XHCI:
        return "xHCI";
    case PCI_USB_PROG_IF_OTHER:
        return "USB (other)";
    case PCI_USB_PROG_IF_NONE:
        return "USB (no interface)";
    default:
        return "USB (unknown)";
    }
}

const char *pci_header_type_name(uint8_t header_type)
{
    switch (header_type & PCI_HEADER_TYPE_MASK) {
    case PCI_HEADER_DEVICE:
        return "device";
    case PCI_HEADER_BRIDGE:
        return "bridge";
    case PCI_HEADER_CARDBUS:
        return "cardbus";
    default:
        return "unknown";
    }
}

char *pci_format_address(struct pci_address address, char *buffer,
                         uint32_t size)
{
    static const char digits[] = "0123456789abcdef";
    char text[10];
    uint32_t length = 0;

    text[length++] = digits[(address.bus >> 4) & 0xFu];
    text[length++] = digits[address.bus & 0xFu];
    text[length++] = ':';
    text[length++] = digits[(address.device >> 4) & 0xFu];
    text[length++] = digits[address.device & 0xFu];
    text[length++] = '.';
    text[length++] = digits[address.function & 0xFu];

    if (buffer == NULL || size == 0)
        return buffer;

    uint32_t copy = length < size - 1 ? length : size - 1;

    memcpy(buffer, text, copy);
    buffer[copy] = '\0';

    return buffer;
}
