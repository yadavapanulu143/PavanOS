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
#define BLOCK_MAX_DEVICES 12

enum block_status {
    BLOCK_OK = 0,
    BLOCK_EINVAL = -1,      /* null buffer, zero count, bad alignment    */
    BLOCK_ENODEV = -2,      /* unknown device index                      */
    BLOCK_ERANGE = -3,      /* request outside the device                */
    BLOCK_EIO = -4,         /* device reported an error                  */
    BLOCK_ETIMEOUT = -5,    /* device did not become ready               */
    BLOCK_ENOSYS = -6,      /* operation not supported by the driver     */
    BLOCK_EPERM = -7        /* write refused: the volume is read-only    */
};

/*
 * Which bus a device came from.  This is provenance recorded by the driver,
 * never a guess from an index: the Live USB policy refuses writes to internal
 * disks based on it.
 */
enum block_bus {
    BLOCK_BUS_NONE = 0,
    BLOCK_BUS_ATA = 1,      /* internal ATA/SATA port: not removable     */
    BLOCK_BUS_USB = 2,      /* USB mass storage: the Live USB medium     */
    BLOCK_BUS_NVME = 3,     /* internal NVMe namespace: read-only        */
};

struct block_device {
    const char *name;
    uint32_t sector_size;
    uint32_t sector_count;
    int (*read)(struct block_device *dev, uint32_t lba, void *buffer, uint32_t count);
    int (*write)(struct block_device *dev, uint32_t lba, const void *buffer, uint32_t count);
    int (*flush)(struct block_device *dev);
    void *private_data;

    uint8_t bus;         /* enum block_bus */
    bool read_only;      /* the layer refuses writes before the driver */
    bool is_slice;       /* a partition view, not a real device */
    int parent;          /* device index of the slice's parent */
    uint32_t start_lba;  /* offset inside the parent */
};

/* Returns a device index >= 0, or BLOCK_ENODEV when the table is full. */
int block_register(struct block_device *dev);

/*
 * Expose `sectors` sectors of `parent` starting at `start_lba` as a volume of
 * its own (one MBR partition).  The slice shares the parent's bus, inherits
 * its read-only flag and forwards every request with the offset applied.
 * Returns the new device index, or BLOCK_ENODEV when the table is full.
 */
int block_add_partition(int parent, uint32_t start_lba, uint32_t sectors,
                        const char *name);

/* True when the device is a partition slice. */
bool block_is_partition(int index);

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
