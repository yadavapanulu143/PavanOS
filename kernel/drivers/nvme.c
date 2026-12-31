/*
 * NVMe 1.x controller driver, read-only.
 *
 * One admin queue pair and one I/O queue pair, both polled: the controller
 * never raises an interrupt, so the driver works without MSI or an APIC.
 * Every transfer is at most one page, which keeps PRP1 as the only physical
 * address a command needs.
 *
 * The driver registers the namespace as a read-only block device.  There is no
 * write path, no format path and no firmware download: an NVMe disk attached
 * to a PavanOS machine can be read and mounted, never modified.
 */

#include <nvme.h>

#include <block.h>
#include <console.h>
#include <dma.h>
#include <io.h>
#include <kstring.h>
#include <pci.h>
#include <pci_io.h>
#include <stddef.h>
#include <vmm.h>

#define NVME_ADMIN_QID 0u
#define NVME_IO_QID 1u
#define NVME_MAX_NAMESPACES 1024u

struct nvme_sqe {
    uint8_t opcode;
    uint8_t flags;
    uint16_t command_id;
    uint32_t nsid;
    uint32_t cdw2;
    uint32_t cdw3;
    uint64_t metadata;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} __attribute__((packed));

struct nvme_cqe {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t command_id;
    uint16_t status;
} __attribute__((packed));

struct nvme_ctrl {
    struct nvme_info info;
    struct nvme_cap_info cap;
    void *mmio;
    struct dma_buffer admin_sq;
    struct dma_buffer admin_cq;
    struct dma_buffer io_sq;
    struct dma_buffer io_cq;
    struct dma_buffer data;
    uint32_t admin_tail;
    uint32_t admin_head;
    uint8_t admin_phase;
    uint32_t io_tail;
    uint32_t io_head;
    uint8_t io_phase;
    uint16_t next_command_id;
    struct block_device block;
};

static struct nvme_ctrl ctrl;

/* --- register access ---------------------------------------------------- */

static uint32_t reg_read32(uint32_t offset)
{
    return *(volatile uint32_t *)((uint8_t *)ctrl.mmio + offset);
}

static void reg_write32(uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)((uint8_t *)ctrl.mmio + offset) = value;
}

/*
 * The NVMe register file only accepts 32-bit accesses: a 64-bit access
 * compiled to narrower stores is rejected by the controller, which then reads
 * its queue base addresses from garbage.  Both halves are therefore issued as
 * separate 32-bit accesses.
 */
static uint64_t reg_read64(uint32_t offset)
{
    uint64_t low = reg_read32(offset);
    uint64_t high = reg_read32(offset + 4u);

    return low | (high << 32);
}

static void reg_write64(uint32_t offset, uint64_t value)
{
    reg_write32(offset, (uint32_t)value);
    reg_write32(offset + 4u, (uint32_t)(value >> 32));
}

static void ring_doorbell(uint16_t queue_id, bool completion, uint32_t value)
{
    uint32_t offset = nvme_doorbell_offset(ctrl.cap.doorbell_stride, queue_id,
                                           completion);

    if ((uint64_t)offset + 4u <= ctrl.info.mmio_size)
        reg_write32(offset, value);
}

static void poll_delay(void)
{
    __asm__ volatile("pause");
}

static int wait_csts(uint32_t mask, uint32_t expected, bool set)
{
    for (uint32_t spin = 0; spin < NVME_POLL_LIMIT; spin++) {
        uint32_t csts = reg_read32(NVME_REG_CSTS);

        if (set && (csts & mask) == expected)
            return NVME_OK;
        if (!set && (csts & mask) == 0)
            return NVME_OK;

        poll_delay();
    }

    return NVME_ETIMEOUT;
}

/* --- queues ------------------------------------------------------------- */

static uint32_t queue_depth(uint16_t queue_id)
{
    return queue_id == NVME_ADMIN_QID ? NVME_ADMIN_QUEUE_DEPTH
                                      : NVME_IO_QUEUE_DEPTH;
}

static struct nvme_sqe *sqe_at(uint16_t queue_id, uint32_t index)
{
    struct dma_buffer *sq = queue_id == NVME_ADMIN_QID ? &ctrl.admin_sq
                                                       : &ctrl.io_sq;

