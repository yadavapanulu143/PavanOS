#ifndef PAVANOS_USB_MSC_H
#define PAVANOS_USB_MSC_H

#include <stdbool.h>
#include <stdint.h>

/*
 * USB Mass Storage Class, Bulk-Only Transport (BOT) and the SCSI command set
 * the driver needs. Structures and builders only: the transport itself lives
 * in kernel/drivers/usb_storage.c.
 */

#define USB_MSC_CBW_SIGNATURE 0x43425355u
#define USB_MSC_CSW_SIGNATURE 0x53425355u
#define USB_MSC_CBW_LENGTH 31
#define USB_MSC_CSW_LENGTH 13
#define USB_MSC_CDB_MAX 16

/* bmCBWFlags */
#define USB_MSC_FLAG_IN 0x80u

/* CSW status values. */
#define USB_MSC_STATUS_PASSED 0x00
#define USB_MSC_STATUS_FAILED 0x01
#define USB_MSC_STATUS_PHASE_ERROR 0x02

/* SCSI opcodes used by the driver. */
#define SCSI_OP_TEST_UNIT_READY 0x00
#define SCSI_OP_REQUEST_SENSE 0x03
#define SCSI_OP_INQUIRY 0x12
#define SCSI_OP_MODE_SENSE_6 0x1A
#define SCSI_OP_READ_CAPACITY_10 0x25
#define SCSI_OP_READ_10 0x28
#define SCSI_OP_WRITE_10 0x2A
#define SCSI_OP_SYNCHRONIZE_CACHE_10 0x35

/* Sense keys. */
#define SCSI_SENSE_NO_SENSE 0x00
#define SCSI_SENSE_NOT_READY 0x02
#define SCSI_SENSE_MEDIUM_ERROR 0x03
#define SCSI_SENSE_HARDWARE_ERROR 0x04
#define SCSI_SENSE_ILLEGAL_REQUEST 0x05
#define SCSI_SENSE_UNIT_ATTENTION 0x06
#define SCSI_SENSE_DATA_PROTECT 0x07
#define SCSI_SENSE_ABORTED_COMMAND 0x0B

struct usb_msc_cbw {
    uint32_t signature;
    uint32_t tag;
    uint32_t transfer_length;
    uint8_t flags;
    uint8_t lun;
    uint8_t cdb_length;
    uint8_t cdb[16];
} __attribute__((packed));

struct usb_msc_csw {
    uint32_t signature;
    uint32_t tag;
    uint32_t residue;
    uint8_t status;
} __attribute__((packed));

struct usb_msc_sense {
    uint8_t response_code;
    uint8_t sense_key;
    uint8_t additional_code;
    uint8_t additional_qualifier;
    bool valid;
};

void usb_msc_build_cbw(struct usb_msc_cbw *cbw, uint32_t tag,
                       uint32_t transfer_length, bool data_in,
                       const uint8_t *cdb, uint8_t cdb_length);

/* Validate a CSW against the CBW it answers. Returns USB_MSC_STATUS_* or 0xFF
 * when the CSW itself is malformed. */
uint8_t usb_msc_check_csw(const struct usb_msc_csw *csw, uint32_t tag,
                          uint32_t expected_length, uint32_t *residue);

/* CDB builders. All clear the buffer first. */
void usb_msc_cdb_inquiry(uint8_t cdb[6], uint8_t allocation_length);
void usb_msc_cdb_test_unit_ready(uint8_t cdb[6]);
void usb_msc_cdb_request_sense(uint8_t cdb[6], uint8_t allocation_length);
void usb_msc_cdb_read_capacity10(uint8_t cdb[10]);
void usb_msc_cdb_read10(uint8_t cdb[10], uint32_t lba, uint16_t blocks);
void usb_msc_cdb_write10(uint8_t cdb[10], uint32_t lba, uint16_t blocks);
void usb_msc_cdb_synchronize_cache10(uint8_t cdb[10], uint32_t lba,
                                     uint16_t blocks);

/* Decode a REQUEST SENSE response (fixed format). */
bool usb_msc_parse_sense(const uint8_t *data, uint32_t length,
                         struct usb_msc_sense *out);

/* Decode an INQUIRY response: trim and NUL terminate the vendor/product. */
void usb_msc_parse_inquiry(const uint8_t *data, uint32_t length, char *vendor,
                           uint32_t vendor_size, char *product,
                           uint32_t product_size);

/* Decode READ CAPACITY(10): last LBA and block size. */
void usb_msc_parse_capacity(const uint8_t *data, uint32_t length,
                            uint32_t *last_lba, uint32_t *block_size);

const char *usb_msc_sense_string(uint8_t sense_key);

#endif
