/* Host tests for the driver registry and PCI matching (kernel/lib/driver.c). */

#include <driver.h>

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

static int probe_calls;
static int probe_result;

static int fake_probe(const struct driver_device *device)
{
    (void)device;
    probe_calls++;
    return probe_result;
}

static struct pci_table fake_table(void)
{
    struct pci_table table;

    memset(&table, 0, sizeof(table));
    table.count = 2;
    table.devices[0].address = (struct pci_address){ 0, 0x1F, 0 };
    table.devices[0].vendor_id = 0x8086;
    table.devices[0].device_id = 0x1234;
    table.devices[0].class_code = PCI_CLASS_SERIAL_BUS;
    table.devices[0].subclass = PCI_SUBCLASS_USB;
    table.devices[0].prog_if = PCI_USB_PROG_IF_XHCI;
    table.devices[1].address = (struct pci_address){ 0, 0x1F, 2 };
    table.devices[1].vendor_id = 0x8086;
    table.devices[1].device_id = 0x5678;
    table.devices[1].class_code = PCI_CLASS_STORAGE;
    table.devices[1].subclass = PCI_SUBCLASS_SATA;
    table.devices[1].prog_if = PCI_SATA_PROG_IF_AHCI;

    return table;
}

static void test_registry(void)
{
    struct driver driver = {
        .name = "fake",
        .description = "fake device",
        .bus = DRIVER_BUS_PLATFORM,
    };

    driver_reset();
    CHECK(driver_count() == 0);
    CHECK(driver_at(0) == NULL);
    CHECK(driver_find("fake") == NULL);
    CHECK(driver_register(NULL) == -1);
    CHECK(driver_register(&driver) == 0);
    CHECK(driver_count() == 1);
    CHECK(driver_find("fake") != NULL);
    CHECK(driver_register(&driver) == -1);
    CHECK(strcmp(driver_state_name(DRIVER_REGISTERED), "registered") == 0);
    CHECK(strcmp(driver_bus_name(DRIVER_BUS_PLATFORM), "platform") == 0);

    CHECK(driver_note("missing", 0, NULL) == -1);
    CHECK(driver_bind("fake", NULL, 0, "ready") == 0);
    const struct driver_entry *entry = driver_find("fake");
    CHECK(entry != NULL && entry->state == DRIVER_ACTIVE);
    CHECK(entry != NULL && entry->status == 0);
    CHECK(entry != NULL && strcmp(entry->detail, "ready") == 0);

    CHECK(driver_bind("fake", NULL, -5, "I/O error") == -5);
    CHECK(entry->state == DRIVER_FAILED);
    CHECK(entry->failures == 1);

    driver_reset();
    CHECK(driver_count() == 0);
}

static void test_match(void)
{
    struct driver_match match = {
        .class_code = PCI_CLASS_SERIAL_BUS,
        .subclass = PCI_SUBCLASS_USB,
        .prog_if = PCI_USB_PROG_IF_XHCI,
        .mask = DRIVER_MATCH_CLASS | DRIVER_MATCH_SUBCLASS |
                DRIVER_MATCH_PROG_IF,
    };
    struct driver_device device = {
        .bus = DRIVER_BUS_PCI,
        .vendor_id = 0x8086,
        .class_code = PCI_CLASS_SERIAL_BUS,
        .subclass = PCI_SUBCLASS_USB,
        .prog_if = PCI_USB_PROG_IF_XHCI,
    };

    CHECK(driver_match_device(&match, &device));
    device.prog_if = PCI_USB_PROG_IF_EHCI;
    CHECK(!driver_match_device(&match, &device));
    device.prog_if = PCI_USB_PROG_IF_XHCI;
    device.class_code = PCI_CLASS_STORAGE;
    CHECK(!driver_match_device(&match, &device));
    CHECK(!driver_match_device(NULL, &device));
    CHECK(!driver_match_device(&match, NULL));

    struct driver_match empty = { 0 };
    CHECK(driver_match_device(&empty, &device));

    struct pci_device pci;
    memset(&pci, 0, sizeof(pci));
    pci.address = (struct pci_address){ 1, 2, 3 };
    pci.vendor_id = 0x1111;
    pci.device_id = 0x2222;
    pci.class_code = 0x0C;
    pci.subclass = 0x03;
    pci.prog_if = 0x30;

    struct driver_device converted = driver_device_from_pci(&pci);
    CHECK(converted.bus == DRIVER_BUS_PCI);
    CHECK(converted.bus_number == 1 && converted.device == 2 &&
          converted.function == 3);
    CHECK(converted.vendor_id == 0x1111 && converted.device_id == 0x2222);
    CHECK(converted.class_code == 0x0C && converted.subclass == 0x03 &&
          converted.prog_if == 0x30);
    CHECK(driver_device_from_pci(NULL).bus == DRIVER_BUS_PCI);
}

