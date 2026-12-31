#include <volumes.h>

#include <pfs.h>
#include <string.h>
#include <vfs.h>

#define MBR_SIGNATURE_OFFSET 510u
#define MBR_PARTITION_OFFSET 446u
#define MBR_PARTITION_SIZE 16u
#define MBR_PARTITION_COUNT 4u
#define MBR_TYPE_EMPTY 0x00u
#define MBR_TYPE_PROTECTIVE 0xEEu /* GPT protective entry: not handled */

static struct volume_info volumes[VOLUME_MAX];
static char slice_names[VOLUME_MAX][VOLUME_NAME_MAX];
static int volume_count;
static bool live_mode;
static int current_volume = -1;
static uint8_t sector_buffer[BLOCK_SECTOR_SIZE];

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static bool has_pfs_magic(int block)
{
    if (block_read(block, 0, sector_buffer, 1) != BLOCK_OK)
        return false;

    return memcmp(sector_buffer, PFS_MAGIC, 8) == 0;
}

/*
 * FAT partitions hold firmware payloads (the ESP of the USB image) that
 * PavanFS cannot use and must not overwrite, so they are never writable.
 */
static bool is_fat_type(uint8_t type)
{
    return type == 0x01u || type == 0x04u || type == 0x06u || type == 0x0Bu ||
           type == 0x0Cu || type == 0x0Eu;
}

static struct volume_info *add_volume(int block, int parent,
                                      uint32_t start_lba, uint32_t sectors,
                                      uint8_t kind, const char *name,
                                      bool read_only)
{
    if (volume_count >= VOLUME_MAX)
        return NULL;

    struct block_device *dev = block_device_at(block);

    if (dev == NULL)
        return NULL;

    struct volume_info *volume = &volumes[volume_count++];

    memset(volume, 0, sizeof(*volume));

    uint32_t i = 0;

    while (i + 1 < VOLUME_NAME_MAX && name[i] != '\0') {
        volume->name[i] = name[i];
        i++;
    }

    volume->name[i] = '\0';
    volume->block = block;
    volume->parent_block = parent;
    volume->bus = dev->bus;
    volume->kind = kind;
    volume->start_lba = start_lba;
    volume->sectors = sectors;
    volume->read_only = dev->read_only || read_only;
    volume->formatted = has_pfs_magic(block);
    volume->current = false;
    return volume;
}

/*
 * Name for a partition: the parent name plus "pN" (usb0p1, ata0p2, ...), so a
 * volume can always be traced back to the device and the partition number.
 */
static void partition_name(char *out, const char *parent, int number)
{
    uint32_t i = 0;

    while (i + 4 < VOLUME_NAME_MAX && parent[i] != '\0') {
        out[i] = parent[i];
        i++;
    }

    out[i++] = 'p';
    out[i++] = (char)('0' + (number % 10));
    out[i] = '\0';
}

static void probe_device(int index, struct block_device *dev)
{
    uint8_t mbr[BLOCK_SECTOR_SIZE];

    if (block_read(index, 0, mbr, 1) != BLOCK_OK)
        return;

    bool signature = mbr[MBR_SIGNATURE_OFFSET] == 0x55 &&
                     mbr[MBR_SIGNATURE_OFFSET + 1] == 0xAA;
    bool partitioned = false;

    if (signature) {
        for (uint32_t slot = 0; slot < MBR_PARTITION_COUNT; slot++) {
            const uint8_t *entry =
                mbr + MBR_PARTITION_OFFSET + slot * MBR_PARTITION_SIZE;
            uint8_t type = entry[4];
            uint32_t start = read32(entry + 8);
            uint32_t sectors = read32(entry + 12);

            if (type == MBR_TYPE_EMPTY || type == MBR_TYPE_PROTECTIVE ||
                sectors == 0)
                continue;

            if (start >= dev->sector_count ||
                sectors > dev->sector_count - start)
                continue;

            if (volume_count >= VOLUME_MAX)
                break;

            /* The slice keeps the name, so it must outlive this call. */
            char *name = slice_names[volume_count];

            partition_name(name, dev->name, (int)slot + 1);

            int slice = block_add_partition(index, start, sectors, name);

            if (slice < 0)
                continue;

            if (add_volume(slice, index, start, sectors,
                           VOLUME_KIND_PARTITION, name,
                           is_fat_type(type)) != NULL)
                partitioned = true;
        }
    }

    /*
     * A whole-device volume (the pre-0.8 layout).  Unformatted devices are
     * listed too, so `FORMAT C:` can still prepare a blank disk; nothing is
     * written during discovery.
     */
    if (!partitioned)
        (void)add_volume(index, -1, 0, dev->sector_count, VOLUME_KIND_WHOLE,
                         dev->name, false);
}

