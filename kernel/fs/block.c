#include <block.h>

#include <stddef.h>

static struct block_device *devices[BLOCK_MAX_DEVICES];
static struct block_device slices[BLOCK_MAX_DEVICES];

int block_register(struct block_device *dev)
{
    if (dev == 0 || dev->sector_size == 0 || dev->sector_count == 0 ||
        dev->read == 0 || dev->write == 0)
        return BLOCK_EINVAL;

    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i] == dev)
            return i;
    }

    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i] == 0) {
            devices[i] = dev;
            return i;
        }
    }

    return BLOCK_ENODEV;
}

int block_add_partition(int parent, uint32_t start_lba, uint32_t sectors,
                        const char *name)
{
    struct block_device *parent_dev = block_device_at(parent);

    if (parent_dev == 0 || sectors == 0 || parent_dev->is_slice)
        return BLOCK_ENODEV;

    if (start_lba >= parent_dev->sector_count ||
        sectors > parent_dev->sector_count - start_lba)
        return BLOCK_ERANGE;

    /* Volume discovery can run again after a rescan.  Reuse the slice that
     * already describes this partition so a mounted file system keeps
     * pointing at the same block_device. */
    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        struct block_device *slice = &slices[i];

        if (slice->name != 0 && slice->is_slice &&
            slice->parent == parent && slice->start_lba == start_lba &&
            slice->sector_count == sectors) {
            slice->name = name;
            slice->read_only = parent_dev->read_only;
            slice->bus = parent_dev->bus;
            return block_register(slice);
        }
    }

    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        struct block_device *slice = &slices[i];

        if (slice->name == 0) {
            slice->name = name;
            slice->sector_size = parent_dev->sector_size;
            slice->sector_count = sectors;
            slice->read = parent_dev->read;
            slice->write = parent_dev->write;
            slice->flush = parent_dev->flush;
            slice->private_data = 0;
            slice->bus = parent_dev->bus;
            slice->read_only = parent_dev->read_only;
            slice->is_slice = true;
            slice->parent = parent;
            slice->start_lba = start_lba;

            int index = block_register(slice);

            if (index < 0) {
                slice->name = 0;
                slice->is_slice = false;
            }

            return index;
        }
    }

    return BLOCK_ENODEV;
}

bool block_is_partition(int index)
{
    struct block_device *dev = block_device_at(index);

    return dev != 0 && dev->is_slice;
}

static int current_volume = -1;

int block_current_volume(void)
{
    return current_volume;
}

void block_set_current_volume(int index)
{
    if (index >= 0 && index < BLOCK_MAX_DEVICES && devices[index] != 0)
        current_volume = index;
    else if (index < 0)
        current_volume = -1;
}

int block_device_count(void)
{
    int count = 0;

    for (int i = 0; i < BLOCK_MAX_DEVICES; i++) {
        if (devices[i] != 0)
            count++;
    }

    return count;
}

struct block_device *block_device_at(int index)
{
    if (index < 0 || index >= BLOCK_MAX_DEVICES)
        return 0;
    return devices[index];
}

const char *block_status_string(int status)
{
    switch (status) {
    case BLOCK_OK:       return "ok";
    case BLOCK_EINVAL:   return "invalid argument";
    case BLOCK_ENODEV:   return "no such device";
    case BLOCK_ERANGE:   return "sector out of range";
    case BLOCK_EIO:      return "device error";
    case BLOCK_ETIMEOUT: return "device timeout";
    case BLOCK_ENOSYS:   return "not supported";
    case BLOCK_EPERM:    return "volume is read-only";
    default:             return "unknown error";
    }
}

static int validate(int index, uint32_t lba, const void *buffer, uint32_t count,
                    bool write)
{
    struct block_device *dev = block_device_at(index);

    if (dev == 0)
        return BLOCK_ENODEV;

    if (buffer == 0 || count == 0)
        return BLOCK_EINVAL;

    if (write && dev->write == 0)
        return BLOCK_ENOSYS;

    if (write && dev->read_only)
        return BLOCK_EPERM;

    if (lba >= dev->sector_count || count > dev->sector_count - lba)
        return BLOCK_ERANGE;

    return BLOCK_OK;
}

int block_read(int index, uint32_t lba, void *buffer, uint32_t count)
{
    int status = validate(index, lba, buffer, count, false);

    if (status != BLOCK_OK)
        return status;

    struct block_device *dev = block_device_at(index);

    if (dev->is_slice)
        return block_read(dev->parent, dev->start_lba + lba, buffer, count);

    return dev->read(dev, lba, buffer, count);
}

int block_write(int index, uint32_t lba, const void *buffer, uint32_t count)
{
    int status = validate(index, lba, buffer, count, true);

    if (status != BLOCK_OK)
        return status;

    struct block_device *dev = block_device_at(index);

    if (dev->is_slice)
        return block_write(dev->parent, dev->start_lba + lba, buffer, count);

    return dev->write(dev, lba, buffer, count);
}

int block_flush(int index)
{
    struct block_device *dev = block_device_at(index);

    if (dev == 0)
        return BLOCK_ENODEV;

    if (dev->is_slice)
        return block_flush(dev->parent);

    if (dev->flush == 0)
        return BLOCK_OK;

    return dev->flush(dev);
}
