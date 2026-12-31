/* Host tests for PCI scanning, BAR decoding and naming (kernel/lib/pci.c). */

#include <pci.h>

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

/* --- fake configuration space ------------------------------------------ */

#define FAKE_DEVICES 9
#define FAKE_FUNCTIONS 8
#define FAKE_REGS 64

struct fake_bar {
    uint32_t value;      /* raw register value */
    uint32_t size_mask;  /* what reads back after writing all ones */
};

struct fake_function {
    bool present;
    uint8_t header_type;
    uint32_t regs[FAKE_REGS];
    struct fake_bar bars[6];
};

struct fake_bus {
    struct fake_function functions[FAKE_DEVICES][FAKE_FUNCTIONS];
    uint32_t writes;
    struct pci_address last_write;
    uint8_t last_offset;
    uint32_t last_value;
};

static struct fake_function *lookup(struct fake_bus *bus,
                                    struct pci_address address)
{
    if (address.bus != 0 || address.device >= FAKE_DEVICES ||
        address.function >= FAKE_FUNCTIONS)
        return NULL;

    struct fake_function *fn = &bus->functions[address.device][address.function];

    return fn->present ? fn : NULL;
}

static uint32_t fake_read32(void *ctx, struct pci_address address, uint8_t offset)
{
    struct fake_bus *bus = ctx;
    struct fake_function *fn = lookup(bus, address);

    if (fn == NULL)
        return 0xFFFFFFFFu;

    if (offset >= 0x10 && offset < 0x28) {
        uint32_t index = (offset - 0x10u) / 4u;

        return fn->bars[index].value;
    }

    if (offset + 4u > sizeof(fn->regs))
        return 0xFFFFFFFFu;

    return fn->regs[offset / 4u];
}

static void fake_write32(void *ctx, struct pci_address address, uint8_t offset,
                         uint32_t value)
{
    struct fake_bus *bus = ctx;
    struct fake_function *fn = lookup(bus, address);

    bus->writes++;
    bus->last_write = address;
    bus->last_offset = offset;
    bus->last_value = value;

    if (fn == NULL)
        return;

    if (offset >= 0x10 && offset < 0x28) {
        uint32_t index = (offset - 0x10u) / 4u;
        struct fake_bar *bar = &fn->bars[index];

        /* Writing all ones probes the size: the readable value becomes the
         * mask that keeps the implemented bits. */
        bar->value = (value == 0xFFFFFFFFu) ? bar->size_mask : value;
        return;
    }

    if (offset + 4u <= sizeof(fn->regs))
        fn->regs[offset / 4u] = value;
}

static void add_function(struct fake_bus *bus, uint8_t device, uint8_t function,
                         uint16_t vendor,
                         uint16_t product, uint8_t class_code, uint8_t subclass,
                         uint8_t prog_if, uint8_t header_type)
{
    struct fake_function *fn = &bus->functions[device][function];

    memset(fn, 0, sizeof(*fn));
    fn->present = true;
    fn->header_type = header_type;
    fn->regs[0] = ((uint32_t)product << 16) | vendor;
    fn->regs[2] = ((uint32_t)class_code << 24) | ((uint32_t)subclass << 16) |
                  ((uint32_t)prog_if << 8) | 0x01u;             /* revision 1 */
    fn->regs[3] = (uint32_t)header_type << 16;   /* header type at 0x0E */
    fn->regs[15] = 0x00000B0Bu;                                 /* IRQ line 11 */
}

