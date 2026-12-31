#ifndef PAVANOS_NVME_H
#define PAVANOS_NVME_H

#include <stdbool.h>
#include <stdint.h>

/*
 * NVMe (NVM Express) 1.x driver, read-only.
 *
 * PavanOS registers an NVMe namespace as a read-only block device: the
 * driver submits NVM Read commands and never issues a write, a format or a
 * flush that could modify the medium.  Firmware is never updated.
 *
 * The controller runs in polled mode with one admin queue and one I/O queue.
 * Transfers are split into page-sized chunks, so a command needs a single
 * PRP entry and the driver never builds a PRP list.
 */

#define NVME_ADMIN_QUEUE_DEPTH 32u
#define NVME_IO_QUEUE_DEPTH 16u
#define NVME_SECTOR_SIZE 512u
#define NVME_MAX_SECTORS_PER_CMD (4096u / NVME_SECTOR_SIZE)
#define NVME_IDENTIFY_BYTES 4096u
#define NVME_POLL_LIMIT 20000000u

/* Register offsets from BAR0. */
#define NVME_REG_CAP 0x00u
#define NVME_REG_VS 0x08u
#define NVME_REG_INTMS 0x0Cu
#define NVME_REG_INTMC 0x10u
#define NVME_REG_CC 0x14u
#define NVME_REG_CSTS 0x1Cu
#define NVME_REG_NSSR 0x20u
#define NVME_REG_AQA 0x24u
#define NVME_REG_ASQ 0x28u
#define NVME_REG_ACQ 0x30u
#define NVME_REG_DBS 0x1000u

/* CC bits. */
#define NVME_CC_EN (1u << 0)
#define NVME_CC_CSS_NVM (0u << 4)
#define NVME_CC_MPS_4K (0u << 7)
#define NVME_CC_SHN_NONE (0u << 14)
#define NVME_CC_IOSQES (6u << 16)   /* 64-byte submission entries */
#define NVME_CC_IOCQES (4u << 20)   /* 16-byte completion entries */

/* CSTS bits. */
#define NVME_CSTS_RDY (1u << 0)
#define NVME_CSTS_CFS (1u << 1)
#define NVME_CSTS_SHST_MASK (3u << 2)

/* Admin opcodes. */
#define NVME_ADMIN_DELETE_SQ 0x00u
#define NVME_ADMIN_CREATE_SQ 0x01u
#define NVME_ADMIN_GET_LOG_PAGE 0x02u
#define NVME_ADMIN_DELETE_CQ 0x04u
#define NVME_ADMIN_CREATE_CQ 0x05u
#define NVME_ADMIN_IDENTIFY 0x06u
#define NVME_ADMIN_ABORT 0x08u
#define NVME_ADMIN_SET_FEATURES 0x09u
#define NVME_ADMIN_GET_FEATURES 0x0Au

/* NVM opcodes. */
#define NVME_CMD_READ 0x02u

/* Identify CNS values. */
#define NVME_IDENTIFY_NAMESPACE 0x00u
#define NVME_IDENTIFY_CONTROLLER 0x01u

/* Init progress, reported by HWINFO so a physical failure is diagnosable. */
enum nvme_stage {
    NVME_STAGE_NONE = 0,
    NVME_STAGE_BAR,
    NVME_STAGE_DISABLE,
    NVME_STAGE_QUEUES,
    NVME_STAGE_ENABLE,
    NVME_STAGE_IDENTIFY,
    NVME_STAGE_NAMESPACE,
    NVME_STAGE_IO_QUEUES,
    NVME_STAGE_READY,
};

struct nvme_cap_info {
    uint16_t max_queue_entries;   /* MQES, 0-based */
    bool contiguous_queues;       /* CQR */
    uint8_t timeout_units;        /* TO, in 500 ms units */
    uint8_t doorbell_stride;      /* DSTRD, in 4-byte units */
    uint8_t mps_min;              /* MPSMIN, as a 4 KiB page exponent */
    uint8_t mps_max;
    bool css_nvm;                 /* NVM command set supported */
};

struct nvme_identify {
    char serial[21];
    char model[41];
    char firmware[9];
    uint8_t mdts;                 /* max transfer size exponent, 0 = none */
    uint32_t namespace_count;
};

struct nvme_namespace {
    uint64_t size;                /* NSZE in logical blocks */
    uint64_t capacity;
    uint32_t lba_size;            /* bytes, from the active LBA format */
    uint8_t format_index;
    bool formatted;               /* size > 0 and a usable LBA format */
};

struct nvme_info {
    bool present;
    bool running;
    bool read_only;
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint16_t vendor_id;
    uint16_t device_id;
    uint64_t mmio_phys;
    uint64_t mmio_size;
    uint32_t version;
    uint16_t max_queue_entries;
    uint8_t doorbell_stride;
    uint32_t namespace_count;
    uint32_t namespace_id;
    uint64_t blocks;
    uint32_t lba_size;
    char model[41];
    char serial[21];
    char firmware[9];
    uint64_t reads;
    uint64_t errors;
    uint8_t stage;
    int last_status;
    int block_index;
};

/* Decode the CAP register. */
int nvme_decode_cap(uint64_t cap, struct nvme_cap_info *out);

/* Completion queue entry helpers: status bits 1..15, phase bit 0. */
uint16_t nvme_completion_status(uint32_t dw3);
bool nvme_completion_phase(uint32_t dw3);

/* Doorbell offset for a queue: submission or completion. */
uint32_t nvme_doorbell_offset(uint8_t doorbell_stride, uint16_t queue_id,
                              bool completion);

/* Parse an Identify Controller structure. */
int nvme_parse_identify(const void *data, uint32_t available,
                        struct nvme_identify *out);

/* Parse an Identify Namespace structure for namespace 1. */
int nvme_parse_namespace(const void *data, uint32_t available,
                         struct nvme_namespace *out);

/* Driver entry points. */
int nvme_init(void);
bool nvme_ready(void);
const struct nvme_info *nvme_info(void);
int nvme_read_sectors(uint32_t lba, void *buffer, uint32_t count);
const char *nvme_status_string(int status);
const char *nvme_stage_string(uint8_t stage);

enum {
    NVME_OK = 0,
    NVME_EINVAL = -1,
    NVME_ENODEV = -2,
    NVME_ENOTREADY = -3,
    NVME_ETIMEOUT = -4,
    NVME_EIO = -5,
    NVME_ENOMEM = -6,
    NVME_ERANGE = -7,
    NVME_EUNSUPPORTED = -8,
};

#endif
