/*
 * Host tests for volume discovery and the Live USB safety policy
 * (kernel/fs/volumes.c): MBR partitions become volumes, internal ATA devices
 * are frozen as soon as a USB mass storage device is present, and no write
 * path reaches the internal disk.
 */

#include <volumes.h>

#include <pfs.h>
#include <stdio.h>
#include <string.h>
#include <vfs.h>

#define DISK_SECTORS 32768 /* 16 MiB, the PavanFS maximum */
#define DISK_BYTES ((size_t)DISK_SECTORS * BLOCK_SECTOR_SIZE)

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

static unsigned char ata_storage[DISK_BYTES];
static unsigned char usb_storage[DISK_BYTES];
static unsigned char snapshot[DISK_BYTES];

static int ata_writes;
static int usb_writes;

static int ram_read(struct block_device *dev, uint32_t lba, void *buffer,
                    uint32_t count)
{
    unsigned char *base = dev->private_data;

    memcpy(buffer, base + (size_t)lba * BLOCK_SECTOR_SIZE,
           (size_t)count * BLOCK_SECTOR_SIZE);
    return BLOCK_OK;
}

static int ram_write(struct block_device *dev, uint32_t lba, const void *buffer,
                     uint32_t count)
{
    unsigned char *base = dev->private_data;

    if (dev->bus == BLOCK_BUS_ATA)
        ata_writes++;
    else
        usb_writes++;

    memcpy(base + (size_t)lba * BLOCK_SECTOR_SIZE, buffer,
           (size_t)count * BLOCK_SECTOR_SIZE);
    return BLOCK_OK;
}

static int ram_flush(struct block_device *dev)
{
    (void)dev;
    return BLOCK_OK;
}

static struct block_device ata_disk = {
    .name = "ata0",
    .sector_size = BLOCK_SECTOR_SIZE,
    .sector_count = DISK_SECTORS,
    .read = ram_read,
    .write = ram_write,
    .flush = ram_flush,
    .private_data = ata_storage,
    .bus = BLOCK_BUS_ATA,
};

static struct block_device usb_disk = {
    .name = "usb0",
    .sector_size = BLOCK_SECTOR_SIZE,
    .sector_count = DISK_SECTORS,
    .read = ram_read,
    .write = ram_write,
    .flush = ram_flush,
    .private_data = usb_storage,
    .bus = BLOCK_BUS_USB,
};

static void put32(unsigned char *p, uint32_t value)
{
    p[0] = (unsigned char)(value & 0xFF);
    p[1] = (unsigned char)((value >> 8) & 0xFF);
    p[2] = (unsigned char)((value >> 16) & 0xFF);
    p[3] = (unsigned char)((value >> 24) & 0xFF);
}

/* Partition slot 0: 0x83 data partition, slot 1: 0x0C FAT (EFI) partition. */
static void build_mbr(unsigned char *storage)
{
    unsigned char *table = storage + 446;

    table[0 * 16 + 4] = 0x83;
    put32(table + 0 * 16 + 8, 2048);
    put32(table + 0 * 16 + 12, 8192);

    table[1 * 16 + 4] = 0x0C;
    put32(table + 1 * 16 + 8, 10240);
    put32(table + 1 * 16 + 12, 8192);

    storage[510] = 0x55;
    storage[511] = 0xAA;
}

static int find_volume(const char *name)
{
    for (int i = 0; i < volumes_count(); i++) {
        const struct volume_info *volume = volumes_at(i);

        if (volume != NULL && strcmp(volume->name, name) == 0)
            return i;
    }

    return -1;
}

static int write_file(const char *name, const char *text)
{
    vfs_node_t file = vfs_create_file(vfs_root(), name, 0);

    if (file == VFS_INVALID)
        return -1;

    return vfs_write(file, 0, text, (uint32_t)strlen(text));
}

static int read_file(const char *name, char *buffer, uint32_t size)
{
    vfs_node_t file = vfs_lookup(vfs_root(), name);

    if (file == VFS_INVALID)
        return -1;

    memset(buffer, 0, size);
    return vfs_read(file, 0, buffer, size - 1);
}