    return (struct nvme_sqe *)((uint8_t *)sq->virt +
                               (uint64_t)index * sizeof(struct nvme_sqe));
}

static struct nvme_cqe *cqe_at(uint16_t queue_id, uint32_t index)
{
    struct dma_buffer *cq = queue_id == NVME_ADMIN_QID ? &ctrl.admin_cq
                                                       : &ctrl.io_cq;

    return (struct nvme_cqe *)((uint8_t *)cq->virt +
                               (uint64_t)index * sizeof(struct nvme_cqe));
}

static uint8_t *queue_phase(uint16_t queue_id)
{
    return queue_id == NVME_ADMIN_QID ? &ctrl.admin_phase : &ctrl.io_phase;
}

static uint32_t *queue_head(uint16_t queue_id)
{
    return queue_id == NVME_ADMIN_QID ? &ctrl.admin_head : &ctrl.io_head;
}

static uint32_t *queue_tail(uint16_t queue_id)
{
    return queue_id == NVME_ADMIN_QID ? &ctrl.admin_tail : &ctrl.io_tail;
}

static void queue_reset(uint16_t queue_id)
{
    *queue_head(queue_id) = 0;
    *queue_tail(queue_id) = 0;
    *queue_phase(queue_id) = 1;
}

/*
 * Wait for one completion entry on `queue_id`.  The phase bit distinguishes a
 * fresh entry from the stale contents of a wrapped ring.
 */
static int queue_wait(uint16_t queue_id, struct nvme_cqe *out)
{
    uint32_t depth = queue_depth(queue_id);
    uint8_t *phase = queue_phase(queue_id);
    uint32_t *head = queue_head(queue_id);

    for (uint32_t spin = 0; spin < NVME_POLL_LIMIT; spin++) {
        struct nvme_cqe *entry = cqe_at(queue_id, *head);

        if (nvme_completion_phase(entry->status) == *phase) {
            if (out != NULL)
                *out = *entry;

            *head = (*head + 1u) % depth;

            if (*head == 0)
                *phase = (uint8_t)(*phase ^ 1u);

            ring_doorbell(queue_id, true, *head);
            return NVME_OK;
        }

        poll_delay();
    }

    ctrl.info.errors++;
    return NVME_ETIMEOUT;
}

static int queue_submit(uint16_t queue_id, struct nvme_sqe *command,
                        struct nvme_cqe *completion)
{
    uint32_t depth = queue_depth(queue_id);
    uint32_t *tail = queue_tail(queue_id);

    command->command_id = ctrl.next_command_id++;

    *sqe_at(queue_id, *tail) = *command;
    *tail = (*tail + 1u) % depth;
    ring_doorbell(queue_id, false, *tail);

    struct nvme_cqe entry;
    int rc = queue_wait(queue_id, &entry);

    if (rc != NVME_OK)
        return rc;

    if (completion != NULL)
        *completion = entry;

    uint16_t status = nvme_completion_status(entry.status);

    if (status != 0) {
        ctrl.info.errors++;
        return NVME_EIO;
    }

    return NVME_OK;
}

static void command_init(struct nvme_sqe *command, uint8_t opcode,
                         uint32_t nsid)
{
    memset(command, 0, sizeof(*command));
    command->opcode = opcode;
    command->nsid = nsid;
}

/* --- controller bring-up ------------------------------------------------ */

static const struct pci_device *find_controller(void)
{
    const struct pci_table *table = pci_devices();

    for (uint32_t i = 0; i < table->count; i++) {
        const struct pci_device *dev = &table->devices[i];

        if (dev->class_code == PCI_CLASS_STORAGE &&
            dev->subclass == PCI_SUBCLASS_NVME &&
            dev->prog_if == PCI_NVME_PROG_IF)
            return dev;
    }

    return 0;
}

static int identify(uint32_t nsid, uint32_t cns)
{
    struct nvme_sqe command;

    command_init(&command, NVME_ADMIN_IDENTIFY, nsid);
    command.prp1 = ctrl.data.phys;
    command.cdw10 = cns;

    return queue_submit(NVME_ADMIN_QID, &command, NULL);
}

