#ifndef PAVANOS_ATA_H
#define PAVANOS_ATA_H

#include <stdbool.h>
#include <stdint.h>

/*
 * ATA PIO driver for the legacy primary IDE channel (master and slave).
 *
 * Polled, not interrupt driven: interrupts stay masked on the IDE controller
 * (nIEN) and every wait is bounded by a loop counter so a missing or wedged
 * device returns BLOCK_ETIMEOUT instead of hanging the kernel.  Only LBA28
 * requests are issued; a drive larger than the LBA28 limit is used up to that
 * limit rather than switching command sets during a write.
 */

#define ATA_MAX_DRIVES 2
#define ATA_MODEL_LEN 41
#define ATA_SERIAL_LEN 21
#define ATA_FIRMWARE_LEN 9

struct ata_info {
    bool present;
    uint8_t drive;
    char model[ATA_MODEL_LEN];
    char serial[ATA_SERIAL_LEN];
    char firmware[ATA_FIRMWARE_LEN];
    uint32_t sector_count;
    bool lba;
    bool lba48;
    bool dma;
    int block_index;
    uint8_t last_status;
    uint8_t last_error;
};

/* Probe both drives and register every usable one as a block device. Returns
 * the first block index, or a negative BLOCK_* status when no drive is present. */
int ata_init(void);

bool ata_present(void);
int ata_count(void);
const struct ata_info *ata_info_at(int index);
int ata_block_index(void);
uint32_t ata_sector_count(void);
const char *ata_model(void);

#endif
