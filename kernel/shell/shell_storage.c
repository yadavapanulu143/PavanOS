#include <ascii.h>
#include <bootinfo.h>
#include <console.h>
#include <pfs.h>
#include <shell_cmds.h>
#include <string.h>
#include <user_fs.h>
#include <vfs.h>
#include <volumes.h>

static void put_text(const char *text, uint32_t width)
{
    uint32_t length = 0;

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

    for (uint32_t k = 0; k < used; k++)
        console_putc(digits[used - 1 - k]);

    for (uint32_t k = used; k < width; k++)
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
    char digits[12];
    uint32_t used = 0;
    uint32_t length = 0;

    if (value == 0)
        digits[used++] = '0';

    while (value > 0) {
        digits[used++] = (char)('0' + (value % 10));
        value /= 10;
    }

    for (uint32_t k = 0; k < used; k++)
        text[length++] = digits[used - 1 - k];

    for (uint32_t k = 0; unit[k] != '\0'; k++)
        text[length++] = unit[k];

    text[length] = '\0';
    put_text(text, width);
}

static const char *volume_bus_name(const struct volume_info *volume)
{
    switch (volume->bus) {
    case BLOCK_BUS_ATA:
        return volume->read_only ? "ata/ro" : "ata";
    case BLOCK_BUS_USB:
        return volume->read_only ? "usb/ro" : "usb";
    case BLOCK_BUS_NVME:
        return volume->read_only ? "nvme/ro" : "nvme";
    default:
        return "?";
    }
}

void shell_volumes_print(void)
{
    int count = volumes_count();

    if (count == 0) {
        kprintf("No volumes.\n");
        return;
    }

    kprintf("  #  Volume    Bus     Sectors   Size        Filesystem\n");

    for (int i = 0; i < count; i++) {
        const struct volume_info *volume = volumes_at(i);

        if (volume == NULL)
            continue;

        console_puts(volume->current ? "  *" : "   ");
        console_putc((char)('0' + i % 10));
        console_puts("  ");
        put_text(volume->name, 10);
        put_text(volume_bus_name(volume), 8);
        put_uint(volume->sectors, 10);
        put_size(volume->sectors, 12);
        console_puts(volume->formatted ? "PavanFS" : "not formatted");
        console_putc('\n');
    }
}

int cmd_mount(struct shell_state *state, const struct shell_args *args)
{
    if (args->count < 2) {
        kprintf("Volumes:\n");
        shell_volumes_print();
        kprintf("\nMOUNT <n> mounts volume n as C:.\n");
        return SHELL_CONTINUE;
    }

    int index = 0;

    for (const char *p = args->argv[1]; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            kprintf("Invalid volume number: %s\n", args->argv[1]);
            return SHELL_CONTINUE;
        }

        index = index * 10 + (*p - '0');
    }

    const struct volume_info *volume = volumes_at(index);

    if (volume == NULL) {
        kprintf("No such volume: %d\n", index);
        return SHELL_CONTINUE;
    }

    vfs_guard_enter();
    int rc = volumes_mount(index);
    vfs_guard_leave();

    if (rc == VOLUMES_EPERM) {
        if (volumes_live_mode() && volume->bus == BLOCK_BUS_ATA)
            kprintf("%s is read-only: live USB mode never writes to internal "
                    "disks.\n",
                    volume->name);
        else
            kprintf("%s is read-only: PavanOS does not write to that "
                    "volume.\n",
                    volume->name);

        return SHELL_CONTINUE;
    }

    if (rc == VOLUMES_EFORMAT) {
        state->cwd = vfs_root();
        kprintf("%s is now C:, but it is not formatted "
                "(run FORMAT C: to prepare it).\n",
                volume->name);
        return SHELL_CONTINUE;
    }

    if (rc != VOLUMES_OK) {
        kprintf("Cannot mount %s: %s\n", volume->name,
                volumes_status_string(rc));
        return SHELL_CONTINUE;
    }

    state->cwd = vfs_root();
    kprintf("%s mounted as C:, %u KiB free of %u KiB\n", volume->name,
            pfs_free_bytes() / 1024, pfs_total_bytes() / 1024);
    return SHELL_CONTINUE;
}