static int create_io_queues(void)
{
    struct nvme_sqe command;

    command_init(&command, NVME_ADMIN_CREATE_CQ, 0);
    command.prp1 = ctrl.io_cq.phys;
    command.cdw10 = NVME_IO_QID |
                    ((NVME_IO_QUEUE_DEPTH - 1u) << 16);
    command.cdw11 = 1u;   /* PC: physically contiguous, interrupts masked */

    int rc = queue_submit(NVME_ADMIN_QID, &command, NULL);

    if (rc != NVME_OK)
        return rc;

    command_init(&command, NVME_ADMIN_CREATE_SQ, 0);
    command.prp1 = ctrl.io_sq.phys;
    command.cdw10 = NVME_IO_QID |
                    ((NVME_IO_QUEUE_DEPTH - 1u) << 16);
    command.cdw11 = (NVME_IO_QID << 16) | 1u;  /* CQID 1, PC */

    return queue_submit(NVME_ADMIN_QID, &command, NULL);
}

static int find_namespace(uint32_t *nsid)
{
    struct nvme_namespace ns;

    if (identify(1u, NVME_IDENTIFY_NAMESPACE) == NVME_OK &&
        nvme_parse_namespace(ctrl.data.virt, (uint32_t)ctrl.data.size, &ns) ==
            NVME_OK && ns.formatted) {
        *nsid = 1u;
        return NVME_OK;
    }

    /* NSID 1 may be inactive: ask for the namespace list instead. */
    struct nvme_sqe command;

    command_init(&command, NVME_ADMIN_IDENTIFY, 0);
    command.prp1 = ctrl.data.phys;
    command.cdw10 = 0x02u;   /* CNS: active namespace list */

    int rc = queue_submit(NVME_ADMIN_QID, &command, NULL);

    if (rc != NVME_OK)
        return rc;

    const uint32_t *list = ctrl.data.virt;

    for (uint32_t i = 0; i < NVME_MAX_NAMESPACES; i++) {
        if (list[i] != 0) {
            *nsid = list[i];
            return NVME_OK;
        }
    }

    return NVME_ENODEV;
}

static int namespace_read_callback(struct block_device *dev, uint32_t lba,
                                   void *buffer, uint32_t count);

static int namespace_write_callback(struct block_device *dev, uint32_t lba,
                                    const void *buffer, uint32_t count)
{
    (void)dev;
    (void)lba;
    (void)buffer;
    (void)count;
    return BLOCK_EPERM;
}

static int namespace_flush_callback(struct block_device *dev)
{
    (void)dev;
    return BLOCK_OK;
}

