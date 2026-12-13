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
#define ATA_MODEL_LEN   41

static struct block_device ata_block;
static bool present;
static uint32_t total_sectors;
static char model[ATA_MODEL_LEN];
static int block_index = -1;

static void delay_400ns(void)
{
    for (int i = 0; i < 4; i++)
        (void)inb(ATA_CTRL_BASE);
}

static uint8_t status(void)
{
    return inb(ATA_IO_BASE + ATA_REG_STATUS);
}

/* Wait until the device is idle; with want_drq, also wait for data. */
static int poll_ready(bool want_drq)
{
    for (uint32_t i = 0; i < ATA_TIMEOUT; i++) {
        uint8_t st = status();

        if (st == 0xFF)
            return BLOCK_ENODEV;        /* floating bus: nothing there */
        if (st & ATA_STATUS_BSY)
            continue;
        if (st & (ATA_STATUS_ERR | ATA_STATUS_DF))
            return BLOCK_EIO;
        if (!want_drq || (st & ATA_STATUS_DRQ))
            return BLOCK_OK;
    }

    return BLOCK_ETIMEOUT;
}

static int identify(uint16_t *words)
{
    outb(ATA_IO_BASE + ATA_REG_DRIVE, 0xA0);      /* master */
    delay_400ns();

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
    if (inb(ATA_IO_BASE + ATA_REG_LBA1) != 0 || inb(ATA_IO_BASE + ATA_REG_LBA2) != 0)
        return BLOCK_ENOSYS;

    rc = poll_ready(true);
    if (rc != BLOCK_OK)
        return rc;

    insw(ATA_IO_BASE + ATA_REG_DATA, words, 256);
    return BLOCK_OK;
}

static int issue(uint32_t lba, uint32_t count, uint8_t command)
{
    if (count == 0 || count > ATA_MAX_SECTORS || lba > ATA_MAX_LBA28)
        return BLOCK_EINVAL;

    if (lba >= total_sectors || count > total_sectors - lba)
        return BLOCK_ERANGE;

    outb(ATA_CTRL_BASE, 0x02);              /* nIEN: polled, no IRQ */

    int rc = poll_ready(false);
    if (rc != BLOCK_OK)
        return rc;

    outb(ATA_IO_BASE + ATA_REG_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    delay_400ns();
    outb(ATA_IO_BASE + ATA_REG_FEATURES, 0);
    outb(ATA_IO_BASE + ATA_REG_SECCOUNT, (uint8_t)(count & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_IO_BASE + ATA_REG_COMMAND, command);

    return BLOCK_OK;
}

static int ata_read(struct block_device *dev, uint32_t lba, void *buffer,
                    uint32_t count)
{
    (void)dev;
    uint16_t *words = (uint16_t *)buffer;

    int rc = issue(lba, count, ATA_CMD_READ_PIO);
    if (rc != BLOCK_OK)
        return rc;

    for (uint32_t sector = 0; sector < count; sector++) {
        rc = poll_ready(true);
        if (rc != BLOCK_OK)
            return rc;

        insw(ATA_IO_BASE + ATA_REG_DATA, words, 256);
        words += 256;
        delay_400ns();
    }

    return BLOCK_OK;
}

static int ata_flush(struct block_device *dev)
{
    (void)dev;

    int rc = poll_ready(false);
    if (rc != BLOCK_OK)
        return rc;

    outb(ATA_IO_BASE + ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    delay_400ns();

    return poll_ready(false);
}

static int ata_write(struct block_device *dev, uint32_t lba, const void *buffer,
                     uint32_t count)
{
    (void)dev;
    const uint16_t *words = (const uint16_t *)buffer;

    int rc = issue(lba, count, ATA_CMD_WRITE_PIO);
    if (rc != BLOCK_OK)
        return rc;

    for (uint32_t sector = 0; sector < count; sector++) {
        rc = poll_ready(true);
        if (rc != BLOCK_OK)
            return rc;

        outsw(ATA_IO_BASE + ATA_REG_DATA, words, 256);
        words += 256;
        delay_400ns();
    }

    return ata_flush(dev);
}

static void copy_model(const uint16_t *words)
{
    /* IDENTIFY words 27..46 hold the model, byte swapped, space padded. */
    for (int i = 0; i < 20; i++) {
        uint16_t w = words[27 + i];
        model[i * 2] = (char)(w >> 8);
        model[i * 2 + 1] = (char)(w & 0xFF);
    }
    model[40] = '\0';

    for (int i = 39; i >= 0 && model[i] == ' '; i--)
        model[i] = '\0';
}

int ata_init(void)
{
    uint16_t words[256];

    present = false;
    block_index = -1;
    total_sectors = 0;
    model[0] = '\0';

    int rc = identify(words);
    if (rc != BLOCK_OK)
        return rc;

    if ((words[49] & 0x0200) == 0)
        return BLOCK_ENOSYS;                /* no LBA support */

    uint32_t sectors = (uint32_t)words[60] | ((uint32_t)words[61] << 16);
    if (sectors == 0)
        return BLOCK_EINVAL;

    copy_model(words);

    ata_block.name = "ata0";
    ata_block.sector_size = BLOCK_SECTOR_SIZE;
    ata_block.sector_count = sectors;
    ata_block.read = ata_read;
    ata_block.write = ata_write;
    ata_block.flush = ata_flush;
    ata_block.private_data = 0;
    ata_block.bus = BLOCK_BUS_ATA;
    ata_block.read_only = false;

    block_index = block_register(&ata_block);
    if (block_index < 0)
        return block_index;

    total_sectors = sectors;
    present = true;

    return block_index;
}

bool ata_present(void)
{
    return present;
}

int ata_block_index(void)
{
    return block_index;
}

uint32_t ata_sector_count(void)
{
    return total_sectors;
}

const char *ata_model(void)
{
    return model;
}
