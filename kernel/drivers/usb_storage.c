/*
 * USB mass storage over Bulk-Only Transport.
 *
 * Every command is a CBW on the bulk OUT endpoint, an optional data stage and
 * a CSW on the bulk IN endpoint. A stalled endpoint is reset and the command
 * is retried a bounded number of times; the sense data from the failed command
 * is reported through the driver statistics.
 */

#include <block.h>
#include <console.h>
#include <kstring.h>
#include <usb_core.h>
#include <usb_msc.h>
#include <usb_storage.h>
#include <xhci.h>

#define BOT_MAX_RETRIES 3
#define BOT_SECTORS_PER_COMMAND 32

struct usb_storage {
    struct usb_storage_info info;
    struct usb_device *device;
    struct block_device block;
    uint32_t tag;
    uint8_t ep_in_address;
    uint8_t ep_out_address;
};

static struct usb_storage storages[USB_STORAGE_MAX];

static void set_error(struct usb_storage *storage, const char *text)
{
    uint32_t i = 0;

    while (i + 1 < sizeof(storage->info.last_error) && text[i] != '\0') {
        storage->info.last_error[i] = text[i];
        i++;
    }

    storage->info.last_error[i] = '\0';
}

/* Clear a halted bulk endpoint so the next command can start clean. */
static void recover_endpoint(struct usb_storage *storage, uint8_t endpoint_address)
{
    uint8_t dci = 0;

    if (endpoint_address == storage->ep_in_address)
        dci = storage->device->ep_in_id;
    else if (endpoint_address == storage->ep_out_address)
        dci = storage->device->ep_out_id;

    if (dci != 0)
        xhci_endpoint_reset(storage->device->slot, dci);

    /* Clear Feature(ENDPOINT_HALT) on the endpoint. */
    usb_control(storage->device,
                USB_REQ_DIR_OUT | USB_REQ_TYPE_STANDARD | USB_REQ_RECIP_ENDPOINT,
                USB_REQ_CLEAR_FEATURE, 0, endpoint_address, 0, 0, 0);
}

static int bot_transfer(struct usb_storage *storage, const uint8_t *cdb,
                        uint8_t cdb_length, void *data, uint32_t length,
                        bool data_in, uint32_t *moved)
{
    struct usb_device *device = storage->device;
    struct usb_msc_cbw cbw;
    struct usb_msc_csw csw;
    uint32_t tag = ++storage->tag;
    uint32_t transferred = 0;

    if (moved != 0)
        *moved = 0;

    usb_msc_build_cbw(&cbw, tag, length, data_in, cdb, cdb_length);

    int rc = usb_bulk_out(device, &cbw, sizeof(cbw), &transferred);

    if (rc != USB_OK || transferred != sizeof(cbw)) {
        recover_endpoint(storage, storage->ep_out_address);
        return rc != USB_OK ? rc : USB_EIO;
    }

    if (length > 0) {
        if (data_in)
            rc = usb_bulk_in(device, data, length, &transferred);
        else
            rc = usb_bulk_out(device, data, length, &transferred);

        if (moved != 0)
            *moved = transferred;

        if (rc != USB_OK || transferred != length) {
            recover_endpoint(storage,
                             data_in ? storage->ep_in_address
                                     : storage->ep_out_address);
            return rc != USB_OK ? rc : USB_EIO;
        }
    }

    rc = usb_bulk_in(device, &csw, sizeof(csw), &transferred);

    if (rc != USB_OK || transferred != sizeof(csw)) {
        recover_endpoint(storage, storage->ep_in_address);
        return rc != USB_OK ? rc : USB_EIO;
    }

    uint32_t residue = 0;
    uint8_t status = usb_msc_check_csw(&csw, tag, length, &residue);

    if (status == 0xFF) {
        set_error(storage, "bad CSW");
        return USB_EIO;
    }

    if (status == USB_MSC_STATUS_PHASE_ERROR) {
        set_error(storage, "phase error");
        recover_endpoint(storage, storage->ep_in_address);
        recover_endpoint(storage, storage->ep_out_address);
        return USB_EIO;
    }

    if (status == USB_MSC_STATUS_FAILED) {
        set_error(storage, "command failed");
        return USB_EIO;
    }

    if (residue != 0) {
        set_error(storage, "short transfer");
        return USB_EIO;
    }

    return USB_OK;
}