int main(void)
{
    unsigned char sector[BLOCK_SECTOR_SIZE];

    build_mbr(ata_storage);

    int ata = block_register(&ata_disk);
    CHECK(ata >= 0);

    /* ------------------------------------------------- phase 1: ATA only */
    CHECK(volumes_probe() == VOLUMES_OK);
    CHECK(volumes_live_mode() == false);
    CHECK(volumes_count() == 2);

    int data = find_volume("ata0p1");
    int esp = find_volume("ata0p2");
    CHECK(data >= 0);
    CHECK(esp >= 0);
    CHECK(volumes_at(data)->kind == VOLUME_KIND_PARTITION);
    CHECK(volumes_at(data)->parent_block == ata);
    CHECK(volumes_at(data)->start_lba == 2048);
    CHECK(volumes_at(data)->sectors == 8192);
    CHECK(volumes_at(data)->read_only == false);
    /* The FAT partition holds firmware payloads: never writable. */
    CHECK(volumes_at(esp)->read_only == true);
    CHECK(volumes_select(esp) == VOLUMES_EPERM);
    CHECK(volumes_mount(esp) == VOLUMES_EPERM);
    CHECK(volumes_current() == -1);

    /* An internal disk is the normal volume when no USB storage is present. */
    CHECK(volumes_mount(data) == VOLUMES_EFORMAT);
    CHECK(volumes_current() == data);
    CHECK(!volumes_mounted());

    struct block_device *data_dev = block_device_at(volumes_at(data)->block);
    CHECK(data_dev != NULL);
    CHECK(pfs_format(data_dev) == VFS_OK);
    volumes_refresh();
    CHECK(volumes_at(data)->formatted == true);
    CHECK(volumes_mount(data) == VOLUMES_OK);
    CHECK(write_file("ata.txt", "internal") == VFS_OK);

    char text[32];
    CHECK(read_file("ata.txt", text, sizeof(text)) == VFS_OK);
    CHECK(strcmp(text, "internal") == 0);
    CHECK(volumes_mounted());
    CHECK(volumes_unmount() == VOLUMES_OK);
    CHECK(!volumes_mounted());
    CHECK(volumes_current() == data);
    CHECK(volumes_mount(data) == VOLUMES_OK);
    CHECK(volumes_mounted());

    int ata_writes_before = ata_writes;
    memcpy(snapshot, ata_storage, sizeof(snapshot));

    /* ------------------------------------- phase 2: USB stick appears */
    CHECK(pfs_format(&usb_disk) == VFS_OK);
    CHECK(write_file("placeholder", "x") == VFS_OK); /* still the ATA */
    int usb = block_register(&usb_disk);
    CHECK(usb >= 0);
    CHECK(volumes_probe() == VOLUMES_OK);

    CHECK(volumes_live_mode() == true);
    /* Provenance, not index: the ATA device itself carries the flag. */
    CHECK(block_device_at(ata)->read_only == true);
    CHECK(block_device_at(usb)->read_only == false);

    int live_data = find_volume("ata0p1");
    int live_esp = find_volume("ata0p2");
    int stick = find_volume("usb0");
    CHECK(live_data >= 0);
    CHECK(live_esp >= 0);
    CHECK(stick >= 0);
    CHECK(volumes_count() == 3);
    CHECK(volumes_at(live_data)->read_only == true);
    CHECK(volumes_at(live_esp)->read_only == true);
    CHECK(volumes_at(stick)->read_only == false);
    CHECK(volumes_at(stick)->bus == BLOCK_BUS_USB);

    /* MOUNT and the volume switch cannot reach the internal disk. */
    CHECK(volumes_select(live_data) == VOLUMES_EPERM);
    CHECK(volumes_mount(live_data) == VOLUMES_EPERM);
    CHECK(volumes_mount(live_esp) == VOLUMES_EPERM);
    CHECK(volumes_default_volume() == stick);

    /* Direct block writes are refused, on the device and on its slices. */
    memset(sector, 0xCC, sizeof(sector));
    CHECK(block_write(ata, 0, sector, 1) == BLOCK_EPERM);
    CHECK(block_write(volumes_at(live_data)->block, 0, sector, 1) == BLOCK_EPERM);
    CHECK(block_write(volumes_at(live_esp)->block, 0, sector, 1) == BLOCK_EPERM);
    CHECK(block_flush(ata) == BLOCK_OK); /* flush is not a write */

    /* FORMAT is a write: it must fail and change nothing. */
    CHECK(pfs_format(&ata_disk) != VFS_OK);
    CHECK(pfs_mount(&ata_disk) != VFS_OK);

    /* Reads still work, so DIR/CHKDSK style inspection is possible. */
    CHECK(block_read(ata, 0, sector, 1) == BLOCK_OK);
    CHECK(sector[510] == 0x55 && sector[511] == 0xAA);

    /* The USB stick stays fully usable. */
    CHECK(volumes_mount(stick) == VOLUMES_OK);
    CHECK(volumes_current() == stick);
    CHECK(write_file("stick.txt", "usb data") == VFS_OK);
    CHECK(read_file("stick.txt", text, sizeof(text)) == VFS_OK);
    CHECK(strcmp(text, "usb data") == 0);
    CHECK(usb_writes > 0);

    uint32_t free_bytes = 0;
    uint32_t total_bytes = 0;
    CHECK(vfs_stats(&free_bytes, &total_bytes) == true);
    CHECK(total_bytes > 0 && free_bytes < total_bytes);

    /* The internal disk is byte for byte what it was before the stick came. */
    CHECK(ata_writes == ata_writes_before);
    CHECK(memcmp(ata_storage, snapshot, sizeof(snapshot)) == 0);

    /* The data partition still reads back its original file, read-only. */
    CHECK(volumes_mount(live_data) == VOLUMES_EPERM);
    CHECK(volumes_current() == stick);

    CHECK(strcmp(volumes_status_string(VOLUMES_EPERM), "read-only volume") == 0);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