int nvme_init(void)
{
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.info.last_status = NVME_ENODEV;
    ctrl.info.block_index = -1;

    if (!pci_ready())
        return NVME_ENOTREADY;

    const struct pci_device *dev = find_controller();

    if (dev == 0)
        return NVME_ENODEV;

    struct pci_bar bar;

    if (pci_bar_probe(pci_bus(), dev->address, 0, &bar) != 0 || bar.is_io ||
        bar.size < 0x1000u || bar.address == 0) {
        ctrl.info.last_status = NVME_ENODEV;
        return NVME_ENODEV;
    }

    ctrl.info.bus = dev->address.bus;
    ctrl.info.device = dev->address.device;
    ctrl.info.function = dev->address.function;
    ctrl.info.vendor_id = dev->vendor_id;
    ctrl.info.device_id = dev->device_id;
    ctrl.info.mmio_phys = bar.address;
    ctrl.info.mmio_size = bar.size;

    pci_enable_device(pci_bus(), dev);
    pci_set_power_d0(pci_bus(), dev->address);

    void *mmio = 0;

    if (vmm_map_mmio(bar.address, bar.size, &mmio) != VMM_OK) {
        ctrl.info.last_status = NVME_ENOMEM;
        return NVME_ENOMEM;
    }

    ctrl.mmio = mmio;
    ctrl.info.present = true;

    uint64_t cap = reg_read64(NVME_REG_CAP);

    nvme_decode_cap(cap, &ctrl.cap);
    ctrl.info.version = reg_read32(NVME_REG_VS);
    ctrl.info.max_queue_entries = ctrl.cap.max_queue_entries;
    ctrl.info.doorbell_stride = ctrl.cap.doorbell_stride;

    /* The driver programs a 4 KiB memory page size and the NVM command set. */
    if (!ctrl.cap.css_nvm || ctrl.cap.mps_min != 0 ||
        ctrl.cap.max_queue_entries + 1u < NVME_IO_QUEUE_DEPTH) {
        ctrl.info.last_status = NVME_EUNSUPPORTED;
        return NVME_EUNSUPPORTED;
    }

    ctrl.info.stage = NVME_STAGE_BAR;

    reg_write32(NVME_REG_CC, 0);

    int rc = wait_csts(NVME_CSTS_RDY, 0, false);

    if (rc != NVME_OK) {
        ctrl.info.last_status = rc;
        return rc;
    }

    uint64_t admin_bytes = (uint64_t)NVME_ADMIN_QUEUE_DEPTH *
                           sizeof(struct nvme_sqe);

    if (dma_alloc(admin_bytes, 4096, &ctrl.admin_sq) != DMA_OK ||
        dma_alloc((uint64_t)NVME_ADMIN_QUEUE_DEPTH *
                      sizeof(struct nvme_cqe), 4096, &ctrl.admin_cq) != DMA_OK ||
        dma_alloc((uint64_t)NVME_IO_QUEUE_DEPTH * sizeof(struct nvme_sqe),
                  4096, &ctrl.io_sq) != DMA_OK ||
        dma_alloc((uint64_t)NVME_IO_QUEUE_DEPTH * sizeof(struct nvme_cqe),
                  4096, &ctrl.io_cq) != DMA_OK ||
        dma_alloc(NVME_IDENTIFY_BYTES, 4096, &ctrl.data) != DMA_OK) {
        ctrl.info.last_status = NVME_ENOMEM;
        return NVME_ENOMEM;
    }

    ctrl.info.stage = NVME_STAGE_DISABLE;

    queue_reset(NVME_ADMIN_QID);
    queue_reset(NVME_IO_QID);

    reg_write32(NVME_REG_AQA,
                ((NVME_ADMIN_QUEUE_DEPTH - 1u) << 16) |
                    (NVME_ADMIN_QUEUE_DEPTH - 1u));
    reg_write64(NVME_REG_ASQ, ctrl.admin_sq.phys);
    reg_write64(NVME_REG_ACQ, ctrl.admin_cq.phys);

    /* Mask every interrupt: the queues are polled. */
    reg_write32(NVME_REG_INTMS, 0xFFFFFFFFu);

    reg_write32(NVME_REG_CC, NVME_CC_EN | NVME_CC_CSS_NVM | NVME_CC_MPS_4K |
                                 NVME_CC_SHN_NONE | NVME_CC_IOSQES |
                                 NVME_CC_IOCQES);

    ctrl.info.stage = NVME_STAGE_QUEUES;

    rc = wait_csts(NVME_CSTS_RDY, NVME_CSTS_RDY, true);

    if (rc != NVME_OK) {
        ctrl.info.last_status = rc;
        return rc;
    }

    if ((reg_read32(NVME_REG_CSTS) & NVME_CSTS_CFS) != 0) {
        ctrl.info.last_status = NVME_EIO;
        return NVME_EIO;
    }

    ctrl.info.stage = NVME_STAGE_ENABLE;

    rc = identify(0u, NVME_IDENTIFY_CONTROLLER);

    if (rc != NVME_OK) {
        ctrl.info.last_status = rc;
        return rc;
    }

    struct nvme_identify identity;

    nvme_parse_identify(ctrl.data.virt, (uint32_t)ctrl.data.size, &identity);
    memcpy(ctrl.info.model, identity.model, sizeof(ctrl.info.model));
    memcpy(ctrl.info.serial, identity.serial, sizeof(ctrl.info.serial));
    memcpy(ctrl.info.firmware, identity.firmware, sizeof(ctrl.info.firmware));
    ctrl.info.namespace_count = identity.namespace_count;

    ctrl.info.stage = NVME_STAGE_IDENTIFY;

    uint32_t nsid = 0;

    rc = find_namespace(&nsid);

    if (rc != NVME_OK) {
        ctrl.info.last_status = rc;
        return rc;
    }

    struct nvme_namespace ns;

    if (identify(nsid, NVME_IDENTIFY_NAMESPACE) != NVME_OK ||
        nvme_parse_namespace(ctrl.data.virt, (uint32_t)ctrl.data.size, &ns) !=
            NVME_OK || !ns.formatted) {
        ctrl.info.last_status = NVME_EIO;
        return NVME_EIO;
    }

    /*
     * PavanFS addresses 512-byte sectors.  A namespace formatted with a
     * larger logical block size is reported, but not registered, so the
     * block layer never sees a sector size it cannot express.
     */
    if (ns.lba_size != NVME_SECTOR_SIZE) {
        ctrl.info.lba_size = ns.lba_size;
        ctrl.info.blocks = ns.size;
        ctrl.info.namespace_id = nsid;
        ctrl.info.last_status = NVME_EUNSUPPORTED;
        return NVME_EUNSUPPORTED;
    }

    ctrl.info.stage = NVME_STAGE_IO_QUEUES;

    rc = create_io_queues();

    if (rc != NVME_OK) {
        ctrl.info.last_status = rc;
        return rc;
    }

    ctrl.info.namespace_id = nsid;
    ctrl.info.blocks = ns.size;
    ctrl.info.lba_size = ns.lba_size;
    ctrl.info.read_only = true;

    ctrl.block.name = "nvme0";
    ctrl.block.sector_size = NVME_SECTOR_SIZE;
    ctrl.block.sector_count = ns.size > 0xFFFFFFFFull
                                  ? 0xFFFFFFFFu
                                  : (uint32_t)ns.size;
    ctrl.block.read = namespace_read_callback;
    ctrl.block.write = namespace_write_callback;
    ctrl.block.flush = namespace_flush_callback;
    ctrl.block.bus = BLOCK_BUS_NVME;
    ctrl.block.read_only = true;
    ctrl.block.private_data = &ctrl;

    ctrl.info.block_index = block_register(&ctrl.block);

    if (ctrl.info.block_index < 0) {
        ctrl.info.last_status = NVME_ENOMEM;
        return NVME_ENOMEM;
    }

    ctrl.info.stage = NVME_STAGE_READY;
    ctrl.info.running = true;
    ctrl.info.last_status = NVME_OK;
    return NVME_OK;
}