static int bot_request_sense(struct usb_storage *storage,
                             struct usb_msc_sense *sense)
{
    uint8_t cdb[6];
    uint8_t data[18];
    uint32_t moved = 0;

    memset(sense, 0, sizeof(*sense));
    usb_msc_cdb_request_sense(cdb, sizeof(data));

    int rc = bot_transfer(storage, cdb, sizeof(cdb), data, sizeof(data), true,
                          &moved);

    if (rc != USB_OK)
        return rc;

    usb_msc_parse_sense(data, moved, sense);

    if (sense->sense_key != SCSI_SENSE_NO_SENSE)
        set_error(storage, usb_msc_sense_string(sense->sense_key));

    return USB_OK;
}

static int bot_command(struct usb_storage *storage, const uint8_t *cdb,
                       uint8_t cdb_length, void *data, uint32_t length,
                       bool data_in, bool retry_safe, uint32_t *moved)
{
    int rc = bot_transfer(storage, cdb, cdb_length, data, length, data_in, moved);

    if (rc == USB_OK)
        return USB_OK;

    storage->info.errors++;

    /* Retry only operations whose completion is unambiguous.  A failed write
     * is never replayed automatically: the device may already have committed
     * part of the data. */
    if (!retry_safe)
        return rc;

    for (uint32_t attempt = 1; attempt < BOT_MAX_RETRIES; attempt++) {
        struct usb_msc_sense sense = { 0 };

        if (bot_request_sense(storage, &sense) != USB_OK)
            break;

        if (sense.sense_key != SCSI_SENSE_UNIT_ATTENTION &&
            sense.sense_key != SCSI_SENSE_ABORTED_COMMAND &&
            sense.sense_key != SCSI_SENSE_NO_SENSE)
            break;

        storage->info.retries++;
        rc = bot_transfer(storage, cdb, cdb_length, data, length, data_in,
                          moved);

        if (rc == USB_OK)
            return USB_OK;
    }

    return rc;
}

static int storage_read(struct block_device *dev, uint32_t lba, void *buffer,
                        uint32_t count)
{
    struct usb_storage *storage = dev->private_data;

    if (storage == 0 || !storage->info.present)
        return BLOCK_ENODEV;

    uint8_t *target = (uint8_t *)buffer;

    while (count > 0) {
        uint16_t blocks = count > BOT_SECTORS_PER_COMMAND
                              ? BOT_SECTORS_PER_COMMAND
                              : (uint16_t)count;
        uint8_t cdb[10];
        uint32_t moved = 0;

        usb_msc_cdb_read10(cdb, lba, blocks);

        int rc = bot_command(storage, cdb, sizeof(cdb), target,
                             (uint32_t)blocks * BLOCK_SECTOR_SIZE, true, true,
                             &moved);

        if (rc != USB_OK) {
            set_error(storage, "read failed");
            return BLOCK_EIO;
        }

        storage->info.reads++;
        lba += blocks;
        count -= blocks;
        target += (uint32_t)blocks * BLOCK_SECTOR_SIZE;
    }

    return BLOCK_OK;
}

