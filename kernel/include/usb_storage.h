#ifndef PAVANOS_USB_STORAGE_H
#define PAVANOS_USB_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

/*
 * USB mass storage: Bulk-Only Transport with the SCSI transparent command set.
 * Each supported drive is registered with the block layer under the name
 * "usb0", "usb1", ...
 */

#define USB_STORAGE_MAX 4

struct usb_storage_info {
    bool present;
    bool ready;
    uint32_t slot;
    uint8_t port;
    uint8_t speed;
    char vendor[16];
    char product[24];
    uint32_t sector_count;
    uint32_t sector_size;
    int block_index;
    uint64_t reads;
    uint64_t writes;
    uint64_t errors;
    uint64_t retries;
    char last_error[40];
};

int usb_storage_init(void);
int usb_storage_count(void);
const struct usb_storage_info *usb_storage_at(int index);
struct block_device *usb_storage_block(int index);
void usb_storage_poll(void);

const char *usb_storage_status_string(int status);

#endif