static void test_probe(void)
{
    struct pci_table table = fake_table();
    struct driver xhci = {
        .name = "xhci",
        .description = "xHCI",
        .bus = DRIVER_BUS_PCI,
        .match = {
            .class_code = PCI_CLASS_SERIAL_BUS,
            .subclass = PCI_SUBCLASS_USB,
            .prog_if = PCI_USB_PROG_IF_XHCI,
            .mask = DRIVER_MATCH_CLASS | DRIVER_MATCH_SUBCLASS |
                    DRIVER_MATCH_PROG_IF,
        },
        .probe = fake_probe,
    };
    struct driver ahci = {
        .name = "ahci",
        .description = "AHCI",
        .bus = DRIVER_BUS_PCI,
        .match = {
            .class_code = PCI_CLASS_STORAGE,
            .subclass = PCI_SUBCLASS_SATA,
            .prog_if = PCI_SATA_PROG_IF_AHCI,
            .mask = DRIVER_MATCH_CLASS | DRIVER_MATCH_SUBCLASS |
                    DRIVER_MATCH_PROG_IF,
        },
    };

    driver_reset();
    probe_calls = 0;
    probe_result = 0;
    CHECK(driver_register(&xhci) == 0);
    CHECK(driver_register(&ahci) == 1);

    CHECK(driver_probe_all(NULL) == 0);
    CHECK(probe_calls == 0);

    CHECK(driver_probe_all(&table) == 1);
    CHECK(probe_calls == 1);

    const struct driver_entry *entry = driver_find("xhci");
    CHECK(entry != NULL && entry->state == DRIVER_ACTIVE);
    CHECK(entry != NULL && entry->has_device);
    CHECK(entry != NULL && entry->device.bus_number == 0 &&
          entry->device.device == 0x1F && entry->device.function == 0);
    CHECK(entry != NULL && entry->probes == 1);

    entry = driver_find("ahci");
    CHECK(entry != NULL && entry->state == DRIVER_MATCHED);
    CHECK(entry != NULL && strcmp(entry->detail, "matched, no probe") == 0);

    /* A second pass must not re-probe an active or matched driver. */
    CHECK(driver_probe_all(&table) == 0);
    CHECK(probe_calls == 1);

    driver_reset();
    probe_calls = 0;
    probe_result = -4;
    CHECK(driver_register(&xhci) == 0);
    CHECK(driver_probe_all(&table) == 0);
    entry = driver_find("xhci");
    CHECK(entry != NULL && entry->state == DRIVER_FAILED);
    CHECK(entry != NULL && entry->status == -4);
    CHECK(entry != NULL && entry->failures == 1);
    CHECK(entry != NULL && strcmp(entry->detail, "timeout") == 0);
    CHECK(strcmp(driver_status_string(-4), "timeout") == 0);
    CHECK(strcmp(driver_status_string(0), "ok") == 0);
}

int main(void)
{
    test_registry();
    test_match();
    test_probe();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
