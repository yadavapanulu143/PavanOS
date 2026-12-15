#include <ata.h>

#include <block.h>
#include <io.h>
#include <stddef.h>

#define ATA_IO_BASE    0x1F0
#define ATA_CTRL_BASE  0x3F6

#define ATA_REG_DATA     0
#define ATA_REG_FEATURES 1
#define ATA_REG_ERROR    1
#define ATA_REG_SECCOUNT 2
#define ATA_REG_LBA0     3
#define ATA_REG_LBA1     4
#define ATA_REG_LBA2     5
#define ATA_REG_DRIVE    6
#define ATA_REG_STATUS   7
#define ATA_REG_COMMAND  7

#define ATA_STATUS_ERR 0x01
#define ATA_STATUS_DRQ 0x08
#define ATA_STATUS_DF  0x20
#define ATA_STATUS_BSY 0x80

#define ATA_CMD_READ_PIO    0x20
#define ATA_CMD_WRITE_PIO   0x30
#define ATA_CMD_CACHE_FLUSH 0xE7
#define ATA_CMD_IDENTIFY    0xEC

#define ATA_MAX_LBA28   0x0FFFFFFFu
#define ATA_MAX_SECTORS 256u
#define ATA_TIMEOUT     2000000u

struct ata_drive {
    struct block_device block;
    struct ata_info info;
};

static struct ata_drive drives[ATA_MAX_DRIVES];
static int drive_count;
static int first_block_index = -1;
static uint8_t current_status;
static uint8_t current_error;

static void delay_400ns(void)
{
    for (int i = 0; i < 4; i++)
        (void)inb(ATA_CTRL_BASE);
}

static uint8_t status(void)
{
    return inb(ATA_IO_BASE + ATA_REG_STATUS);
}

static uint8_t error_register(void)
{
    return inb(ATA_IO_BASE + ATA_REG_ERROR);
}

/* Wait until the device is idle; with want_drq, also wait for data. */
static int poll_ready(bool want_drq)
{
    for (uint32_t i = 0; i < ATA_TIMEOUT; i++) {
        uint8_t st = status();

        current_status = st;

        if (st == 0xFF)
            return BLOCK_ENODEV;        /* floating bus: nothing there */
        if (st & ATA_STATUS_BSY)
            continue;
        if (st & (ATA_STATUS_ERR | ATA_STATUS_DF)) {
            current_error = error_register();
            return BLOCK_EIO;
        }
        if (!want_drq || (st & ATA_STATUS_DRQ))
            return BLOCK_OK;
    }

    return BLOCK_ETIMEOUT;
}

static void select_drive(uint8_t drive)
{
    outb(ATA_IO_BASE + ATA_REG_DRIVE,
         (uint8_t)((drive == 0 ? 0xA0 : 0xB0)));
    delay_400ns();
}

