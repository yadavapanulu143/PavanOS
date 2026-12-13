#ifndef PAVANOS_ATA_H
#define PAVANOS_ATA_H

#include <stdbool.h>
#include <stdint.h>

/*
 * ATA PIO driver for the primary master IDE disk (QEMU's -drive if=ide,index=0).
 *
 * Polled, not interrupt driven: interrupts stay masked on the IDE controller
 * (nIEN) and every wait is bounded by a loop counter so a missing or wedged
 * device returns BLOCK_ETIMEOUT instead of hanging the kernel.
 */

/* Probe the disk and register it as a block device. Returns the block device
 * index, or a negative BLOCK_* status when no usable disk is present. */
int ata_init(void);

bool ata_present(void);
int ata_block_index(void);
uint32_t ata_sector_count(void);
const char *ata_model(void);

#endif
