/* Host tests for USB descriptor parsing and the mass storage command set
 * (kernel/lib/usb.c and kernel/lib/usb_msc.c). */

#include <usb.h>
#include <usb_msc.h>

#include <stdio.h>
#include <string.h>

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

/* A configuration blob shaped like a QEMU mass storage device: one
 * interface with two bulk endpoints. */
static const uint8_t config_blob[] = {
    /* configuration */
    0x09, USB_DESC_CONFIGURATION, 0x2C, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,
    /* interface: mass storage, SCSI transparent, bulk only */
    0x09, USB_DESC_INTERFACE, 0x00, 0x00, 0x02, 0x08, 0x06, 0x50, 0x00,
    /* endpoint 1 IN, bulk, 512 bytes */
    0x07, USB_DESC_ENDPOINT, 0x81, 0x02, 0x00, 0x02, 0x00,
    /* endpoint 2 OUT, bulk, 512 bytes */
    0x07, USB_DESC_ENDPOINT, 0x02, 0x02, 0x00, 0x02, 0x00,
};

static void test_config_parsing(void)
{
    struct usb_config_info config;

    CHECK(usb_parse_config(config_blob, sizeof(config_blob), &config) == USB_OK);
    CHECK(config.value == 1);
    CHECK(config.max_power == 0x32);
    CHECK(config.interface_count == 1);
    CHECK(config.interfaces[0].number == 0);
    CHECK(config.interfaces[0].class_code == USB_CLASS_MASS_STORAGE);
    CHECK(config.interfaces[0].subclass == USB_MSC_SUBCLASS_SCSI);
    CHECK(config.interfaces[0].protocol == USB_MSC_PROTOCOL_BOT);
    CHECK(config.interfaces[0].endpoint_count == 2);
    CHECK(config.interfaces[0].endpoints[0].address == 0x81);
    CHECK(config.interfaces[0].endpoints[0].max_packet == 512);
    CHECK(config.interfaces[0].endpoints[1].address == 0x02);

    struct usb_endpoint_info in;
    struct usb_endpoint_info out;

    CHECK(usb_find_bulk_pair(&config.interfaces[0], &in, &out));
    CHECK(in.address == 0x81);
    CHECK(out.address == 0x02);
    CHECK((in.address & USB_EP_DIR_IN) != 0);
    CHECK((out.address & USB_EP_DIR_IN) == 0);

    /* Truncated blob: the total length promises more than is present. */
    CHECK(usb_parse_config(config_blob, 20, &config) == USB_ETRUNCATED);

    /* Wrong descriptor type. */
    uint8_t bad[sizeof(config_blob)];
    memcpy(bad, config_blob, sizeof(bad));
    bad[1] = 0x77;
    CHECK(usb_parse_config(bad, sizeof(bad), &config) == USB_EINVAL);

    /* Zero-length descriptor inside the blob. */
    memcpy(bad, config_blob, sizeof(bad));
    bad[9] = 0x00;
    CHECK(usb_parse_config(bad, sizeof(bad), &config) == USB_ETRUNCATED);

    /* An interface with no endpoints has no bulk pair. */
    struct usb_config_info plain;
    static const uint8_t no_endpoints[] = {
        0x09, USB_DESC_CONFIGURATION, 0x12, 0x00, 0x01, 0x02, 0x00, 0x80, 0x32,
        0x09, USB_DESC_INTERFACE, 0x00, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00,
    };

    CHECK(usb_parse_config(no_endpoints, sizeof(no_endpoints), &plain) == USB_OK);
    CHECK(plain.interface_count == 1);
    CHECK(!usb_find_bulk_pair(&plain.interfaces[0], &in, &out));

    /* Two interfaces are kept apart. */
    static const uint8_t two_interfaces[] = {
        0x09, USB_DESC_CONFIGURATION, 0x22, 0x00, 0x02, 0x01, 0x00, 0x80, 0x32,
        0x09, USB_DESC_INTERFACE, 0x00, 0x00, 0x01, 0x08, 0x06, 0x50, 0x00,
        0x07, USB_DESC_ENDPOINT, 0x81, 0x02, 0x00, 0x02, 0x00,
        0x09, USB_DESC_INTERFACE, 0x01, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00,
    };

    CHECK(usb_parse_config(two_interfaces, sizeof(two_interfaces), &plain) ==
          USB_OK);
    CHECK(plain.interface_count == 2);
    CHECK(plain.interfaces[0].endpoint_count == 1);
    CHECK(plain.interfaces[1].endpoint_count == 0);
    CHECK(plain.interfaces[1].class_code == 0x03);

    /* Interrupt endpoints are not bulk endpoints. */
    static const uint8_t interrupt_only[] = {
        0x09, USB_DESC_CONFIGURATION, 0x19, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,
        0x09, USB_DESC_INTERFACE, 0x00, 0x00, 0x01, 0x03, 0x01, 0x01, 0x00,
        0x07, USB_DESC_ENDPOINT, 0x81, 0x03, 0x08, 0x00, 0x0A,
    };

    CHECK(usb_parse_config(interrupt_only, sizeof(interrupt_only), &plain) ==
          USB_OK);
    CHECK(!usb_find_bulk_pair(&plain.interfaces[0], &in, &out));

    struct usb_endpoint_info interrupt;
    CHECK(usb_find_interrupt_in(&plain.interfaces[0], &interrupt));
    CHECK(interrupt.address == 0x81);
    CHECK(interrupt.max_packet == 8);
    CHECK(interrupt.interval == 10);
    CHECK(!usb_find_interrupt_in(NULL, &interrupt));
    CHECK(!usb_find_interrupt_in(&plain.interfaces[0], NULL));

    /* Only an IN bulk endpoint: asking for a pair must fail. */
    struct usb_interface_info single = plain.interfaces[0];
    single.endpoint_count = 1;
    single.endpoints[0].address = 0x81;
    single.endpoints[0].attributes = USB_EP_TYPE_BULK;
    CHECK(!usb_find_bulk_pair(&single, &in, &out));
    CHECK(usb_find_bulk_pair(&single, &in, NULL));
    CHECK(!usb_find_interrupt_in(&single, &interrupt));
}