int volumes_probe(void)
{
    volume_count = 0;
    current_volume = -1;
    live_mode = false;

    for (int i = 0; i < block_device_count(); i++) {
        struct block_device *dev = block_device_at(i);

        if (dev == NULL || block_is_partition(i))
            continue;

        if (dev->bus == BLOCK_BUS_USB)
            live_mode = true;
    }

    if (live_mode) {
        /*
         * Live USB policy: the internal ATA disks are not our storage.  Mark
         * them read-only so no command, and no bug, can write to them.
         */
        for (int i = 0; i < block_device_count(); i++) {
            struct block_device *dev = block_device_at(i);

            if (dev != NULL && dev->bus == BLOCK_BUS_ATA)
                dev->read_only = true;
        }
    }

    for (int i = 0; i < block_device_count(); i++) {
        struct block_device *dev = block_device_at(i);

        if (dev == NULL || block_is_partition(i))
            continue;

        probe_device(i, dev);
    }

    return volume_count > 0 ? VOLUMES_OK : VOLUMES_ENODEV;
}

void volumes_refresh(void)
{
    for (int i = 0; i < volume_count; i++)
        volumes[i].formatted = has_pfs_magic(volumes[i].block);
}

int volumes_count(void)
{
    return volume_count;
}

const struct volume_info *volumes_at(int index)
{
    if (index < 0 || index >= volume_count)
        return NULL;

    return &volumes[index];
}

bool volumes_live_mode(void)
{
    return live_mode;
}

int volumes_current(void)
{
    return current_volume;
}

/*
 * A read-only volume can still be mounted for reading: PavanFS refuses every
 * write through device_read_only(), so an internal NVMe disk is visible as C:
 * without ever being modified.  FAT volumes and, in live mode, the internal
 * disks stay unmountable.
 */
static bool volume_mountable(const struct volume_info *volume)
{
    if (!volume->read_only)
        return true;

    if (live_mode && volume->bus != BLOCK_BUS_USB)
        return false;

    return volume->formatted;
}

int volumes_select(int index)
{
    const struct volume_info *volume = volumes_at(index);

    if (volume == NULL)
        return VOLUMES_ENODEV;

    if (!volume_mountable(volume))
        return VOLUMES_EPERM;

    block_set_current_volume(volume->block);
    vfs_set_backend(pfs_backend());

    for (int i = 0; i < volume_count; i++)
        volumes[i].current = false;

    volumes[index].current = true;
    current_volume = index;

    return VOLUMES_OK;
}

int volumes_mount(int index)
{
    const struct volume_info *volume = volumes_at(index);

    if (volume == NULL)
        return VOLUMES_ENODEV;

    if (!volume_mountable(volume))
        return VOLUMES_EPERM;

    struct block_device *dev = block_device_at(volume->block);

    if (dev == NULL)
        return VOLUMES_ENODEV;

    int rc = pfs_mount(dev);

    if (rc == VFS_OK) {
        /* Only now may the backend change: pfs_mount committed the new mount
         * and the hook closes user handles that belonged to the old one. */
        vfs_set_backend(pfs_backend());
        block_set_current_volume(volume->block);

        for (int i = 0; i < volume_count; i++)
            volumes[i].current = false;

        volumes[index].current = true;
        current_volume = index;
        return VOLUMES_OK;
    }

    if (rc == VFS_ENOTFORMATTED) {
        /* Blank or structurally damaged: select it as C: so FORMAT C: can
         * repair the volume, but do not claim that it was mounted. */
        (void)pfs_unmount();
        vfs_set_backend(pfs_backend());
        block_set_current_volume(volume->block);

        for (int i = 0; i < volume_count; i++)
            volumes[i].current = false;

        volumes[index].current = true;
        current_volume = index;
        return VOLUMES_EFORMAT;
    }

    /* A device error or a failed metadata read must leave the previous C:
     * exactly as it was. */
    return VOLUMES_EIO;
}

int volumes_unmount(void)
{
    if (current_volume < 0)
        return VOLUMES_ENODEV;

    if (!pfs_mounted())
        return VOLUMES_EFORMAT;

    if (pfs_unmount() != VFS_OK)
        return VOLUMES_EIO;

    return VOLUMES_OK;
}

bool volumes_mounted(void)
{
    return pfs_mounted();
}

int volumes_default_volume(void)
{
    int best = -1;

    for (int i = 0; i < volume_count; i++) {
        const struct volume_info *volume = &volumes[i];

        if (volume->read_only)
            continue;

        /* In live mode only USB volumes may become C:. */
        if (live_mode && volume->bus != BLOCK_BUS_USB)
            continue;

        if (volume->formatted)
            return i;

        if (best < 0)
            best = i;
    }

    return best;
}

const char *volumes_status_string(int status)
{
    switch (status) {
    case VOLUMES_OK:
        return "ok";
    case VOLUMES_ENODEV:
        return "no volume";
    case VOLUMES_EFULL:
        return "too many volumes";
    case VOLUMES_EFORMAT:
        return "no PavanFS file system";
    case VOLUMES_EPERM:
        return "read-only volume";
    case VOLUMES_EIO:
        return "device or metadata I/O error";
    default:
        return "unknown error";
    }
}
