/*
 * USB Mass Storage BOT structures, SCSI CDB builders and response decoders.
 * Pure functions: the transport is in kernel/drivers/usb_storage.c.
 */

#include <usb_msc.h>

#include <kstring.h>

void usb_msc_build_cbw(struct usb_msc_cbw *cbw, uint32_t tag,
                       uint32_t transfer_length, bool data_in,
                       const uint8_t *cdb, uint8_t cdb_length)
{
    if (cbw == NULL)
        return;

    memset(cbw, 0, sizeof(*cbw));

    cbw->signature = USB_MSC_CBW_SIGNATURE;
    cbw->tag = tag;
    cbw->transfer_length = transfer_length;
    cbw->flags = data_in ? USB_MSC_FLAG_IN : 0;
    cbw->lun = 0;

    if (cdb_length > USB_MSC_CDB_MAX)
        cdb_length = USB_MSC_CDB_MAX;

    cbw->cdb_length = cdb_length;

    if (cdb != NULL)
        memcpy(cbw->cdb, cdb, cdb_length);
}

uint8_t usb_msc_check_csw(const struct usb_msc_csw *csw, uint32_t tag,
                          uint32_t expected_length, uint32_t *residue)
{
    if (residue != NULL)
        *residue = 0;

    if (csw == NULL)
        return 0xFF;

    if (csw->signature != USB_MSC_CSW_SIGNATURE || csw->tag != tag)
        return 0xFF;

    if (csw->residue > expected_length)
        return USB_MSC_STATUS_PHASE_ERROR;

    if (residue != NULL)
        *residue = csw->residue;

    switch (csw->status) {
    case USB_MSC_STATUS_PASSED:
    case USB_MSC_STATUS_FAILED:
    case USB_MSC_STATUS_PHASE_ERROR:
        return csw->status;
    default:
        return 0xFF;
    }
}

void usb_msc_cdb_inquiry(uint8_t cdb[6], uint8_t allocation_length)
{
    memset(cdb, 0, 6);
    cdb[0] = SCSI_OP_INQUIRY;
    cdb[4] = allocation_length;
}

void usb_msc_cdb_test_unit_ready(uint8_t cdb[6])
{
    memset(cdb, 0, 6);
    cdb[0] = SCSI_OP_TEST_UNIT_READY;
}

void usb_msc_cdb_request_sense(uint8_t cdb[6], uint8_t allocation_length)
{
    memset(cdb, 0, 6);
    cdb[0] = SCSI_OP_REQUEST_SENSE;
    cdb[4] = allocation_length;
}

void usb_msc_cdb_read_capacity10(uint8_t cdb[10])
{
    memset(cdb, 0, 10);
    cdb[0] = SCSI_OP_READ_CAPACITY_10;
}

static void put_be32(uint8_t *target, uint32_t value)
{
    target[0] = (uint8_t)(value >> 24);
    target[1] = (uint8_t)(value >> 16);
    target[2] = (uint8_t)(value >> 8);
    target[3] = (uint8_t)value;
}

static void put_be16(uint8_t *target, uint16_t value)
{
    target[0] = (uint8_t)(value >> 8);
    target[1] = (uint8_t)value;
}

void usb_msc_cdb_read10(uint8_t cdb[10], uint32_t lba, uint16_t blocks)
{
    memset(cdb, 0, 10);
    cdb[0] = SCSI_OP_READ_10;
    put_be32(&cdb[2], lba);
    put_be16(&cdb[7], blocks);
}

void usb_msc_cdb_write10(uint8_t cdb[10], uint32_t lba, uint16_t blocks)
{
    memset(cdb, 0, 10);
    cdb[0] = SCSI_OP_WRITE_10;
    put_be32(&cdb[2], lba);
    put_be16(&cdb[7], blocks);
}

void usb_msc_cdb_synchronize_cache10(uint8_t cdb[10], uint32_t lba,
                                     uint16_t blocks)
{
    memset(cdb, 0, 10);
    cdb[0] = SCSI_OP_SYNCHRONIZE_CACHE_10;
    put_be32(&cdb[2], lba);
    put_be16(&cdb[7], blocks);
}

bool usb_msc_parse_sense(const uint8_t *data, uint32_t length,
                         struct usb_msc_sense *out)
{
    if (data == NULL || out == NULL)
        return false;

    memset(out, 0, sizeof(*out));

    if (length < 3)
        return false;

    out->response_code = data[0] & 0x7Fu;

    /* Only the fixed format carries the key in byte 2: 0x70 is a current
     * error, 0x71 a deferred one. */
    if (out->response_code != 0x70 && out->response_code != 0x71)
        return false;

    out->sense_key = data[2] & 0x0Fu;
    out->valid = (data[0] & 0x80u) == 0 && length >= 8;
    out->additional_code = length >= 13 ? data[12] : 0;
    out->additional_qualifier = length >= 14 ? data[13] : 0;

    return true;
}

static void copy_field(char *target, uint32_t target_size, const uint8_t *source,
                       uint32_t source_length)
{
    if (target == NULL || target_size == 0)
        return;

    uint32_t copy = source_length;

    if (copy > target_size - 1)
        copy = target_size - 1;

    memcpy(target, source, copy);

    /* Trim trailing spaces, which the standard pads with. */
    while (copy > 0 && (target[copy - 1] == ' ' || target[copy - 1] == '\0'))
        copy--;

    target[copy] = '\0';
}

void usb_msc_parse_inquiry(const uint8_t *data, uint32_t length, char *vendor,
                           uint32_t vendor_size, char *product,
                           uint32_t product_size)
{
    if (vendor != NULL && vendor_size > 0)
        vendor[0] = '\0';

    if (product != NULL && product_size > 0)
        product[0] = '\0';

    if (data == NULL || length < 36)
        return;

    copy_field(vendor, vendor_size, data + 8, 8);
    copy_field(product, product_size, data + 16, 16);
}

void usb_msc_parse_capacity(const uint8_t *data, uint32_t length,
                            uint32_t *last_lba, uint32_t *block_size)
{
    if (last_lba != NULL)
        *last_lba = 0;

    if (block_size != NULL)
        *block_size = 0;

    if (data == NULL || length < 8)
        return;

    if (last_lba != NULL)
        *last_lba = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
                    ((uint32_t)data[2] << 8) | (uint32_t)data[3];

    if (block_size != NULL)
        *block_size = ((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16) |
                      ((uint32_t)data[6] << 8) | (uint32_t)data[7];
}

const char *usb_msc_sense_string(uint8_t sense_key)
{
    switch (sense_key) {
    case SCSI_SENSE_NO_SENSE: return "no sense";
    case SCSI_SENSE_NOT_READY: return "not ready";
    case SCSI_SENSE_MEDIUM_ERROR: return "medium error";
    case SCSI_SENSE_HARDWARE_ERROR: return "hardware error";
    case SCSI_SENSE_ILLEGAL_REQUEST: return "illegal request";
    case SCSI_SENSE_UNIT_ATTENTION: return "unit attention";
    case SCSI_SENSE_DATA_PROTECT: return "data protected";
    case SCSI_SENSE_ABORTED_COMMAND: return "aborted command";
    default: return "unknown sense";
    }
}
