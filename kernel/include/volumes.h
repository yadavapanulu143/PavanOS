#ifndef PAVANOS_VOLUMES_H
#define PAVANOS_VOLUMES_H

#include <block.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Volume discovery and the Live USB safety policy.
 *
 * A "volume" is something that can hold a PavanFS file system: a whole block
 * device (the layout the early milestones used) or one MBR partition of it.
 * The Live USB image puts the file system in its own partition, so the kernel
 * has to find it at boot.
 *
 * Discovery never writes: it reads sector 0 of every block device, follows a
 * DOS partition table when the signature is present, and looks for the PavanFS
 * superblock magic.  A volume that does not carry the magic is reported as
 * unformatted and is never touched.
 *
 * Live mode is decided by provenance, not by index.  When the machine has any
 * USB mass storage device, PavanOS is running from the stick, so every
 * internal ATA device is marked read-only and is never auto-mounted.  When
 * there is no USB storage the kernel behaves exactly as it did before: the
 * ATA disk is the primary volume and stays writable.
 */

#define VOLUME_MAX 10
#define VOLUME_NAME_MAX 16

enum volume_kind {
    VOLUME_KIND_WHOLE = 0,
    VOLUME_KIND_PARTITION = 1,
};

struct volume_info {
    char name[VOLUME_NAME_MAX];
    int block;        /* block device index */
    int parent_block; /* -1 for a whole device */
    uint8_t bus;      /* enum block_bus */
    uint8_t kind;     /* enum volume_kind */
    uint32_t start_lba;
    uint32_t sectors;
    bool read_only;
    bool formatted; /* the PavanFS superblock is present */
    bool current;   /* drive C: is mounted here */
};

/* Probe every block device and build the volume table. */
int volumes_probe(void);

/* Re-read the PavanFS superblock of every volume (after FORMAT or MOUNT). */
void volumes_refresh(void);

int volumes_count(void);
const struct volume_info *volumes_at(int index);

/* Live mode: at least one USB mass storage device is present. */
bool volumes_live_mode(void);

/* Index of the volume backing drive C:, or -1. */
int volumes_current(void);

/*
 * Make `index` the volume drive C: refers to, without mounting anything.
 * Refuses read-only volumes (internal disks in live mode).
 */
int volumes_select(int index);

/*
 * Select `index` and mount its PavanFS.  Refuses read-only volumes.  A volume
 * without a PavanFS superblock is still selected as C: and reported as
 * VOLUMES_EFORMAT, so FORMAT C: can prepare it.
 */
int volumes_mount(int index);

/* Release the mounted file system without changing the selected volume.
 * The volume stays C: so FORMAT C: can still prepare it. */
int volumes_unmount(void);

/* True when the selected volume currently has a mounted PavanFS. */
bool volumes_mounted(void);

/* First volume that may become C: at boot, or -1. */
int volumes_default_volume(void);

const char *volumes_status_string(int status);

enum {
    VOLUMES_OK = 0,
    VOLUMES_ENODEV = -1,
    VOLUMES_EFULL = -2,
    VOLUMES_EFORMAT = -3,   /* no PavanFS superblock */
    VOLUMES_EPERM = -4,     /* read-only volume */
    VOLUMES_EIO = -5,       /* device or metadata I/O failure */
};

#endif
