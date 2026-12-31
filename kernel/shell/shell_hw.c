/* Hardware diagnostics: ACPI, ATA, unified devices, drivers and HWINFO. */

#include <acpi.h>
#include <ata.h>
#include <block.h>
#include <bootinfo.h>
#include <console.h>
#include <driver.h>
#include <kstring.h>
#include <nvme.h>
#include <pci_io.h>
#include <power.h>
#include <shell_cmds.h>
#include <stdint.h>
#include <usb_core.h>
#include <usb_hid.h>
#include <usb_storage.h>
#include <xhci.h>

static void put_text(const char *text, uint32_t width)
{
    uint32_t length = 0;

    if (text == NULL)
        text = "?";

    while (text[length] != '\0') {
        console_putc(text[length]);
        length++;
    }

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static void put_uint(uint32_t value, uint32_t width)
{
    char digits[12];
    uint32_t used = 0;

    if (value == 0)
        digits[used++] = '0';

    while (value > 0) {
        digits[used++] = (char)('0' + (value % 10));
        value /= 10;
    }

    for (uint32_t i = 0; i < used; i++)
        console_putc(digits[used - 1 - i]);

    for (uint32_t i = used; i < width; i++)
        console_putc(' ');
}

static void put_size(uint32_t sectors, uint32_t width)
{
    uint64_t bytes = (uint64_t)sectors * BLOCK_SECTOR_SIZE;
    uint64_t value;
    const char *unit;

    if (bytes >= 1024ull * 1024ull * 1024ull) {
        value = bytes / (1024ull * 1024ull * 1024ull);
        unit = " GiB";
    } else if (bytes >= 1024ull * 1024ull) {
        value = bytes / (1024ull * 1024ull);
        unit = " MiB";
    } else {
        value = bytes / 1024ull;
        unit = " KiB";
    }

    char text[24];
    uint32_t length = 0;

    if (value == 0) {
        text[length++] = '0';
    } else {
        char digits[12];
        uint32_t used = 0;

        while (value > 0) {
            digits[used++] = (char)('0' + (value % 10));
            value /= 10;
        }

        while (used > 0)
            text[length++] = digits[--used];
    }

    for (uint32_t i = 0; unit[i] != '\0'; i++)
        text[length++] = unit[i];

    text[length] = '\0';
    put_text(text, width);
}

static void put_address(struct pci_address address)
{
    char text[16];

    pci_format_address(address, text, sizeof(text));
    put_text(text, 10);
}

int cmd_acpi(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    const struct acpi_info *acpi = acpi_info();

    kprintf("ACPI\n");

    if (!acpi->present) {
        kprintf("  Status          %s\n",
                acpi->last_error[0] ? acpi->last_error
                                    : acpi_status_string(acpi->last_status));
        return SHELL_CONTINUE;
    }

    kprintf("  RSDP            %p (revision %u, %s)\n",
            (void *)(uintptr_t)acpi->rsdp_address, (unsigned)acpi->revision,
            acpi->xsdt ? "XSDT" : "RSDT");
    kprintf("  OEM ID          %s\n", acpi->oem_id);
    kprintf("  Root table      %s at %p\n", acpi->root_signature,
            (void *)(uintptr_t)acpi->root_address);
    kprintf("  Tables          %u", (unsigned)acpi->table_count);

    for (uint32_t i = 0; i < acpi->table_count; i++) {
        char signature[5];

        memcpy(signature, acpi->tables[i].signature, 4);
        signature[4] = '\0';
        kprintf(" %s", signature);
    }

    kprintf("\n");

    if (acpi->have_madt) {
        kprintf("  MADT            %u local APIC%s, %u enabled, %u I/O APIC%s, "
                "%u override%s, %u x2APIC%s\n",
                (unsigned)acpi->madt.local_apics,
                acpi->madt.local_apics == 1 ? "" : "s",
                (unsigned)acpi->madt.enabled_local_apics,
                (unsigned)acpi->madt.io_apics,
                acpi->madt.io_apics == 1 ? "" : "s",
                (unsigned)acpi->madt.interrupt_overrides,
                acpi->madt.interrupt_overrides == 1 ? "" : "s",
                (unsigned)acpi->madt.x2apics,
                acpi->madt.x2apics == 1 ? "" : "s");
    } else {
        kprintf("  MADT            not found (%s)\n",
                acpi_status_string(acpi->madt_status));
    }

    if (acpi->have_fadt) {
        const struct acpi_fadt_info *fadt = &acpi->fadt;

        kprintf("  PM1 blocks      event %04x, control %04x, timer %04x\n",
                (unsigned)fadt->pm1a_event, (unsigned)fadt->pm1a_control,
                (unsigned)fadt->pm_timer);

        if (fadt->have_reset && fadt->reset_supported)
            kprintf("  Reset register  %s %08x, value %02x\n",
                    fadt->reset.space == ACPI_GAS_IO ? "I/O" : "memory",
                    (unsigned)fadt->reset.address,
                    (unsigned)fadt->reset_value);
        else
            kprintf("  Reset register  none in the FADT\n");
    }

    kprintf("  Access          read-only discovery; S5 and reset only via "
            "SHUTDOWN/REBOOT\n");
    return SHELL_CONTINUE;
}

int cmd_ata(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    if (ata_count() == 0) {
        kprintf("No ATA PIO drives.\n");
        return SHELL_CONTINUE;
    }

    kprintf("ATA PIO (legacy primary channel)\n\n");
    kprintf("  #  Drive  Model                         Sectors   Size       "
            "LBA  Block  Errors\n");

    for (int i = 0; i < ata_count(); i++) {
        const struct ata_info *info = ata_info_at(i);

        if (info == NULL)
            continue;

        console_putc(' ');
        put_uint((uint32_t)i, 2);
        console_putc(' ');
        put_uint(info->drive, 5);
        console_putc(' ');
        put_text(info->model[0] ? info->model : "unknown", 30);
        put_uint(info->sector_count, 9);
        console_putc(' ');
        put_size(info->sector_count, 10);
        put_text(info->lba48 ? "48" : (info->lba ? "28" : "no"), 5);
        put_uint((uint32_t)info->block_index, 6);
        console_putc(' ');
        put_uint(info->last_error, 3);
        console_putc('\n');
    }

    for (int i = 0; i < ata_count(); i++) {
        const struct ata_info *info = ata_info_at(i);

        if (info == NULL)
            continue;

        kprintf("  ata%u: serial \"%s\", firmware \"%s\", %s%s\n",
                (unsigned)info->drive,
                info->serial[0] ? info->serial : "unknown",
                info->firmware[0] ? info->firmware : "unknown",
                info->lba ? "LBA" : "CHS",
                info->lba48 ? "48" : "");
    }

    kprintf("\nReads and writes are LBA28 PIO; no AHCI/SATA driver is "
            "present.\n");
    return SHELL_CONTINUE;
}

static int ahci_controller_count(void)
{
    if (!pci_ready())
        return 0;

    const struct pci_table *table = pci_devices();
    int count = 0;

    for (uint32_t i = 0; i < table->count; i++) {
        if (pci_is_ahci_controller(&table->devices[i]))
            count++;
    }

    return count;
}

static void print_block_devices(void)
{
    int count = block_device_count();

    kprintf("Block devices:\n");

    if (count == 0) {
        kprintf("  none\n");
        return;
    }

    kprintf("  #  Name        Bus    Sectors   Size       State\n");

    for (int i = 0; i < count; i++) {
        struct block_device *dev = block_device_at(i);

        if (dev == NULL)
            continue;

        console_puts("  ");
        put_uint((uint32_t)i, 2);
        put_text(dev->name != NULL ? dev->name : "?", 12);
        put_text(dev->bus == BLOCK_BUS_USB  ? "usb"
                 : dev->bus == BLOCK_BUS_ATA ? "ata"
                 : dev->bus == BLOCK_BUS_NVME ? "nvme"
                                             : "?",
                 7);
        put_uint(dev->sector_count, 10);
        put_size(dev->sector_count, 11);

        if (block_is_partition(i))
            console_puts("partition ");

        if (dev->read_only)
            console_puts("read-only");

        console_putc('\n');
    }
}

int cmd_devices(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    kprintf("Hardware devices\n\n");

    if (pci_ready()) {
        shell_pci_print();
    } else {
        kprintf("PCI bus was not probed.\n");
    }

    kprintf("\n");
    print_block_devices();

    kprintf("\nATA drives: %d\n", ata_count());
    kprintf("USB controller: %s\n", xhci_ready() ? "xHCI ready" : "none");
    kprintf("USB devices: %d", usb_device_count());

    for (int i = 0; i < usb_device_count(); i++) {
        const struct usb_device *device = usb_device_at(i);

        if (device == NULL)
            continue;

        kprintf("\n  %d  port %u  %s  %s / %s", i, (unsigned)device->port,
                usb_device_class_name(device), device->vendor,
                device->product);
    }

    kprintf("\nUSB HID keyboards: %d\n", usb_hid_count());
    kprintf("ACPI: %s\n", acpi_ready() ? "ready" : acpi_status_string(
                                                   acpi_last_status()));
    return SHELL_CONTINUE;
}

int cmd_drivers(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    uint32_t count = driver_count();

    kprintf("Drivers (%u)\n\n", (unsigned)count);
    kprintf("Name          Bus       State      Device       Detail\n");

    for (uint32_t i = 0; i < count; i++) {
        const struct driver_entry *entry = driver_at(i);

        if (entry == NULL)
            continue;

        put_text(entry->driver.name, 14);
        put_text(driver_bus_name(entry->driver.bus), 10);
        put_text(driver_state_name(entry->state), 11);

        if (entry->has_device) {
            struct pci_address address = {
                entry->device.bus_number,
                entry->device.device,
                entry->device.function,
            };

            put_address(address);
        } else {
            put_text("-", 10);
        }

        if (entry->detail[0] != '\0')
            put_text(entry->detail, 1);
        else if (entry->status != 0)
            put_text(driver_status_string(entry->status), 1);

        console_putc('\n');
    }

    kprintf("\nStates: registered = no device bound, matched = no probe, "
            "active = usable, failed = probe error.\n");
    return SHELL_CONTINUE;
}

int cmd_hwinfo(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    const struct boot_info *boot = bootinfo_get();
    const struct acpi_info *acpi = acpi_info();

    kprintf("Hardware summary\n\n");
    kprintf("  Firmware        %s, %s\n", bootinfo_firmware_name(boot),
            bootinfo_protocol_name(boot));
    kprintf("  PCI             %u devices, legacy CAM\n",
            pci_ready() ? (unsigned)pci_devices()->count : 0u);

    if (acpi->present) {
        kprintf("  ACPI            RSDP %p, %s, %u tables",
                (void *)(uintptr_t)acpi->rsdp_address,
                acpi->xsdt ? "XSDT" : "RSDT",
                (unsigned)acpi->table_count);

        if (acpi->have_madt)
            kprintf(", MADT %u CPU%s",
                    (unsigned)acpi->madt.enabled_local_apics,
                    acpi->madt.enabled_local_apics == 1 ? "" : "s");

        kprintf("\n");
    } else {
        kprintf("  ACPI            %s\n", acpi_status_string(acpi->last_status));
    }

    kprintf("  ATA             %d drive%s", ata_count(),
            ata_count() == 1 ? "" : "s");

    if (ata_count() > 0) {
        kprintf(", %s, %u sectors", ata_model(), ata_sector_count());
    }

    kprintf("\n");
    kprintf("  NVMe            ");
    {
        const struct nvme_info *nvme = nvme_info();

        if (nvme->running)
            kprintf("%s, %u sectors read-only (%s)\n", nvme->model,
                    (unsigned)(nvme->blocks > 0xFFFFFFFFull
                                   ? 0xFFFFFFFFu
                                   : (uint32_t)nvme->blocks),
                    nvme_stage_string(nvme->stage));
        else
            kprintf("%s (%s)\n", nvme_status_string(nvme->last_status),
                    nvme_stage_string(nvme->stage));
    }
    kprintf("  USB             %s, %d device%s, %d HID keyboard%s\n",
            xhci_ready() ? "xHCI ready" : "no controller",
            usb_device_count(), usb_device_count() == 1 ? "" : "s",
            usb_hid_count(), usb_hid_count() == 1 ? "" : "s");
    kprintf("  Storage         %d block device%s\n", block_device_count(),
            block_device_count() == 1 ? "" : "s");
    kprintf("  AHCI/SATA       %d controller%s (driver not implemented)\n",
            ahci_controller_count(),
            ahci_controller_count() == 1 ? "" : "s");
    kprintf("  Keyboard        PS/2, USB HID boot protocol\n");
    return SHELL_CONTINUE;
}

int cmd_nvme(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    const struct nvme_info *info = nvme_info();

    kprintf("NVMe\n");

    if (!info->present) {
        kprintf("  Status          not present\n");
        kprintf("  Probe           %s\n", nvme_status_string(info->last_status));
        return SHELL_CONTINUE;
    }

    kprintf("  Status          %s (%s)\n",
            nvme_status_string(info->last_status),
            nvme_stage_string(info->stage));

    if (!info->running)
        return SHELL_CONTINUE;

    kprintf("  Controller      %04x:%04x at %02x:%02x.%u\n",
            (unsigned)info->vendor_id, (unsigned)info->device_id,
            (unsigned)info->bus, (unsigned)info->device,
            (unsigned)info->function);
    kprintf("  Model           %s\n", info->model[0] ? info->model : "unknown");
    kprintf("  Serial          %s\n",
            info->serial[0] ? info->serial : "unknown");
    kprintf("  Firmware        %s\n",
            info->firmware[0] ? info->firmware : "unknown");
    kprintf("  Version         %u.%u\n", (unsigned)(info->version >> 16),
            (unsigned)((info->version >> 8) & 0xFFu));
    kprintf("  Registers       %p, %u KiB, queue depth %u, stride %u\n",
            (void *)(uintptr_t)info->mmio_phys,
            (unsigned)(info->mmio_size / 1024),
            (unsigned)info->max_queue_entries + 1u,
            (unsigned)info->doorbell_stride);
    kprintf("  Namespace       id %u of %u, %u blocks of %u bytes\n",
            (unsigned)info->namespace_id, (unsigned)info->namespace_count,
            (unsigned)(info->blocks > 0xFFFFFFFFull ? 0xFFFFFFFFu
                                                    : (uint32_t)info->blocks),
            (unsigned)info->lba_size);
    kprintf("  Access          %s\n",
            info->read_only ? "read-only: NVM Read only, no write, no format"
                            : "read-write");
    kprintf("  Reads           %u, errors %u\n", (unsigned)info->reads,
            (unsigned)info->errors);
    return SHELL_CONTINUE;
}

int cmd_power(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    kprintf("Power management\n");
    kprintf("  Shutdown        %s%s\n", power_shutdown_method(),
            power_can_power_off() ? "" : " - the CPU halts instead");
    kprintf("  Reset           %s\n", power_reset_method());
    kprintf("  Commands        SHUTDOWN powers off, REBOOT restarts\n");
    kprintf("  Sources         ACPI FADT only, never a guessed port\n");
    return SHELL_CONTINUE;
}

int cmd_shutdown(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    if (!power_can_power_off())
        kprintf("ACPI S5 is unavailable: halting the CPU instead.\n");
    else
        kprintf("Shutting down (%s).\n", power_shutdown_method());

    power_shutdown();
}

int cmd_reboot(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    if (!power_can_reset())
        kprintf("No ACPI reset register: trying the chipset reset port.\n");
    else
        kprintf("Restarting (%s).\n", power_reset_method());

    power_reboot();
}