static void fake_init(struct fake_bus *bus)
{
    memset(bus, 0, sizeof(*bus));

    /* Device 0 is multi-function: 00:00.0 host bridge, 00:00.1 ISA bridge,
     * 00:00.2 IDE, 00:00.3 VGA, 00:00.4 xHCI with a 64-bit BAR. */
    add_function(bus, 0, 0, 0x8086, 0x1237, 0x06, 0x00, 0x00,
                 PCI_HEADER_MULTI_FUNCTION);
    add_function(bus, 0, 1, 0x8086, 0x7000, 0x06, 0x01, 0x00, 0x00);
    add_function(bus, 0, 2, 0x8086, 0x7010, 0x01, 0x01, 0x80, 0x00);
    add_function(bus, 0, 3, 0x1234, 0x1111, 0x03, 0x00, 0x00, 0x00);
    add_function(bus, 0, 4, 0x1B36, 0x000D, 0x0C, 0x03, 0x30, 0x00);

    /* VGA: 32-bit memory BAR, 16 MiB at 0xFD000000. */
    bus->functions[0][3].bars[0].value = 0xFD000000u;
    bus->functions[0][3].bars[0].size_mask = 0xFF000000u;

    /* xHCI: 64-bit memory BAR, 64 KiB at 0x00000000FEB00000. */
    bus->functions[0][4].bars[0].value = 0xFEB00000u | 0x4u;
    bus->functions[0][4].bars[0].size_mask = 0xFFFF0000u | 0x4u;
    bus->functions[0][4].bars[1].value = 0x00000000u;
    bus->functions[0][4].bars[1].size_mask = 0xFFFFFFFFu;

    /* IDE: one I/O BAR of 16 bytes. */
    bus->functions[0][2].bars[4].value = 0xC001u;
    bus->functions[0][2].bars[4].size_mask = 0xFFF1u;
}

/* --- tests -------------------------------------------------------------- */

static void test_config_address(void)
{
    struct pci_address address = { 0, 0, 0 };

    CHECK(pci_config_address(address, 0) == 0x80000000u);

    address.bus = 0xFF;
    address.device = 0x1F;
    address.function = 7;
    CHECK(pci_config_address(address, 0xFC) == 0x80FFFFFCu);

    /* Offsets are truncated to the dword boundary, the enable bit is set. */
    address.bus = 0;
    address.device = 2;
    address.function = 0;
    CHECK(pci_config_address(address, 0x13) == 0x80001010u);
}

static void test_accessors(void)
{
    struct fake_bus bus;
    struct pci_bus_ops ops = { fake_read32, fake_write32, &bus };
    struct pci_address vga = { 0, 0, 3 };

    fake_init(&bus);

    CHECK(pci_read32(&ops, vga, PCI_VENDOR_ID) == 0x11111234u);
    CHECK(pci_read16(&ops, vga, PCI_VENDOR_ID) == 0x1234u);
    CHECK(pci_read16(&ops, vga, PCI_DEVICE_ID) == 0x1111u);
    CHECK(pci_read8(&ops, vga, PCI_CLASS) == 0x03u);
    CHECK(pci_read8(&ops, vga, PCI_SUBCLASS) == 0x00u);
    CHECK(pci_read8(&ops, vga, PCI_REVISION) == 0x01u);

    /* A 16-bit write must preserve the other half of the dword. */
    pci_write16(&ops, vga, PCI_COMMAND, 0x0006u);
    CHECK((bus.functions[0][3].regs[1] & 0xFFFFu) == 0x0006u);

    struct pci_address missing = { 0, 5, 0 };
    CHECK(!pci_device_present(&ops, missing));
    CHECK(pci_read32(&ops, missing, 0) == 0xFFFFFFFFu);
}

static void test_bar_decode(void)
{
    /* 32-bit memory BAR. */
    struct pci_bar bar = pci_bar_decode(0xFD000000u, 0);

    CHECK(!bar.is_io);
    CHECK(!bar.is_64bit);
    CHECK(bar.address == 0xFD000000u);

    /* Prefetchable flag and the low type bits are stripped. */
    bar = pci_bar_decode(0xFD000008u, 0);
    CHECK(bar.prefetchable);
    CHECK(bar.address == 0xFD000000u);

    /* I/O BAR. */
    bar = pci_bar_decode(0xC001u, 0);
    CHECK(bar.is_io);
    CHECK(bar.address == 0xC000u);

    /* 64-bit memory BAR combines the next dword. */
    bar = pci_bar_decode(0xFEB00004u, 0x00000002u);
    CHECK(bar.is_64bit);
    CHECK(!bar.is_io);
    CHECK(bar.address == 0x00000002FEB00000ull);

    /* Reserved types report no usable address. */
    bar = pci_bar_decode(0x00000002u, 0);
    CHECK(bar.address == 0 && !bar.is_io && !bar.is_64bit);
}

