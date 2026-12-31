/*
 * PavanOS kernel entry point.
 *
 * Called by boot/boot.S in 64-bit long mode with the boot protocol magic and
 * the physical address of the boot information structure.  Multiboot 1 (the
 * BIOS path) and Multiboot 2 (the UEFI path) are both accepted; bootinfo_init
 * normalises them into one structure, so everything below is shared.
 */

#include <acpi.h>
#include <ata.h>
#include <block.h>
#include <bootinfo.h>
#include <console.h>
#include <dma.h>
#include <driver.h>
#include <gdt.h>
#include <heap.h>
#include <io.h>
#include <ipc.h>
#include <isr.h>
#include <keyboard.h>
#include <kheap.h>
#include <memfs.h>
#include <multiboot.h>
#include <pfs.h>
#include <pci_io.h>
#include <pic.h>
#include <pit.h>
#include <pmm.h>
#include <shell.h>
#include <stdint.h>
#include <thread.h>
#include <user.h>
#include <user_fs.h>
#include <usb_core.h>
#include <usb_hid.h>
#include <usb_storage.h>
#include <vfs.h>
#include <volumes.h>
#include <vga.h>
#include <nvme.h>
#include <vmm.h>
#include <xhci.h>

static const char *memory_error;

static int xhci_probe(const struct driver_device *device)
{
    (void)device;
    return xhci_init();
}

static int nvme_probe(const struct driver_device *device)
{
    (void)device;
    return nvme_init();
}

static const struct driver boot_drivers[] = {
    {
        .name = "xhci",
        .description = "USB xHCI host controller",
        .bus = DRIVER_BUS_PCI,
        .match = {
            .class_code = PCI_CLASS_SERIAL_BUS,
            .subclass = PCI_SUBCLASS_USB,
            .prog_if = PCI_USB_PROG_IF_XHCI,
            .mask = DRIVER_MATCH_CLASS | DRIVER_MATCH_SUBCLASS |
                    DRIVER_MATCH_PROG_IF,
        },
        .probe = xhci_probe,
    },
    {
        .name = "ata-pio",
        .description = "ATA PIO primary channel",
        .bus = DRIVER_BUS_PLATFORM,
    },
    {
        .name = "ahci",
        .description = "AHCI/SATA (not implemented)",
        .bus = DRIVER_BUS_PCI,
        .match = {
            .class_code = PCI_CLASS_STORAGE,
            .subclass = PCI_SUBCLASS_SATA,
            .prog_if = PCI_SATA_PROG_IF_AHCI,
            .mask = DRIVER_MATCH_CLASS | DRIVER_MATCH_SUBCLASS |
                    DRIVER_MATCH_PROG_IF,
        },
    },
    {
        .name = "nvme",
        .description = "NVMe namespace (read-only)",
        .bus = DRIVER_BUS_PCI,
        .match = {
            .class_code = PCI_CLASS_STORAGE,
            .subclass = PCI_SUBCLASS_NVME,
            .prog_if = PCI_NVME_PROG_IF,
            .mask = DRIVER_MATCH_CLASS | DRIVER_MATCH_SUBCLASS |
                    DRIVER_MATCH_PROG_IF,
        },
        .probe = nvme_probe,
    },
    {
        .name = "usb-storage",
        .description = "USB mass storage (BOT/SCSI)",
        .bus = DRIVER_BUS_USB,
    },
    {
        .name = "usb-hid",
        .description = "USB HID boot keyboard",
        .bus = DRIVER_BUS_USB,
    },
    {
        .name = "acpi",
        .description = "ACPI read-only discovery",
        .bus = DRIVER_BUS_ACPI,
    },
};

static const size_t boot_driver_count =
    sizeof(boot_drivers) / sizeof(boot_drivers[0]);

static void usb_hid_task(void *arg)
{
    (void)arg;

    for (;;) {
        (void)usb_hid_poll();
        thread_sleep(1);
    }
}