static int storage_write(struct block_device *dev, uint32_t lba,
                         const void *buffer, uint32_t count)
{
    struct usb_storage *storage = dev->private_data;

    if (storage == 0 || !storage->info.present)
        return BLOCK_ENODEV;

    const uint8_t *source = (const uint8_t *)buffer;

    while (count > 0) {
        uint16_t blocks = count > BOT_SECTORS_PER_COMMAND
                              ? BOT_SECTORS_PER_COMMAND
                              : (uint16_t)count;
        uint8_t cdb[10];
        uint32_t moved = 0;

        usb_msc_cdb_write10(cdb, lba, blocks);

        int rc = bot_command(storage, cdb, sizeof(cdb), (void *)source,
                             (uint32_t)blocks * BLOCK_SECTOR_SIZE, false, false,
                             &moved);

        if (rc != USB_OK) {
            set_error(storage, "write failed");
            return BLOCK_EIO;
        }

        storage->info.writes++;
        lba += blocks;
        count -= blocks;
        source += (uint32_t)blocks * BLOCK_SECTOR_SIZE;
    }

    return BLOCK_OK;
}

static int storage_flush(struct block_device *dev)
{
    struct usb_storage *storage = dev->private_data;

    if (storage == 0 || !storage->info.present)
        return BLOCK_ENODEV;

    uint8_t cdb[10];
    uint32_t moved = 0;

    usb_msc_cdb_synchronize_cache10(cdb, 0, 0);

    int rc = bot_command(storage, cdb, sizeof(cdb), 0, 0, false, true, &moved);

    return rc == USB_OK ? BLOCK_OK : BLOCK_EIO;
}

static int storage_start(struct usb_storage *storage, struct usb_device *device)
{
    memset(storage, 0, sizeof(*storage));

    storage->device = device;
    storage->info.slot = device->slot;
    storage->info.port = device->port;
    storage->info.speed = device->speed;

    /* Remember the bulk endpoint addresses for CLEAR_FEATURE. */
    const struct usb_interface_info *interface = 0;

    for (uint32_t i = 0; i < device->config.interface_count; i++) {
        if (device->config.interfaces[i].alternate == 0) {
            interface = &device->config.interfaces[i];
            break;
        }
    }

    if (interface == 0)
        return USB_EIO;

    struct usb_endpoint_info bulk_in;
    struct usb_endpoint_info bulk_out;

    if (!usb_find_bulk_pair(interface, &bulk_in, &bulk_out))
        return USB_EIO;

    storage->ep_in_address = bulk_in.address;
    storage->ep_out_address = bulk_out.address;

    /* TEST UNIT READY, with a few retries: a stick that just powered up can
     * answer "not ready" for a moment. */
    uint8_t cdb[10];
    int rc = USB_EIO;

    for (uint32_t attempt = 0; attempt < 5; attempt++) {
        usb_msc_cdb_test_unit_ready(cdb);

        uint32_t moved = 0;

        rc = bot_transfer(storage, cdb, 6, 0, 0, false, &moved);

        if (rc == USB_OK)
            break;
    }

    if (rc != USB_OK) {
        set_error(storage, "device not ready");
        return rc;
    }

    uint8_t inquiry[36];
    uint32_t moved = 0;

    usb_msc_cdb_inquiry(cdb, sizeof(inquiry));

    if (bot_transfer(storage, cdb, 6, inquiry, sizeof(inquiry), true, &moved) !=
        USB_OK)
        return USB_EIO;

    usb_msc_parse_inquiry(inquiry, moved, storage->info.vendor,
                          sizeof(storage->info.vendor), storage->info.product,
                          sizeof(storage->info.product));

    /*
     * READ CAPACITY can answer from a data stage the firmware left behind
     * (OVMF probes the stick before handing over), so the answer is only
     * trusted once two consecutive requests agree.
     */
    uint32_t capacity_last_lba = 0;
    uint32_t capacity_block_size = 0;
    bool have_capacity = false;
    int capacity_rc = USB_EIO;

    for (uint32_t attempt = 0; attempt < 3; attempt++) {
        uint8_t capacity[8];
        uint32_t capacity_moved = 0;
        uint32_t last_lba = 0;
        uint32_t block_size = 0;

        usb_msc_cdb_read_capacity10(cdb);

        capacity_rc = bot_transfer(storage, cdb, 10, capacity,
                                   sizeof(capacity), true, &capacity_moved);

        if (capacity_rc != USB_OK)
            continue;

        usb_msc_parse_capacity(capacity, capacity_moved, &last_lba,
                               &block_size);

        if (have_capacity && last_lba == capacity_last_lba &&
            block_size == capacity_block_size)
            break;

        capacity_last_lba = last_lba;
        capacity_block_size = block_size;
        have_capacity = true;
    }

    if (capacity_rc != USB_OK || !have_capacity)
        return USB_EIO;

    uint32_t last_lba = capacity_last_lba;
    uint32_t block_size = capacity_block_size;

    if (block_size == 0)
        block_size = BLOCK_SECTOR_SIZE;

    if (block_size != BLOCK_SECTOR_SIZE || last_lba == 0xFFFFFFFFu) {
        set_error(storage, "unsupported sector size or capacity");
        return USB_ENOSYS;
    }

    storage->info.sector_size = block_size;
    storage->info.sector_count = last_lba + 1;

    storage->block.name = "usb0";
    storage->block.sector_size = block_size;
    storage->block.sector_count = last_lba + 1;
    storage->block.read = storage_read;
    storage->block.write = storage_write;
    storage->block.flush = storage_flush;
    storage->block.private_data = storage;
    storage->block.bus = BLOCK_BUS_USB;
    storage->block.read_only = false;

    int index = block_register(&storage->block);

    if (index < 0) {
        set_error(storage, "block layer full");
        return USB_ENOSPC;
    }

    storage->info.block_index = index;
    storage->info.present = true;
    storage->info.ready = true;

    return USB_OK;
}