static void test_bar_probe(void)
{
    struct fake_bus bus;
    struct pci_bus_ops ops = { fake_read32, fake_write32, &bus };
    struct pci_address vga = { 0, 0, 3 };
    struct pci_address xhci = { 0, 0, 4 };
    struct pci_address ide = { 0, 0, 2 };
    struct pci_bar bar;

    fake_init(&bus);

    CHECK(pci_bar_probe(&ops, vga, 0, &bar) == 0);
    CHECK(bar.size == 16u * 1024 * 1024);
    CHECK(bar.address == 0xFD000000u);
    CHECK(!bar.is_64bit);

    /* The original value must be restored after sizing. */
    CHECK(bus.functions[0][3].bars[0].value == 0xFD000000u);

    CHECK(pci_bar_probe(&ops, xhci, 0, &bar) == 0);
    CHECK(bar.is_64bit);
    CHECK(bar.size == 64u * 1024);
    CHECK(bar.address == 0xFEB00000u);
    CHECK(bus.functions[0][4].bars[0].value == (0xFEB00000u | 0x4u));

    CHECK(pci_bar_probe(&ops, ide, 4, &bar) == 0);
    CHECK(bar.is_io);
    CHECK(bar.size == 16);

    /* An unimplemented BAR reports size 0 and no write happens. */
    uint32_t writes = bus.writes;

    CHECK(pci_bar_probe(&ops, vga, 5, &bar) == 1);
    CHECK(bar.size == 0);
    CHECK(bus.writes == writes);

    CHECK(pci_bar_probe(&ops, vga, PCI_MAX_BARS, &bar) == -1);
    CHECK(pci_bar_probe(NULL, vga, 0, &bar) == -1);
}

static void test_enumerate(void)
{
    struct fake_bus bus;
    struct pci_bus_ops ops = { fake_read32, fake_write32, &bus };
    struct pci_table table;

    fake_init(&bus);

    /* 00:00.0 is multi-function, so its other functions are scanned too. */
    CHECK(pci_enumerate(&ops, &table) == 5);
    CHECK(table.count == 5);
    CHECK(!table.truncated);
    CHECK(table.scanned == 5);

    /* The multi-function scan stops at the first missing function. */
    CHECK(pci_address_equal(table.devices[0].address, (struct pci_address){ 0, 0, 0 }));
    CHECK(table.devices[0].header_type == PCI_HEADER_MULTI_FUNCTION);

    const struct pci_device *ide = pci_find_device(&table, 0x8086, 0x7010);
    CHECK(ide != NULL);
    CHECK(ide->class_code == PCI_CLASS_STORAGE);
    CHECK(ide->subclass == 0x01);
    CHECK(strcmp(pci_class_name(ide->class_code, ide->subclass),
                 "Storage (IDE)") == 0);

    const struct pci_device *vga = pci_find_class(&table, PCI_CLASS_DISPLAY, 0);
    CHECK(vga != NULL);
    CHECK(vga->vendor_id == 0x1234);
    CHECK(vga->bars[0].address == 0xFD000000u);

    /* USB controllers are found by class/subclass. */
    const struct pci_device *xhci = pci_find_class(&table, PCI_CLASS_SERIAL_BUS,
                                                   PCI_SUBCLASS_USB);
    CHECK(xhci != NULL);
    CHECK(pci_is_usb_controller(xhci));
    CHECK(xhci->prog_if == PCI_USB_PROG_IF_XHCI);
    CHECK(strcmp(pci_usb_prog_if_name(xhci->prog_if), "xHCI") == 0);
    CHECK(xhci->bars[0].is_64bit);
    CHECK(xhci->bars[0].address == 0xFEB00000u);

    /* A 64-bit BAR consumes two slots: BAR1 is not decoded separately. */
    CHECK(xhci->bars[1].address == 0 && xhci->bars[1].size == 0);

    /* Lookups that must miss. */
    CHECK(pci_find_class(&table, 0x02, 0) == NULL);
    CHECK(pci_find_device(&table, 0xDEAD, 0xBEEF) == NULL);
    CHECK(!pci_is_usb_controller(vga));
    CHECK(!pci_is_usb_controller(NULL));
    CHECK(!pci_is_ahci_controller(xhci));
    CHECK(pci_find_class_prog_if(&table, PCI_CLASS_SERIAL_BUS,
                                 PCI_SUBCLASS_USB,
                                 PCI_USB_PROG_IF_XHCI) == xhci);
    CHECK(pci_find_class_prog_if(&table, PCI_CLASS_STORAGE,
                                 PCI_SUBCLASS_SATA,
                                 PCI_SATA_PROG_IF_AHCI) == NULL);

    char text[16];

    CHECK(strcmp(pci_format_address((struct pci_address){ 0, 3, 1 }, text,
                                    sizeof(text)), "00:03.1") == 0);
    CHECK(strcmp(pci_format_address((struct pci_address){ 0x12, 0x1F, 7 }, text,
                                    sizeof(text)), "12:1f.7") == 0);

    /* Fill every slot of the fake tree: 5 devices x 8 functions = 40. */
    for (uint8_t device = 0; device < FAKE_DEVICES; device++) {
        for (uint8_t function = 0; function < FAKE_FUNCTIONS; function++) {
            if (bus.functions[device][function].present)
                continue;

            add_function(&bus, device, function, 0x1111,
                         (uint16_t)(0x2000 + device * 8u + function), 0x02, 0x00,
                         0x00, function == 0 ? PCI_HEADER_MULTI_FUNCTION : 0x00);
        }
    }

    CHECK(pci_enumerate(&ops, &table) == PCI_MAX_DEVICES);
    CHECK(table.count == PCI_MAX_DEVICES);
    CHECK(table.truncated);
    CHECK(table.scanned == FAKE_DEVICES * FAKE_FUNCTIONS);

    /* The first devices are still fully decoded. */
    CHECK(table.devices[0].vendor_id == 0x8086);
    CHECK(table.devices[PCI_MAX_DEVICES - 1].class_code == 0x02);
}