/* Bring up physical memory, paging, the kernel heap and DMA buffers.  Nothing
 * is printed here: on UEFI the screen only becomes visible once the
 * framebuffer console is installed, which needs paging first. */
static void memory_init(void)
{
    const struct boot_info *boot = bootinfo_get();

    int rc = pmm_init(boot);

    if (rc != PMM_OK) {
        memory_error = pmm_status_string(rc);
        return;
    }

    rc = vmm_init();

    if (rc != VMM_OK) {
        memory_error = vmm_status_string(rc);
        return;
    }

    isr_set_page_fault_hook(vmm_handle_page_fault);

    if (kheap_init() != 0) {
        memory_error = "heap initialisation failed";
        return;
    }

    dma_init();

    /* Keep the framebuffer out of the hands of the allocator. */
    if ((boot->flags & BOOT_FLAG_FRAMEBUFFER) != 0)
        (void)pmm_reserve(boot->fb.address,
                          (uint64_t)boot->fb.pitch * boot->fb.height,
                          "framebuffer");
}

static void memory_report(void)
{
    struct pmm_stats pmm;
    struct vmm_stats vm;
    struct heap_stats heap;

    pmm_get_stats(&pmm);
    vmm_get_stats(&vm);
    kheap_get_stats(&heap);

    kprintf("Memory: %u MiB usable, %u pages of 4 KiB, %u free\n",
            (unsigned)(pmm.usable_bytes / (1024u * 1024u)),
            (unsigned)pmm.usable_pages, (unsigned)pmm.free_pages);
    kprintf("Paging: 4 KiB pages, %u windows, NX %s\n", vm.windows,
            vm.nx ? "enabled" : "disabled");
    kprintf("Heap: %u KiB mapped, %u KiB free\n",
            (unsigned)(heap.total_bytes / 1024u),
            (unsigned)(heap.free_bytes / 1024u));
}