bool nvme_ready(void)
{
    return ctrl.info.running;
}

const struct nvme_info *nvme_info(void)
{
    return &ctrl.info;
}

int nvme_read_sectors(uint32_t lba, void *buffer, uint32_t count)
{
    if (!ctrl.info.running)
        return NVME_ENOTREADY;

    if (buffer == NULL || count == 0)
        return count == 0 ? NVME_OK : NVME_EINVAL;

    if ((uint64_t)lba + count > ctrl.info.blocks)
        return NVME_ERANGE;

    uint8_t *out = buffer;
    uint32_t remaining = count;

    while (remaining > 0) {
        uint32_t chunk = remaining > NVME_MAX_SECTORS_PER_CMD
                             ? NVME_MAX_SECTORS_PER_CMD
                             : remaining;
        struct nvme_sqe command;

        command_init(&command, NVME_CMD_READ, ctrl.info.namespace_id);
        command.prp1 = ctrl.data.phys;
        command.cdw10 = lba;
        command.cdw11 = 0;
        command.cdw12 = chunk - 1u;

        int rc = queue_submit(NVME_IO_QID, &command, NULL);

        if (rc != NVME_OK)
            return rc;

        memcpy(out, ctrl.data.virt, (size_t)chunk * NVME_SECTOR_SIZE);

        ctrl.info.reads++;
        out += (size_t)chunk * NVME_SECTOR_SIZE;
        lba += chunk;
        remaining -= chunk;
    }

    return NVME_OK;
}

static int namespace_read_callback(struct block_device *dev, uint32_t lba,
                                   void *buffer, uint32_t count)
{
    (void)dev;

    int rc = nvme_read_sectors(lba, buffer, count);

    return rc == NVME_OK ? BLOCK_OK : (rc == NVME_ERANGE ? BLOCK_ERANGE
                                                         : BLOCK_EIO);
}