static bool storage_known(uint32_t slot)
{
    for (int i = 0; i < USB_STORAGE_MAX; i++) {
        if (storages[i].info.present && storages[i].info.slot == slot)
            return true;
    }

    return false;
}

int usb_storage_init(void)
{
    int count = usb_device_count();
    int started = 0;

    for (int i = 0; i < count; i++) {
        struct usb_device *device = usb_device_at(i);

        if (device == 0 || !device->mass_storage)
            continue;

        if (storage_known(device->slot))
            continue;

        int free_slot = -1;

        for (int j = 0; j < USB_STORAGE_MAX; j++) {
            if (!storages[j].info.present) {
                free_slot = j;
                break;
            }
        }

        if (free_slot < 0)
            break;

        if (storage_start(&storages[free_slot], device) == USB_OK)
            started++;
    }

    return started;
}

int usb_storage_count(void)
{
    int count = 0;

    for (int i = 0; i < USB_STORAGE_MAX; i++) {
        if (storages[i].info.present)
            count++;
    }

    return count;
}

const struct usb_storage_info *usb_storage_at(int index)
{
    int seen = 0;

    for (int i = 0; i < USB_STORAGE_MAX; i++) {
        if (!storages[i].info.present)
            continue;

        if (seen == index)
            return &storages[i].info;

        seen++;
    }

    return 0;
}

struct block_device *usb_storage_block(int index)
{
    int seen = 0;

    for (int i = 0; i < USB_STORAGE_MAX; i++) {
        if (!storages[i].info.present)
            continue;

        if (seen == index)
            return &storages[i].block;

        seen++;
    }

    return 0;
}

void usb_storage_poll(void)
{
    /* A drive that disappears keeps its block device but every request now
     * fails with BLOCK_ENODEV, so the file system cannot read stale data. */
    for (int i = 0; i < USB_STORAGE_MAX; i++) {
        struct usb_storage *storage = &storages[i];

        if (!storage->info.present)
            continue;

        if (usb_device_by_slot(storage->info.slot) == 0)
            storage->info.present = false;
    }
}

const char *usb_storage_status_string(int status)
{
    return usb_status_string(status);
}