int cmd_unmount(struct shell_state *state, const struct shell_args *args)
{
    if (args->count >= 2 && !(ascii_strieq(args->argv[1], "C:") ||
                              ascii_strieq(args->argv[1], "C"))) {
        kprintf("The syntax of the command is incorrect. Usage: UNMOUNT [C:]\n");
        return SHELL_CONTINUE;
    }

    if (volumes_current() < 0) {
        kprintf("No volume is selected; there is nothing to unmount.\n");
        return SHELL_CONTINUE;
    }

    if (!volumes_mounted()) {
        kprintf("Drive C: is not mounted.\n");
        return SHELL_CONTINUE;
    }

    /* The count and the unmount must be atomic against a user process
     * opening a handle in between. */
    vfs_guard_enter();
    int open = user_fs_open_count();
    int rc = open == 0 ? volumes_unmount() : VOLUMES_OK;
    vfs_guard_leave();

    if (open > 0) {
        kprintf("Drive C: is busy: %d open file or directory handle%s.\n",
                open, open == 1 ? "" : "s");
        kprintf("Close the handle%s before unmounting.\n",
                open == 1 ? "" : "s");
        return SHELL_CONTINUE;
    }

    if (rc != VOLUMES_OK) {
        kprintf("Cannot unmount C: %s\n", volumes_status_string(rc));
        return SHELL_CONTINUE;
    }

    state->cwd = VFS_INVALID;
    kprintf("Drive C: unmounted. The volume remains selected for FORMAT C:.\n");
    return SHELL_CONTINUE;
}

int cmd_disks(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    int count = block_device_count();

    if (count == 0) {
        kprintf("No block devices.\n");
        return SHELL_CONTINUE;
    }

    kprintf("Disks:\n");
    kprintf("  #  Device      Type      Sectors   Size        State\n");

    for (int i = 0; i < count; i++) {
        struct block_device *dev = block_device_at(i);

        if (dev == NULL)
            continue;

        console_putc(' ');
        console_putc(' ');
        console_putc((char)('0' + i % 10));
        console_puts("  ");
        put_text(dev->name != NULL ? dev->name : "?", 12);
        put_text(dev->bus == BLOCK_BUS_USB  ? "usb"
                 : dev->bus == BLOCK_BUS_ATA ? "ata"
                                             : "?",
                 10);
        put_uint(dev->sector_count, 10);
        put_size(dev->sector_count, 12);

        if (block_is_partition(i))
            console_puts("partition");

        if (dev->read_only)
            console_puts(block_is_partition(i) ? ", read-only" : "read-only");

        console_putc('\n');
    }

    if (volumes_live_mode())
        kprintf("\nLive USB mode: internal ATA disks are read-only.\n");

    kprintf("\nUse MOUNT to list volumes and select drive C:.\n");
    return SHELL_CONTINUE;
}

int cmd_bootinfo(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    const struct boot_info *boot = bootinfo_get();

    if (boot->magic != BOOTINFO_MAGIC) {
        kprintf("Boot information is not available.\n");
        return SHELL_CONTINUE;
    }

    unsigned cols = 0;
    unsigned rows = 0;

    console_screen_size(&cols, &rows);

    kprintf("Boot\n");
    kprintf("  Firmware        %s\n", bootinfo_firmware_name(boot));
    kprintf("  Protocol        %s\n", bootinfo_protocol_name(boot));
    kprintf("  Loader          %s\n",
            (boot->flags & BOOT_FLAG_LOADER) != 0 ? boot->loader : "unknown");

    if ((boot->flags & BOOT_FLAG_CMDLINE) != 0)
        kprintf("  Command line    %s\n", boot->cmdline);

    if ((boot->flags & BOOT_FLAG_BOOT_DRIVE) != 0)
        kprintf("  Boot drive      0x%02x\n", boot->boot_drive);
    else
        kprintf("  Boot drive      none (UEFI)\n");

    kprintf("  Information     %u bytes at %p\n", boot->info_bytes,
            (void *)boot->info_phys);
    kprintf("  Memory          %u KiB low, %u KiB high\n", boot->mem_lower_kib,
            boot->mem_upper_kib);
    kprintf("  Memory map      %u regions, %llu KiB usable\n", boot->memmap.count,
            (unsigned long long)(boot->memmap.usable_bytes / 1024));

    kprintf("\nScreen\n");
    kprintf("  Backend         %s\n", console_screen_name());
    kprintf("  Text grid       %ux%u characters\n", cols, rows);

    if ((boot->flags & BOOT_FLAG_FRAMEBUFFER) != 0)
        kprintf("  Framebuffer     %ux%u, %u bpp, pitch %u, at %p\n",
                boot->fb.width, boot->fb.height, boot->fb.bpp, boot->fb.pitch,
                (void *)boot->fb.address);
    else
        kprintf("  Framebuffer     none (VGA text mode)\n");

    return SHELL_CONTINUE;
}