void kmain(uint32_t magic, uint32_t mb_info)
{
    console_init();

    int boot_rc = bootinfo_init(magic, mb_info);
    const struct boot_info *boot = bootinfo_get();

    if (boot_rc != 0) {
        kprintf("PAVANOS\nboot error: unusable boot information "
                "(magic 0x%x, code %d)\n",
                magic, boot_rc);
        cpu_halt_forever();
    }

    isr_init();

    /* Ring 3 selectors and the TSS (RSP0) are part of the privilege model,
     * so they are installed before any task can be created. */
    gdt_init();

    pic_remap(PIC_MASTER_OFFSET, PIC_SLAVE_OFFSET);
    pic_set_mask_all();
    irq_register(1, keyboard_handler);
    keyboard_init();

    memory_init();

    /*
     * A UEFI boot has no VGA text mode, so the screen becomes a framebuffer
     * console.  BIOS boots keep 0xB8000 text mode and see no framebuffer tag.
     */
    bool framebuffer = (boot->flags & BOOT_FLAG_FRAMEBUFFER) != 0 &&
                       console_use_framebuffer(&boot->fb);

    kprintf("PAVANOS\n");

    if (memory_error != NULL) {
        kprintf("Memory: %s\n", memory_error);
        kprintf("  System halted: the kernel needs working paging.\n");
        cpu_halt_forever();
    }

    kprintf("Operating System successfully started!\n");
    kprintf("Kernel: Running\n");
    kprintf("Architecture: x86_64\n");
    kprintf("Boot: %s firmware, %s%s%s\n", bootinfo_firmware_name(boot),
            bootinfo_protocol_name(boot),
            (boot->flags & BOOT_FLAG_LOADER) != 0 ? ", " : "",
            (boot->flags & BOOT_FLAG_LOADER) != 0 ? boot->loader : "");

    if (framebuffer)
        kprintf("Screen: framebuffer %ux%u, %u bpp\n", boot->fb.width,
                boot->fb.height, boot->fb.bpp);
    else
        kprintf("Screen: vga text %ux%u\n", VGA_COLS, VGA_ROWS);

    memory_report();

    kprintf("Interrupts: enabled\n");
    kprintf("Keyboard: ready\n");

    /* PCI: enumerate the bus tree before any driver needs it. */
    int pci_count = pci_probe();

    if (pci_count > 0)
        kprintf("PCI: %u devices, legacy CAM 0xCF8/0xCFC\n", (unsigned)pci_count);
    else
        kprintf("PCI: no devices found\n");

    /* ACPI is read-only discovery: it never writes firmware memory and never
     * programs power management. */
    int acpi_rc = acpi_init();

    if (acpi_rc == ACPI_OK) {
        const struct acpi_info *acpi = acpi_info();

        if (acpi->have_madt)
            kprintf("ACPI: %s, %u tables, %u local APIC%s\n",
                    acpi->root_signature, (unsigned)acpi->table_count,
                    (unsigned)acpi->madt.enabled_local_apics,
                    acpi->madt.enabled_local_apics == 1 ? "" : "s");
        else
            kprintf("ACPI: %s, %u tables, MADT absent\n",
                    acpi->root_signature, (unsigned)acpi->table_count);
    } else {
        kprintf("ACPI: %s\n", acpi_status_string(acpi_rc));
    }

    driver_reset();

    for (size_t i = 0; i < boot_driver_count; i++)
        (void)driver_register(&boot_drivers[i]);

    (void)driver_bind("acpi", NULL, acpi_rc, acpi_status_string(acpi_rc));
    (void)driver_probe_all(pci_devices());

    /* Multitasking: process table, idle thread and the round-robin scheduler.
     * The timer is programmed but stays masked until interrupts are on. */
    if (thread_init() != THREAD_OK) {
        kprintf("Tasks: scheduler initialisation failed\n");
        cpu_halt_forever();
    }

    /* User mode: per-process page tables, int 0x80 and fault containment. */
    if (user_init() != USER_OK) {
        kprintf("User mode: unavailable (address space setup failed)\n");
    }

    /* File system syscalls: serialise VFS access and install the handle hooks
     * before any task can reach the shell. */
    ipc_init();
    user_fs_init();

    if (pit_init(THREAD_TIMER_HZ) != PIT_OK) {
        kprintf("Tasks: timer initialisation failed\n");
        cpu_halt_forever();
    }

    irq_register(0, pit_tick);
    pic_clear_mask(0);

    kprintf("Tasks: round-robin, %u Hz timer, %u tick slice\n",
            pit_frequency(), (unsigned)SCHED_SLICE_TICKS);

    if (user_ready())
        kprintf("User mode: ring 3, int 0x80, %u user programs "
                "(%u PEXE, %u ELF64), per-process page tables\n",
                user_image_total() + elf_image_total(), user_image_total(),
                elf_image_total());
    else
        kprintf("User mode: unavailable\n");

#if PAVANOS_FAULT_TEST == 3
    kprintf("Fault test: raising breakpoint\n");
    __asm__ volatile("int $3");
#elif PAVANOS_FAULT_TEST == 14
    kprintf("Fault test: reading an unmapped address\n");
    {
        volatile uint64_t *unmapped = (volatile uint64_t *)(uintptr_t)0x00007F0000000000ull;
        kprintf("Fault test: unexpected value %p\n", (void *)(uintptr_t)*unmapped);
    }
#endif

    __asm__ volatile("sti");

    /* Adopt the boot context as the main kernel thread and start preemption. */
    thread_start();

    /* Storage: internal ATA disks, then USB mass storage. */
    int disk = ata_init();
    bool have_disk = disk >= 0;

    (void)driver_bind("ata-pio", NULL, have_disk ? 0 : disk,
                      have_disk ? "primary channel" : block_status_string(disk));

    if (have_disk)
        kprintf("Disk: ATA PIO %s, %u sectors (%u KiB)\n", ata_model(),
                ata_sector_count(), ata_sector_count() / 2);
    else
        kprintf("Disk: none (%s)\n", block_status_string(disk));

    const struct nvme_info *nvme = nvme_info();

    if (nvme->running)
        kprintf("Disk: NVMe %s, %u blocks read-only\n",
                nvme->model[0] ? nvme->model : "namespace",
                (unsigned)(nvme->blocks > 0xFFFFFFFFull
                               ? 0xFFFFFFFFu
                               : (uint32_t)nvme->blocks));
    else if (nvme->present)
        kprintf("Disk: NVMe present, %s at %s\n",
                nvme_status_string(nvme->last_status),
                nvme_stage_string(nvme->stage));

    const struct driver_entry *xhci_entry = driver_find("xhci");
    int usb_rc = xhci_ready()
                     ? XHCI_OK
                     : (xhci_entry != NULL &&
                                xhci_entry->state == DRIVER_FAILED
                            ? xhci_entry->status
                            : XHCI_ENODEV);

    if (usb_rc == XHCI_OK) {
        const struct xhci_info *info = xhci_info();

        kprintf("USB: xHCI %u.%u, %u ports, %u slots\n", info->version_major,
                info->version_minor, (unsigned)info->max_ports,
                (unsigned)info->max_slots);

        usb_init();

        int devices = usb_scan();

        kprintf("USB: %d device%s\n", devices, devices == 1 ? "" : "s");

        int hid_count = usb_hid_init();

        if (hid_count > 0) {
            kprintf("USB: %d HID keyboard%s\n", hid_count,
                    hid_count == 1 ? "" : "s");
            (void)driver_bind("usb-hid", NULL, 0, "boot keyboard");
            (void)thread_spawn("USBHID", usb_hid_task, NULL);
        }

        int volumes = usb_storage_init();

        (void)driver_bind("usb-storage", NULL, volumes > 0 ? 0 : -2,
                          volumes > 0 ? "mass storage" : "no volume");

        for (int i = 0; i < volumes; i++) {
            const struct usb_storage_info *storage = usb_storage_at(i);

            kprintf("USB: %s %s, %u sectors\n",
                    storage->vendor[0] ? storage->vendor : "storage",
                    storage->product, (unsigned)storage->sector_count);
        }
    } else {
        kprintf("USB: %s\n", xhci_status_string(usb_rc));
    }

    /*
     * Find the PavanFS volume.  Discovery only reads; nothing is formatted or
     * written here, and in live mode the internal disks are already read-only.
     */
    int found = volumes_probe();

    if (found == VOLUMES_OK) {
        if (volumes_live_mode())
            kprintf("Storage: live USB mode, internal disks are read-only\n");

        int pick = volumes_default_volume();

        if (pick >= 0 && volumes_select(pick) == VOLUMES_OK) {
            const struct volume_info *volume = volumes_at(pick);

            if (volume->formatted) {
                if (pfs_mount(block_device_at(volume->block)) == VFS_OK)
                    kprintf("Filesystem: %s on %s, %u KiB free of %u KiB\n",
                            vfs_backend_name(), volume->name,
                            pfs_free_bytes() / 1024, pfs_total_bytes() / 1024);
                else
                    kprintf("Filesystem: %s damaged on %s (FORMAT C: erases "
                            "it)\n",
                            vfs_backend_name(), volume->name);
            } else {
                kprintf("Filesystem: %s not formatted on %s (run FORMAT C:)\n",
                        vfs_backend_name(), volume->name);
            }
        }
    } else {
        kprintf("Storage: %s\n", volumes_status_string(found));
    }

    /* Nothing persistent was found: fall back to the in-memory volume. */
    if (volumes_current() < 0) {
        vfs_set_backend(&memfs_backend);
        vfs_init();
        kprintf("Filesystem: %s (not persistent)\n", vfs_backend_name());
    }

    shell_run();

    /* EXIT returns here: keep servicing interrupts but do nothing else. */
    for (;;)
        __asm__ volatile("sti; hlt");
}
