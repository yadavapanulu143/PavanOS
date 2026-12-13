#include <block.h>

#include <stddef.h>

static struct block_device *devices[BLOCK_MAX_DEVICES];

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

    if (lba >= dev->sector_count || count > dev->sector_count - lba)
        return BLOCK_ERANGE;

    return BLOCK_OK;
}

int block_read(int index, uint32_t lba, void *buffer, uint32_t count)
{
    int status = validate(index, lba, buffer, count, false);

    if (status != BLOCK_OK)
        return status;

    return block_device_at(index)->read(block_device_at(index), lba, buffer, count);
}

int block_write(int index, uint32_t lba, const void *buffer, uint32_t count)
{
    int status = validate(index, lba, buffer, count, true);

    if (status != BLOCK_OK)
        return status;

    return block_device_at(index)->write(block_device_at(index), lba, buffer, count);
}

int block_flush(int index)
{
    struct block_device *dev = block_device_at(index);

    if (dev == 0)
        return BLOCK_ENODEV;

    if (dev->flush == 0)
        return BLOCK_OK;

    return dev->flush(dev);
}
