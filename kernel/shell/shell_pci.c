/* PCI diagnostics: device listing and per-device detail. */

#include <console.h>
#include <kstring.h>
#include <pci_io.h>
#include <shell_cmds.h>
#include <stdint.h>

static void put_padded(const char *text, size_t width)
{
    size_t length = strlen(text);

    console_puts(text);

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void put_right(uint64_t value, size_t width)
{
    char digits[24];
    size_t length = 0;

    if (value == 0) {
        digits[length++] = '0';
    } else {
        while (value > 0) {
            digits[length++] = (char)('0' + (value % 10));
            value /= 10;
        }
    }

    while (length < width) {
        console_putc(' ');
        width--;
    }

    while (length > 0)
        console_putc(digits[--length]);
}

static void put_hex(uint64_t value, size_t digits)
{
    static const char text[] = "0123456789abcdef";
    char buffer[17];
    size_t length = 0;

    if (digits > 16)
        digits = 16;

    while (digits > 0) {
        buffer[length++] = text[value & 0xFu];
        value >>= 4;
        digits--;
    }

    while (length > 0)
        console_putc(buffer[--length]);
}

static void put_bar(const struct pci_bar *bar)
{
    if (bar->address == 0 && bar->size == 0) {
        console_putc('-');
        return;
    }

    put_hex(bar->address, 8);
}

static void print_table(const struct pci_table *table)
{
    kprintf("PCI devices (legacy CAM 0xCF8/0xCFC)\n\n");
    kprintf("Address  Vendor Device  Class                    IRQ  BAR0\n");

    for (uint32_t i = 0; i < table->count; i++) {
        const struct pci_device *dev = &table->devices[i];
        char address[16];

        pci_format_address(dev->address, address, sizeof(address));
        put_padded(address, 9);
        put_hex(dev->vendor_id, 4);
        console_puts("   ");
        put_hex(dev->device_id, 4);
        console_puts("    ");
        put_padded(pci_class_name(dev->class_code, dev->subclass), 23);

        if (dev->interrupt_line == 0 || dev->interrupt_line == 0xFF) {
            console_puts("  -");
        } else {
            console_puts("  ");
            put_right(dev->interrupt_line, 2);
        }

        console_puts("  ");

        if ((dev->header_type & PCI_HEADER_TYPE_MASK) == PCI_HEADER_DEVICE) {
            put_bar(&dev->bars[0]);
        } else {
            console_putc('-');
        }

        console_putc('\n');
    }

    if (table->truncated)
        kprintf("\n(table full: %u devices seen, %u listed)\n",
                (unsigned)table->scanned, (unsigned)table->count);
}

static const struct pci_device *find_by_address(const struct pci_table *table,
                                                struct pci_address address)
{
    for (uint32_t i = 0; i < table->count; i++) {
        if (pci_address_equal(table->devices[i].address, address))
            return &table->devices[i];
    }

    return 0;
}

static bool parse_address(const char *text, struct pci_address *out)
{
    /* Accepted forms: bb:dd.f, dd.f and dd. */
    uint32_t values[3] = { 0, 0, 0 };
    uint32_t field = 0;
    bool any = false;

    for (const char *p = text; *p != '\0'; p++) {
        char c = *p;

        if (c >= '0' && c <= '9') {
            values[field] = values[field] * 16u + (uint32_t)(c - '0');
            any = true;
        } else if (c >= 'a' && c <= 'f') {
            values[field] = values[field] * 16u + (uint32_t)(c - 'a' + 10);
            any = true;
        } else if (c >= 'A' && c <= 'F') {
            values[field] = values[field] * 16u + (uint32_t)(c - 'A' + 10);
            any = true;
        } else if (c == ':' || c == '.') {
            if (!any || field >= 2)
                return false;
            field++;
            any = false;
        } else {
            return false;
        }
    }

    if (!any)
        return false;

    if (field == 0) {
        out->bus = 0;
        out->device = (uint8_t)values[0];
        out->function = 0;
    } else if (field == 1) {
        out->bus = 0;
        out->device = (uint8_t)values[0];
        out->function = (uint8_t)values[1];
    } else {
        out->bus = (uint8_t)values[0];
        out->device = (uint8_t)values[1];
        out->function = (uint8_t)values[2];
    }

    return out->device < PCI_MAX_SLOT && out->function < PCI_MAX_FUNCTION;
}

static void print_bar_line(uint32_t index, const struct pci_bar *bar)
{
    kprintf("  BAR%u  ", (unsigned)index);

    if (bar->size == 0) {
        kprintf("not implemented\n");
        return;
    }

    kprintf("%s %s%s, %p, %u bytes\n",
            bar->is_io ? "I/O" : "memory",
            bar->is_64bit ? "64-bit " : "",
            bar->prefetchable ? "prefetchable" : "non-prefetchable",
            (void *)(uintptr_t)bar->address, (unsigned)bar->size);
}

static void print_detail(const struct pci_device *dev)
{
    const struct pci_bus_ops *ops = pci_bus();
    char address[16];

    pci_format_address(dev->address, address, sizeof(address));

    kprintf("Device %s\n\n", address);
    kprintf("  Vendor          %04x\n", dev->vendor_id);
    kprintf("  Device          %04x\n", dev->device_id);
    kprintf("  Revision        %02x\n", dev->revision);
    kprintf("  Class           %02x:%02x (%s)\n", dev->class_code,
            dev->subclass, pci_class_name(dev->class_code, dev->subclass));

    if (dev->class_code == PCI_CLASS_SERIAL_BUS &&
        dev->subclass == PCI_SUBCLASS_USB)
        kprintf("  Interface       %02x (%s)\n", dev->prog_if,
                pci_usb_prog_if_name(dev->prog_if));
    else
        kprintf("  Interface       %02x\n", dev->prog_if);

    kprintf("  Header type     %02x (%s)\n", dev->header_type,
            pci_header_type_name(dev->header_type));

    if (pci_is_ahci_controller(dev))
        kprintf("  Driver          AHCI/SATA (not implemented)\n");

    uint16_t command = pci_read16(ops, dev->address, PCI_COMMAND);

    kprintf("  Command         %04x (%s%s%s)\n", command,
            (command & PCI_COMMAND_MEMORY) ? "mem " : "no-mem ",
            (command & PCI_COMMAND_IO) ? "io " : "no-io ",
            (command & PCI_COMMAND_BUS_MASTER) ? "bus-master" : "no-bus-master");

    if (dev->interrupt_pin != 0)
        kprintf("  Interrupt       pin %c, line %u\n",
                'A' + (dev->interrupt_pin - 1), dev->interrupt_line);
    else
        kprintf("  Interrupt       none\n");

    if ((dev->header_type & PCI_HEADER_TYPE_MASK) != PCI_HEADER_DEVICE) {
        kprintf("  BARs            not decoded for this header type\n");
        return;
    }

    for (uint32_t i = 0; i < PCI_MAX_BARS; i++) {
        struct pci_bar bar;

        if (pci_bar_probe(ops, dev->address, i, &bar) == 0)
            print_bar_line(i, &bar);
        else if (dev->bars[i].address != 0 || dev->bars[i].size != 0)
            print_bar_line(i, &dev->bars[i]);
    }
}

void shell_pci_print(void)
{
    if (!pci_ready()) {
        kprintf("The PCI bus was not probed.\n");
        return;
    }

    print_table(pci_devices());
}

int cmd_pci(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    if (!pci_ready()) {
        kprintf("The PCI bus was not probed.\n");
        return SHELL_CONTINUE;
    }

    const struct pci_table *table = pci_devices();

    if (args->count >= 2) {
        struct pci_address address;

        if (!parse_address(args->argv[1], &address)) {
            kprintf("Invalid PCI address: %s (use bb:dd.f, dd.f or dd)\n",
                    args->argv[1]);
            return SHELL_CONTINUE;
        }

        const struct pci_device *dev = find_by_address(table, address);

        if (dev == 0) {
            kprintf("No PCI device at that address.\n");
            return SHELL_CONTINUE;
        }

        print_detail(dev);
        return SHELL_CONTINUE;
    }

    shell_pci_print();
    return SHELL_CONTINUE;
}