static void test_enable(void)
{
    struct fake_bus bus;
    struct pci_bus_ops ops = { fake_read32, fake_write32, &bus };
    struct pci_table table;

    fake_init(&bus);

    /* Start with INTx disabled and bus mastering off. */
    bus.functions[0][4].regs[1] = 0x0400u;

    CHECK(pci_enumerate(&ops, &table) == 5);

    const struct pci_device *xhci = pci_find_class(&table, PCI_CLASS_SERIAL_BUS,
                                                   PCI_SUBCLASS_USB);

    CHECK(pci_enable_device(&ops, xhci) == 0);

    uint16_t command = (uint16_t)(bus.functions[0][4].regs[1] & 0xFFFFu);

    CHECK((command & PCI_COMMAND_MEMORY) != 0);
    CHECK((command & PCI_COMMAND_BUS_MASTER) != 0);
    CHECK((command & PCI_COMMAND_INTX_DISABLE) == 0);

    CHECK(pci_enable_device(&ops, NULL) == -1);
    CHECK(pci_enable_device(NULL, xhci) == -1);
}

static void test_names(void)
{
    CHECK(strcmp(pci_class_name(0x01, 0x06), "Storage (SATA)") == 0);
    CHECK(pci_is_ahci_controller(&(struct pci_device){
        .class_code = PCI_CLASS_STORAGE, .subclass = PCI_SUBCLASS_SATA,
        .prog_if = PCI_SATA_PROG_IF_AHCI }));
    CHECK(!pci_is_ahci_controller(&(struct pci_device){
        .class_code = PCI_CLASS_STORAGE, .subclass = PCI_SUBCLASS_SATA,
        .prog_if = 0x00 }));
    CHECK(strcmp(pci_class_name(0x01, 0x08), "Storage (NVMe)") == 0);
    CHECK(strcmp(pci_class_name(0x01, 0x42), "Storage") == 0);
    CHECK(strcmp(pci_class_name(0x02, 0x00), "Network") == 0);
    CHECK(strcmp(pci_class_name(0x03, 0x00), "Display") == 0);
    CHECK(strcmp(pci_class_name(0x06, 0x00), "Bridge (host)") == 0);
    CHECK(strcmp(pci_class_name(0x06, 0x04), "Bridge (PCI-PCI)") == 0);
    CHECK(strcmp(pci_class_name(0x0C, 0x03), "Serial bus (USB)") == 0);
    CHECK(strcmp(pci_class_name(0x0C, 0x05), "Serial bus (SMBus)") == 0);
    CHECK(strcmp(pci_class_name(0x00, 0x00), "Unclassified") == 0);
    CHECK(strcmp(pci_class_name(0xFF, 0x00), "Unknown class") == 0);

    CHECK(strcmp(pci_usb_prog_if_name(0x00), "UHCI") == 0);
    CHECK(strcmp(pci_usb_prog_if_name(0x10), "OHCI") == 0);
    CHECK(strcmp(pci_usb_prog_if_name(0x20), "EHCI") == 0);
    CHECK(strcmp(pci_usb_prog_if_name(0x30), "xHCI") == 0);
    CHECK(strcmp(pci_usb_prog_if_name(0x80), "USB (other)") == 0);
    CHECK(strcmp(pci_usb_prog_if_name(0xFE), "USB (no interface)") == 0);
    CHECK(strcmp(pci_usb_prog_if_name(0x42), "USB (unknown)") == 0);

    CHECK(strcmp(pci_header_type_name(0x00), "device") == 0);
    CHECK(strcmp(pci_header_type_name(0x80), "device") == 0);
    CHECK(strcmp(pci_header_type_name(0x01), "bridge") == 0);
    CHECK(strcmp(pci_header_type_name(0x02), "cardbus") == 0);
    CHECK(strcmp(pci_header_type_name(0x7F), "unknown") == 0);
}