static void test_names(void)
{
    CHECK(strcmp(usb_class_name(USB_CLASS_MASS_STORAGE), "mass storage") == 0);
    CHECK(strcmp(usb_class_name(USB_CLASS_HUB), "hub") == 0);
    CHECK(strcmp(usb_class_name(0x7E), "unknown") == 0);
    CHECK(strstr(usb_speed_name(USB_SPEED_SUPER), "5 Gbit/s") != NULL);
    CHECK(strcmp(usb_speed_short_name(USB_SPEED_HIGH), "high") == 0);
    CHECK(strcmp(usb_status_string(USB_ETIMEOUT), "transfer timed out") == 0);
}

static void test_cbw(void)
{
    struct usb_msc_cbw cbw;
    uint8_t cdb[10];

    usb_msc_cdb_read10(cdb, 0x12345678u, 8);
    usb_msc_build_cbw(&cbw, 0xDEADBEEFu, 4096, true, cdb, 10);

    CHECK(cbw.signature == USB_MSC_CBW_SIGNATURE);
    CHECK(cbw.tag == 0xDEADBEEFu);
    CHECK(cbw.transfer_length == 4096);
    CHECK(cbw.flags == USB_MSC_FLAG_IN);
    CHECK(cbw.lun == 0);
    CHECK(cbw.cdb_length == 10);
    CHECK(cbw.cdb[0] == SCSI_OP_READ_10);
    CHECK(cbw.cdb[2] == 0x12 && cbw.cdb[3] == 0x34 && cbw.cdb[4] == 0x56 &&
          cbw.cdb[5] == 0x78);
    CHECK(cbw.cdb[7] == 0x00 && cbw.cdb[8] == 0x08);
    CHECK(sizeof(cbw) == USB_MSC_CBW_LENGTH);

    usb_msc_build_cbw(&cbw, 1, 0, false, cdb, 20);
    CHECK(cbw.flags == 0);
    CHECK(cbw.cdb_length == USB_MSC_CDB_MAX);
    CHECK(cbw.cdb[15] == 0);
}

static void test_csw(void)
{
    struct usb_msc_csw csw;
    uint32_t residue = 123;

    memset(&csw, 0, sizeof(csw));
    csw.signature = USB_MSC_CSW_SIGNATURE;
    csw.tag = 7;
    csw.residue = 0;
    csw.status = USB_MSC_STATUS_PASSED;

    CHECK(usb_msc_check_csw(&csw, 7, 512, &residue) == USB_MSC_STATUS_PASSED);
    CHECK(residue == 0);

    csw.residue = 12;
    CHECK(usb_msc_check_csw(&csw, 7, 512, &residue) == USB_MSC_STATUS_PASSED);
    CHECK(residue == 12);

    /* Residue larger than the transfer is a phase error. */
    csw.residue = 600;
    CHECK(usb_msc_check_csw(&csw, 7, 512, NULL) == USB_MSC_STATUS_PHASE_ERROR);

    /* Wrong tag: not our CSW. */
    csw.residue = 0;
    CHECK(usb_msc_check_csw(&csw, 8, 512, NULL) == 0xFF);

    /* Wrong signature. */
    csw.signature = 0x12345678u;
    CHECK(usb_msc_check_csw(&csw, 7, 512, NULL) == 0xFF);

    /* Unknown status byte. */
    csw.signature = USB_MSC_CSW_SIGNATURE;
    csw.status = 0x42;
    CHECK(usb_msc_check_csw(&csw, 7, 512, NULL) == 0xFF);
    CHECK(usb_msc_check_csw(NULL, 7, 512, NULL) == 0xFF);
    CHECK(sizeof(csw) == USB_MSC_CSW_LENGTH);
}

