/* Host tests for the generic block device layer (kernel/fs/block.c). */

#include <block.h>

#include <stdio.h>
#include <string.h>

#define SECTORS 16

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

static unsigned char storage[SECTORS * BLOCK_SECTOR_SIZE];
static int reads;
static int writes;
static int flushes;

static int ram_read(struct block_device *dev, uint32_t lba, void *buffer,
                    uint32_t count)
{
    (void)dev;
    memcpy(buffer, storage + (size_t)lba * BLOCK_SECTOR_SIZE,
           (size_t)count * BLOCK_SECTOR_SIZE);
    reads++;
    return BLOCK_OK;
}

static int ram_write(struct block_device *dev, uint32_t lba, const void *buffer,
                     uint32_t count)
{
    (void)dev;
    memcpy(storage + (size_t)lba * BLOCK_SECTOR_SIZE, buffer,
           (size_t)count * BLOCK_SECTOR_SIZE);
    writes++;
    return BLOCK_OK;
}

static int ram_flush(struct block_device *dev)
{
    (void)dev;
    flushes++;
    return BLOCK_OK;
}

int main(void)
{
    struct block_device dev = {
        .name = "ram0",
        .sector_size = BLOCK_SECTOR_SIZE,
        .sector_count = SECTORS,
        .read = ram_read,
        .write = ram_write,
        .flush = ram_flush,
    };

    int index = block_register(&dev);
    CHECK(index >= 0);
    CHECK(block_device_at(index) == &dev);
    CHECK(block_device_count() >= 1);
    CHECK(block_register(&dev) == index);

    unsigned char buffer[BLOCK_SECTOR_SIZE];
    unsigned char big[SECTORS * BLOCK_SECTOR_SIZE];

    memset(buffer, 0xAB, sizeof(buffer));
    CHECK(block_write(index, 3, buffer, 1) == BLOCK_OK);
    CHECK(writes == 1);
    CHECK(storage[3 * BLOCK_SECTOR_SIZE] == 0xAB);
    CHECK(storage[4 * BLOCK_SECTOR_SIZE - 1] == 0xAB);

    memset(buffer, 0, sizeof(buffer));
    CHECK(block_read(index, 3, buffer, 1) == BLOCK_OK);
    CHECK(reads == 1);
    CHECK(buffer[0] == 0xAB && buffer[BLOCK_SECTOR_SIZE - 1] == 0xAB);

    memset(big, 0x5A, sizeof(big));
    CHECK(block_write(index, 0, big, SECTORS) == BLOCK_OK);
    CHECK(storage[0] == 0x5A);
    CHECK(storage[SECTORS * BLOCK_SECTOR_SIZE - 1] == 0x5A);

    memset(big, 0, sizeof(big));
    CHECK(block_read(index, 0, big, SECTORS) == BLOCK_OK);
    CHECK(big[0] == 0x5A && big[sizeof(big) - 1] == 0x5A);

    /* Range checks: last sector, one past the end, straddling the end. */
    CHECK(block_read(index, SECTORS - 1, buffer, 1) == BLOCK_OK);
    CHECK(block_read(index, SECTORS, buffer, 1) == BLOCK_ERANGE);
    CHECK(block_read(index, SECTORS - 1, buffer, 2) == BLOCK_ERANGE);
    CHECK(block_read(index, 0xFFFFFFFFu, buffer, 1) == BLOCK_ERANGE);
    CHECK(block_read(index, 1, buffer, 0xFFFFFFFFu) == BLOCK_ERANGE);
    CHECK(block_write(index, SECTORS, buffer, 1) == BLOCK_ERANGE);

    /* Argument checks. */
    CHECK(block_read(index, 0, NULL, 1) == BLOCK_EINVAL);
    CHECK(block_read(index, 0, buffer, 0) == BLOCK_EINVAL);
    CHECK(block_write(index, 0, NULL, 1) == BLOCK_EINVAL);
    CHECK(block_write(index, 0, buffer, 0) == BLOCK_EINVAL);

    /* Unknown devices. */
    CHECK(block_read(99, 0, buffer, 1) == BLOCK_ENODEV);
    CHECK(block_read(-1, 0, buffer, 1) == BLOCK_ENODEV);
    CHECK(block_write(99, 0, buffer, 1) == BLOCK_ENODEV);
    CHECK(block_flush(99) == BLOCK_ENODEV);
    CHECK(block_device_at(99) == NULL);
    CHECK(block_device_at(-1) == NULL);

    /* Flush forwarding, and devices without a flush hook. */
    CHECK(block_flush(index) == BLOCK_OK);
    CHECK(flushes == 1);

    struct block_device no_flush = dev;
    no_flush.name = "ram1";
    no_flush.flush = NULL;
    int second = block_register(&no_flush);
    CHECK(second >= 0);
    CHECK(second != index);
    CHECK(block_flush(second) == BLOCK_OK);

    /* Registry validation. */
    struct block_device empty;
    memset(&empty, 0, sizeof(empty));
    CHECK(block_register(&empty) == BLOCK_EINVAL);
    CHECK(block_register(NULL) == BLOCK_EINVAL);

    struct block_device no_write = dev;
    no_write.write = NULL;
    CHECK(block_register(&no_write) == BLOCK_EINVAL);

    CHECK(strcmp(block_status_string(BLOCK_OK), "ok") == 0);
    CHECK(strcmp(block_status_string(BLOCK_ERANGE), "sector out of range") == 0);
    CHECK(strcmp(block_status_string(BLOCK_ETIMEOUT), "device timeout") == 0);
    CHECK(strcmp(block_status_string(-99), "unknown error") == 0);

    /* Partition slices: offset forwarding, bounds, read-only inheritance. */
    struct block_device parent = dev;
    parent.name = "parent0";
    int pindex = block_register(&parent);
    CHECK(pindex >= 0);

    int slice = block_add_partition(pindex, 4, 8, "parent0p1");
    CHECK(slice >= 0);
    CHECK(block_is_partition(slice));
    CHECK(!block_is_partition(pindex));
    CHECK(block_device_at(slice)->start_lba == 4);
    CHECK(block_device_at(slice)->sector_count == 8);

    /* Discovery can run again; the same partition must reuse its slice so a
     * mounted file system keeps the same block_device. */
    int slice_again = block_add_partition(pindex, 4, 8, "parent0p1b");
    CHECK(slice_again == slice);
    CHECK(strcmp(block_device_at(slice)->name, "parent0p1b") == 0);
    CHECK(block_add_partition(slice, 0, 1, "nested") == BLOCK_ENODEV);

    int flushes_before = flushes;
    CHECK(block_flush(slice) == BLOCK_OK);
    CHECK(flushes == flushes_before + 1);

    memset(buffer, 0x77, sizeof(buffer));
    CHECK(block_write(slice, 1, buffer, 1) == BLOCK_OK);
    CHECK(storage[(4 + 1) * BLOCK_SECTOR_SIZE] == 0x77);
    CHECK(storage[1 * BLOCK_SECTOR_SIZE] == 0x5A);

    memset(buffer, 0, sizeof(buffer));
    CHECK(block_read(slice, 1, buffer, 1) == BLOCK_OK);
    CHECK(buffer[0] == 0x77);

    /* The slice range is its own, not the parent's. */
    CHECK(block_read(slice, 8, buffer, 1) == BLOCK_ERANGE);
    CHECK(block_write(slice, 7, buffer, 2) == BLOCK_ERANGE);
    CHECK(block_read(slice, 7, buffer, 1) == BLOCK_OK);

    /* Slices must fit inside the parent. */
    CHECK(block_add_partition(pindex, SECTORS, 1, "bad0") == BLOCK_ERANGE);
    CHECK(block_add_partition(pindex, 0, SECTORS + 1, "bad1") == BLOCK_ERANGE);
    CHECK(block_add_partition(pindex, 0, 0, "bad2") == BLOCK_ENODEV);
    CHECK(block_add_partition(99, 0, 1, "bad3") == BLOCK_ENODEV);

    /* A read-only device refuses writes but still reads. */
    struct block_device frozen = dev;
    frozen.name = "frozen0";
    frozen.read_only = true;
    int findex = block_register(&frozen);
    CHECK(findex >= 0);
    CHECK(block_write(findex, 0, buffer, 1) == BLOCK_EPERM);
    CHECK(block_read(findex, 0, buffer, 1) == BLOCK_OK);
    CHECK(strcmp(block_status_string(BLOCK_EPERM), "volume is read-only") == 0);

    /* ... and a slice of a read-only device inherits the restriction. */
    int frozen_slice = block_add_partition(findex, 2, 4, "frozen0p1");
    CHECK(frozen_slice >= 0);
    CHECK(block_device_at(frozen_slice)->read_only == true);
    CHECK(block_write(frozen_slice, 0, buffer, 1) == BLOCK_EPERM);

    /* Freezing the parent later still protects slices created before it. */
    int late_slice = block_add_partition(pindex, 0, 2, "parent0p2");
    CHECK(late_slice >= 0);
    CHECK(block_device_at(late_slice)->read_only == false);
    parent.read_only = true;
    CHECK(block_write(late_slice, 0, buffer, 1) == BLOCK_EPERM);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