static void test_capabilities(void)
{
    struct fake_bus bus;
    struct pci_bus_ops ops;
    struct pci_address address = {0, 0, 4};

    fake_init(&bus);
    ops.read32 = fake_read32;
    ops.write32 = fake_write32;
    ops.ctx = &bus;

    /* No status bit yet: the list must not be walked. */
    CHECK(pci_find_capability(&ops, address, PCI_CAP_ID_PM) == -1);

    struct fake_function *fn = &bus.functions[0][4];

    fn->regs[1] |= PCI_STATUS_CAPABILITIES << 16;   /* status at 0x06 */
    fn->regs[13] = 0x40u;                           /* capability pointer */
    fn->regs[0x40 / 4] = 0x5001u;                   /* PM cap, next 0x50 */
    fn->regs[0x50 / 4] = 0x0005u;                   /* MSI cap, last */

    CHECK(pci_find_capability(&ops, address, PCI_CAP_ID_PM) == 0x40);
    CHECK(pci_find_capability(&ops, address, 0x05) == 0x50);
    CHECK(pci_find_capability(&ops, address, 0x11) == -1);

    /* A list that points at itself must terminate instead of looping. */
    fn->regs[0x50 / 4] = 0x5005u;
    CHECK(pci_find_capability(&ops, address, 0x11) == -1);

    /* An offset below 0x40 is not a capability header. */
    fn->regs[13] = 0x10u;
    CHECK(pci_find_capability(&ops, address, PCI_CAP_ID_PM) == -1);

    fn->regs[13] = 0x40u;
    fn->regs[0x40 / 4] = 0x0001u;

    /* PMCSR starts in D3hot; pci_set_power_d0 must write D0. */
    fn->regs[0x44 / 4] = 0x0003u;
    CHECK(pci_set_power_d0(&ops, address) == 0);
    CHECK((fn->regs[0x44 / 4] & PCI_PM_CTRL_STATE_MASK) == PCI_PM_STATE_D0);

    /* Already in D0: no write is issued. */
    bus.writes = 0;
    CHECK(pci_set_power_d0(&ops, address) == 0);
    CHECK(bus.writes == 0);

    /* A device without a PM capability is left alone. */
    fn->regs[1] = 0;
    bus.writes = 0;
    CHECK(pci_set_power_d0(&ops, address) == 0);
    CHECK(bus.writes == 0);
}

int main(void)
{
    test_config_address();
    test_accessors();
    test_bar_decode();
    test_bar_probe();
    test_enumerate();
    test_enable();
    test_names();
    test_capabilities();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