static void test_cdb(void)
{
    uint8_t cdb[16];

    memset(cdb, 0xAA, sizeof(cdb));
    usb_msc_cdb_inquiry(cdb, 36);
    CHECK(cdb[0] == SCSI_OP_INQUIRY);
    CHECK(cdb[4] == 36);
    CHECK(cdb[5] == 0);

    memset(cdb, 0xAA, sizeof(cdb));
    usb_msc_cdb_test_unit_ready(cdb);
    CHECK(cdb[0] == SCSI_OP_TEST_UNIT_READY);
    CHECK(cdb[1] == 0 && cdb[5] == 0);

    memset(cdb, 0xAA, sizeof(cdb));
    usb_msc_cdb_request_sense(cdb, 18);
    CHECK(cdb[0] == SCSI_OP_REQUEST_SENSE);
    CHECK(cdb[4] == 18);

    memset(cdb, 0xAA, sizeof(cdb));
    usb_msc_cdb_read_capacity10(cdb);
    CHECK(cdb[0] == SCSI_OP_READ_CAPACITY_10);
    CHECK(cdb[9] == 0);

    memset(cdb, 0xAA, sizeof(cdb));
    usb_msc_cdb_write10(cdb, 0x0000ABCDu, 0x0102);
    CHECK(cdb[0] == SCSI_OP_WRITE_10);
    CHECK(cdb[2] == 0x00 && cdb[3] == 0x00 && cdb[4] == 0xAB && cdb[5] == 0xCD);
    CHECK(cdb[7] == 0x01 && cdb[8] == 0x02);

    memset(cdb, 0xAA, sizeof(cdb));
    usb_msc_cdb_synchronize_cache10(cdb, 0, 0);
    CHECK(cdb[0] == SCSI_OP_SYNCHRONIZE_CACHE_10);
}

static void test_responses(void)
{
    static const uint8_t inquiry[] = {
        0x00, 0x00, 0x05, 0x02, 0x1F, 0x00, 0x00, 0x00,
        'Q',  'E',  'M',  'U',  ' ',  ' ',  ' ',  ' ',
        'Q',  'E',  'M',  'U',  ' ',  'H',  'A',  'R',
        'D',  'D',  'I',  'S',  'K',  ' ',  ' ',  ' ',
        '1',  '.',  '0',  ' ',
    };
    char vendor[16];
    char product[24];

    usb_msc_parse_inquiry(inquiry, sizeof(inquiry), vendor, sizeof(vendor),
                          product, sizeof(product));
    CHECK(strcmp(vendor, "QEMU") == 0);
    CHECK(strcmp(product, "QEMU HARDDISK") == 0);

    /* Too short: fields stay empty. */
    usb_msc_parse_inquiry(inquiry, 10, vendor, sizeof(vendor), product,
                          sizeof(product));
    CHECK(vendor[0] == '\0' && product[0] == '\0');

    /* A long product is truncated, not overflowed. */
    char small[5];
    usb_msc_parse_inquiry(inquiry, sizeof(inquiry), small, sizeof(small),
                          product, sizeof(product));
    CHECK(strlen(small) == 4);

    static const uint8_t sense[] = { 0x70, 0x00, 0x06, 0x00, 0, 0, 0, 0,
                                     0x0A, 0x00, 0x00, 0x00, 0x29, 0x00 };
    struct usb_msc_sense parsed;

    CHECK(usb_msc_parse_sense(sense, sizeof(sense), &parsed));
    CHECK(parsed.sense_key == SCSI_SENSE_UNIT_ATTENTION);
    CHECK(parsed.additional_code == 0x29);
    CHECK(usb_msc_parse_sense(sense, 2, &parsed) == false);

    /* Response code 0x71 is deferred error; the key still lives in byte 2. */
    static const uint8_t deferred[] = { 0x71, 0x00, 0x03 };
    CHECK(usb_msc_parse_sense(deferred, sizeof(deferred), &parsed));
    CHECK(parsed.sense_key == SCSI_SENSE_MEDIUM_ERROR);

    static const uint8_t capacity[] = { 0x00, 0x00, 0x7F, 0xFF, 0x00, 0x00,
                                        0x02, 0x00 };
    uint32_t last_lba = 0;
    uint32_t block_size = 0;

    usb_msc_parse_capacity(capacity, sizeof(capacity), &last_lba, &block_size);
    CHECK(last_lba == 0x7FFF);
    CHECK(block_size == 512);
    usb_msc_parse_capacity(capacity, 4, &last_lba, &block_size);
    CHECK(last_lba == 0 && block_size == 0);

    CHECK(strcmp(usb_msc_sense_string(SCSI_SENSE_NOT_READY), "not ready") == 0);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    test_config_parsing();
    test_names();
    test_cbw();
    test_csw();
    test_cdb();
    test_responses();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
