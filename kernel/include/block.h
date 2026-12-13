#ifndef PAVANOS_BLOCK_H
#define PAVANOS_BLOCK_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Generic block device layer.
 *
 * Drivers (ATA, and later others) register a struct block_device; the rest of
 * the kernel only uses the block_* wrappers below, which validate the device,
 * the request size and the sector range before calling into the driver.
 */

#define BLOCK_SECTOR_SIZE 512
#define BLOCK_MAX_DEVICES 4

enum block_status {
    BLOCK_OK = 0,
    BLOCK_EINVAL = -1,      /* null buffer, zero count, bad alignment    */
    BLOCK_ENODEV = -2,      /* unknown device index                      */
    BLOCK_ERANGE = -3,      /* request outside the device                */
    BLOCK_EIO = -4,         /* device reported an error                  */
    BLOCK_ETIMEOUT = -5,    /* device did not become ready               */
    BLOCK_ENOSYS = -6       /* operation not supported by the driver     */
};

struct block_device {
    const char *name;
    uint32_t sector_size;
    uint32_t sector_count;
    int (*read)(struct block_device *dev, uint32_t lba, void *buffer, uint32_t count);
    int (*write)(struct block_device *dev, uint32_t lba, const void *buffer, uint32_t count);
    int (*flush)(struct block_device *dev);
    void *private_data;
};

/* Returns a device index >= 0, or BLOCK_ENODEV when the table is full. */
int block_register(struct block_device *dev);

/* The volume that drive C: refers to (-1 when nothing is selected). */
int block_current_volume(void);
void block_set_current_volume(int index);

int block_device_count(void);
struct block_device *block_device_at(int index);
const char *block_status_string(int status);

/* Sector-addressed helpers: count sectors of dev->sector_size bytes. */
int block_read(int index, uint32_t lba, void *buffer, uint32_t count);
int block_write(int index, uint32_t lba, const void *buffer, uint32_t count);
int block_flush(int index);

#endif