static int identify(uint8_t drive, uint16_t *words)
{
    select_drive(drive);

    outb(ATA_IO_BASE + ATA_REG_SECCOUNT, 0);
    outb(ATA_IO_BASE + ATA_REG_LBA0, 0);
    outb(ATA_IO_BASE + ATA_REG_LBA1, 0);
    outb(ATA_IO_BASE + ATA_REG_LBA2, 0);
    outb(ATA_IO_BASE + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    delay_400ns();

    if (status() == 0)
        return BLOCK_ENODEV;

    int rc = poll_ready(false);
    if (rc != BLOCK_OK)
        return rc;

    /* ATAPI and SATA bridges report a signature here; not handled yet. */
    if (inb(ATA_IO_BASE + ATA_REG_LBA1) != 0 ||
        inb(ATA_IO_BASE + ATA_REG_LBA2) != 0)
        return BLOCK_ENOSYS;

    rc = poll_ready(true);
    if (rc != BLOCK_OK)
        return rc;

    insw(ATA_IO_BASE + ATA_REG_DATA, words, 256);
    return BLOCK_OK;
}

static int issue(struct ata_drive *state, uint32_t lba, uint32_t count,
                 uint8_t command)
{
    if (state == NULL || count == 0 || count > ATA_MAX_SECTORS ||
        lba > ATA_MAX_LBA28)
        return BLOCK_EINVAL;

    uint8_t drive = state->info.drive;
    uint32_t total = state->info.sector_count;

    if (lba >= total || count > total - lba)
        return BLOCK_ERANGE;

    outb(ATA_CTRL_BASE, 0x02);              /* nIEN: polled, no IRQ */

    int rc = poll_ready(false);
    if (rc != BLOCK_OK)
        return rc;

    outb(ATA_IO_BASE + ATA_REG_DRIVE,
         (uint8_t)((drive == 0 ? 0xE0 : 0xF0) | ((lba >> 24) & 0x0F)));
    delay_400ns();
    outb(ATA_IO_BASE + ATA_REG_FEATURES, 0);
    outb(ATA_IO_BASE + ATA_REG_SECCOUNT, (uint8_t)(count & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_COMMAND, command);

    return BLOCK_OK;
}

static struct ata_drive *drive_for(struct block_device *dev)
{
    struct ata_drive *state = dev->private_data;

    if (state == NULL || state < &drives[0] || state >= &drives[ATA_MAX_DRIVES])
        return NULL;

    return state;
}

static void record_error(struct ata_drive *state, int rc)
{
    if (state == NULL)
        return;

    state->info.last_status = current_status;
    state->info.last_error = current_error;

    if (rc == BLOCK_ETIMEOUT)
        state->info.last_status |= 0x80u;
}

static int ata_read(struct block_device *dev, uint32_t lba, void *buffer,
                    uint32_t count)
{
    struct ata_drive *state = drive_for(dev);

    if (state == NULL)
        return BLOCK_EINVAL;

    uint16_t *words = (uint16_t *)buffer;
    int rc = issue(state, lba, count, ATA_CMD_READ_PIO);

    if (rc != BLOCK_OK) {
        record_error(state, rc);
        return rc;
    }

    for (uint32_t sector = 0; sector < count; sector++) {
        rc = poll_ready(true);
        if (rc != BLOCK_OK) {
            record_error(state, rc);
            return rc;
        }

        insw(ATA_IO_BASE + ATA_REG_DATA, words, 256);
        words += 256;
        delay_400ns();
    }

    return BLOCK_OK;
}

static int ata_flush(struct block_device *dev)
{
    struct ata_drive *state = drive_for(dev);

    if (state == NULL)
        return BLOCK_EINVAL;

    select_drive(state->info.drive);

    int rc = poll_ready(false);
    if (rc != BLOCK_OK) {
        record_error(state, rc);
        return rc;
    }

    outb(ATA_IO_BASE + ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    delay_400ns();

    rc = poll_ready(false);
    if (rc != BLOCK_OK)
        record_error(state, rc);

    return rc;
}

static int ata_write(struct block_device *dev, uint32_t lba, const void *buffer,
                     uint32_t count)
{
    struct ata_drive *state = drive_for(dev);

    if (state == NULL)
        return BLOCK_EINVAL;

    const uint16_t *words = (const uint16_t *)buffer;
    int rc = issue(state, lba, count, ATA_CMD_WRITE_PIO);

    if (rc != BLOCK_OK) {
        record_error(state, rc);
        return rc;
    }

    for (uint32_t sector = 0; sector < count; sector++) {
        rc = poll_ready(true);
        if (rc != BLOCK_OK) {
            record_error(state, rc);
            return rc;
        }

        outsw(ATA_IO_BASE + ATA_REG_DATA, words, 256);
        words += 256;
        delay_400ns();
    }

    return ata_flush(dev);
}

static void copy_identify_string(char *target, size_t size, const uint16_t *words,
                                 uint32_t first, uint32_t count)
{
    size_t used = 0;

    for (uint32_t i = 0; i < count && used + 2 < size; i++) {
        uint16_t word = words[first + i];

        target[used++] = (char)(word >> 8);
        target[used++] = (char)(word & 0xFF);
    }

    target[used] = '\0';

    while (used > 0 && target[used - 1] == ' ')
        target[--used] = '\0';
}

static int add_drive(uint8_t drive, const uint16_t *words)
{
    struct ata_drive *state = &drives[drive_count];

    state->info.present = true;
    state->info.drive = drive;
    state->info.lba = (words[49] & 0x0200) != 0;
    state->info.lba48 = (words[83] & 0x0400) != 0;
    state->info.dma = (words[49] & 0x0100) != 0;
    state->info.sector_count =
        (uint32_t)words[60] | ((uint32_t)words[61] << 16);
    state->info.last_status = 0;
    state->info.last_error = 0;

    copy_identify_string(state->info.serial, sizeof(state->info.serial), words,
                         10, 10);
    copy_identify_string(state->info.firmware, sizeof(state->info.firmware),
                         words, 23, 4);
    copy_identify_string(state->info.model, sizeof(state->info.model), words,
                         27, 20);

    if (state->info.sector_count == 0)
        return BLOCK_EINVAL;

    state->block.name = drive == 0 ? "ata0" : "ata1";
    state->block.sector_size = BLOCK_SECTOR_SIZE;
    state->block.sector_count = state->info.sector_count;
    state->block.read = ata_read;
    state->block.write = ata_write;
    state->block.flush = ata_flush;
    state->block.private_data = state;
    state->block.bus = BLOCK_BUS_ATA;
    state->block.read_only = false;

    int index = block_register(&state->block);

    if (index < 0)
        return index;

    state->info.block_index = index;
    drive_count++;

    if (first_block_index < 0)
        first_block_index = index;

    return BLOCK_OK;
}

int ata_init(void)
{
    uint16_t words[256];

    drive_count = 0;
    first_block_index = -1;
    current_status = 0;
    current_error = 0;

    int first_error = BLOCK_ENODEV;

    for (uint8_t drive = 0; drive < ATA_MAX_DRIVES; drive++) {
        int rc = identify(drive, words);

        if (rc != BLOCK_OK) {
            if (drive == 0 && rc != BLOCK_ENODEV)
                first_error = rc;
            continue;
        }

        rc = add_drive(drive, words);

        if (rc != BLOCK_OK && first_error == BLOCK_ENODEV)
            first_error = rc;
    }

    return drive_count > 0 ? first_block_index : first_error;
}

bool ata_present(void)
{
    return drive_count > 0;
}

int ata_count(void)
{
    return drive_count;
}

const struct ata_info *ata_info_at(int index)
{
    if (index < 0 || index >= drive_count)
        return NULL;

    return &drives[index].info;
}

int ata_block_index(void)
{
    return first_block_index;
}

uint32_t ata_sector_count(void)
{
    return drive_count > 0 ? drives[0].info.sector_count : 0;
}

const char *ata_model(void)
{
    return drive_count > 0 ? drives[0].info.model : "";
}
