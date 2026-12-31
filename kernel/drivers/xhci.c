/*
 * xHCI host controller driver.
 *
 * Scope: one controller, polled event handling, control and bulk transfers on
 * slots 1..N. No hubs, no streams, no isochronous endpoints, no MSI.
 *
 * A ring is an array of transfer request blocks (TRBs) whose last entry links
 * back to the first. The producer cycle state flips every time the ring wraps,
 * which is how the controller tells a fresh TRB from a stale one. The event
 * ring works the same way in the other direction; after consuming events the
 * driver writes ERDP with the Event Handler Busy bit set.
 */

#include <console.h>
#include <dma.h>
#include <kstring.h>
#include <pci_io.h>
#include <pit.h>
#include <thread.h>
#include <usb.h>
#include <vmm.h>
#include <xhci.h>

/* Capability register offsets. */
#define CAP_CAPLENGTH 0x00
#define CAP_HCSPARAMS1 0x04
#define CAP_HCSPARAMS2 0x08
#define CAP_HCCPARAMS1 0x10
#define CAP_DBOFF 0x14
#define CAP_RTSOFF 0x18

/* Operational register offsets, relative to CAPLENGTH. */
#define OP_USBCMD 0x00
#define OP_USBSTS 0x04
#define OP_PAGESIZE 0x08
#define OP_CRCR 0x18
#define OP_DCBAAP 0x30
#define OP_CONFIG 0x38
#define OP_PORTS 0x400

/* USBCMD bits. */
#define USBCMD_RS 0x00000001u
#define USBCMD_HCRST 0x00000002u
#define USBCMD_INTE 0x00000004u
#define USBCMD_HSEE 0x00000008u

/* USBSTS bits. */
#define USBSTS_HCH 0x00000001u
#define USBSTS_CNR 0x00000800u

/* Interrupter 0 register offsets. The runtime space starts with MFINDEX and
 * 0x1C bytes of reserved space, so the first interrupter sits at +0x20. */
#define RT_INTERRUPTER_OFFSET 0x20
#define RT_IMAN 0x00
#define RT_ERSTSZ 0x08
#define RT_ERSTBA 0x10
#define RT_ERDP 0x18

/* TRB types. */
#define TRB_NORMAL 1
#define TRB_SETUP 2
#define TRB_DATA 3
#define TRB_STATUS 4
#define TRB_LINK 6
#define TRB_NOOP 8            /* transfer ring no-op */
#define TRB_NOOP_CMD 23       /* command ring no-op */
#define TRB_ENABLE_SLOT 9
#define TRB_DISABLE_SLOT 10
#define TRB_ADDRESS_DEVICE 11
#define TRB_CONFIGURE_ENDPOINT 12
#define TRB_EVALUATE_CONTEXT 13
#define TRB_RESET_ENDPOINT 14
#define TRB_SET_TR_DEQUEUE 16
#define TRB_TRANSFER_EVENT 32
#define TRB_COMMAND_COMPLETION 33
#define TRB_PORT_STATUS_CHANGE 34

/* Completion codes. */
#define CC_SUCCESS 1
#define CC_SHORT_PACKET 13
#define CC_STALL 6

/* Endpoint types. */
#define EP_TYPE_BULK_OUT 2
#define EP_TYPE_CONTROL 4
#define EP_TYPE_BULK_IN 6
#define EP_TYPE_INTERRUPT_IN 7

#define TRB_CYCLE 0x00000001u
#define TRB_LINK_TC 0x00000002u
#define TRB_IOC 0x00000020u
#define TRB_IDT 0x00000040u
#define TRB_TYPE(type) ((uint32_t)(type) << 10)
#define TRB_DIR_IN 0x00010000u
#define TRB_SETUP_IN (2u << 16)
#define TRB_SETUP_OUT (3u << 16)
#define TRB_SLOT_ID(slot) ((uint32_t)(slot) << 24)
#define TRB_EP_ID(ep) ((uint32_t)(ep) << 16)

struct xhci_trb {
    uint32_t param_lo;
    uint32_t param_hi;
    uint32_t status;
    uint32_t control;
};

struct xhci_ring {
    struct dma_buffer dma;
    uint32_t count;         /* usable TRBs, excluding the link */
    uint32_t index;
    uint8_t cycle;
    bool ready;
};

struct xhci_erst_entry {
    uint64_t base;
    uint32_t size;
    uint32_t reserved;
} __attribute__((packed));

struct xhci_slot {
    bool used;
    uint8_t port;
    uint8_t speed;
    uint8_t max_packet0;
    uint8_t ep_in_id;
    uint8_t ep_out_id;
    uint8_t ep_int_id;
    uint16_t ep_in_max;
    uint16_t ep_out_max;
    uint16_t ep_int_max;
    uint8_t ep_int_interval;
    struct dma_buffer device_ctx;
    struct dma_buffer input_ctx;
    struct xhci_ring ep0;
    struct xhci_ring ep_in;
    struct xhci_ring ep_out;
    struct xhci_ring ep_int;
    struct dma_buffer ep_int_buf;
    uint32_t ep_int_length;
    uint64_t ep_int_tick;
    bool ep_int_pending;
};

static struct {
    bool ready;
    struct xhci_info info;
    void *mmio;
    uint32_t caplen;
    uint32_t db_offset;
    uint32_t rt_offset;
    uint32_t page_size;
    uint32_t context_size;
    struct dma_buffer dcbaa;
    struct dma_buffer scratchpad_array;
    struct dma_buffer scratchpad_pages;
    struct xhci_ring cmd;
    struct dma_buffer event_ring;
    struct dma_buffer erst;
    uint32_t event_index;
    uint8_t event_cycle;
    struct xhci_slot slots[XHCI_MAX_SLOTS];
} hc;

/* --- register access ---------------------------------------------------- */

static inline uint32_t mmio_read32(uint32_t offset)
{
    return *(volatile uint32_t *)((uint8_t *)hc.mmio + offset);
}

static inline void mmio_write32(uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)((uint8_t *)hc.mmio + offset) = value;
}

static inline uint32_t cap_read32(uint32_t offset)
{
    return mmio_read32(offset);
}

static inline void cap_write32(uint32_t offset, uint32_t value)
{
    mmio_write32(offset, value);
}

static inline uint32_t op_read32(uint32_t offset)
{
    return mmio_read32(hc.caplen + offset);
}

static inline void op_write32(uint32_t offset, uint32_t value)
{
    mmio_write32(hc.caplen + offset, value);
}

static inline void op_write64(uint32_t offset, uint64_t value)
{
    op_write32(offset, (uint32_t)value);
    op_write32(offset + 4, (uint32_t)(value >> 32));
}

static inline uint32_t rt_read32(uint32_t offset)
{
    return mmio_read32(hc.rt_offset + offset);
}

static inline void rt_write32(uint32_t offset, uint32_t value)
{
    mmio_write32(hc.rt_offset + offset, value);
}

static inline uint32_t port_read32(uint32_t port)
{
    return op_read32(OP_PORTS + (port - 1) * 0x10);
}

static inline void port_write32(uint32_t port, uint32_t value)
{
    op_write32(OP_PORTS + (port - 1) * 0x10, value);
}

static inline void doorbell(uint32_t index, uint32_t value)
{
    mmio_write32(hc.db_offset + index * 4u, value);
}

/* --- timing ------------------------------------------------------------- */

static void delay_ms(uint32_t ms)
{
    if (ms == 0)
        return;

    if (thread_active() && sched_preempt_allowed()) {
        /* One scheduler tick is 10 ms at the PIT rate. */
        uint64_t ticks = (ms + 9u) / 10u;

        thread_sleep(ticks == 0 ? 1 : ticks);
        return;
    }

    /* A guarded VFS call disables preemption but can still reach a transfer.
     * Sleeping here would block the only runnable thread while the lock keeps
     * the scheduler from switching back, so wait in place instead. */
    for (uint32_t i = 0; i < ms; i++)
        for (uint32_t j = 0; j < 100000u; j++)
            __asm__ volatile("pause");
}

static bool deadline_passed(uint64_t start_ticks, uint32_t timeout_ms)
{
    if (!thread_active())
        return false;

    uint64_t ticks = (timeout_ms + 9u) / 10u;

    return pit_ticks() - start_ticks >= ticks;
}

static void set_stage(uint8_t stage, int status)
{
    hc.info.stage = stage;
    hc.info.last_status = status;
}

/* --- firmware handoff --------------------------------------------------- */

/* xHCI extended capability IDs. */
#define XHCI_XECP_LEGACY_SUPPORT 1u
#define XHCI_XECP_MAX 32u
#define XHCI_XECP_NEXT(cap) (((cap) >> 8) & 0xFFu)

/* USB Legacy Support: bit 16 = BIOS owns the controller, 24 = OS owns it. */
#define XHCI_LEGSUP_BIOS_OWNED (1u << 16)
#define XHCI_LEGSUP_OS_OWNED (1u << 24)
#define XHCI_LEGSUP_SMI_ENABLE 0x0000000Fu
#define XHCI_HANDOFF_TIMEOUT_MS 100u

/*
 * Ask the firmware to release the controller.  A machine whose firmware keeps
 * ownership (some AMD laptops route port status through SMM) still lets the
 * driver continue, but the timeout is recorded so USBINFO can show it: the
 * reset that follows may then be ignored by the hardware, and that is the
 * difference between "no controller" and "controller refused to start".
 */
static int legacy_handoff(uint32_t hccparams1)
{
    uint32_t xecp = (hccparams1 >> 16) & 0xFFFFu;

    if (xecp == 0)
        return XHCI_OK;

    uint64_t base = (uint64_t)hc.caplen + (uint64_t)xecp * 4u;

    for (uint32_t walk = 0; walk < XHCI_XECP_MAX; walk++) {
        if (base + 8u > hc.info.mmio_size || base > 0xFFFFFFFFull)
            return XHCI_OK;

        uint32_t cap = cap_read32((uint32_t)base);
        uint8_t id = (uint8_t)(cap & 0xFFu);

        if (id == XHCI_XECP_LEGACY_SUPPORT) {
            if ((cap & XHCI_LEGSUP_BIOS_OWNED) != 0) {
                cap_write32((uint32_t)base, cap | XHCI_LEGSUP_OS_OWNED);

                uint64_t start = thread_active() ? pit_ticks() : 0;

                for (;;) {
                    if ((cap_read32((uint32_t)base) &
                         XHCI_LEGSUP_BIOS_OWNED) == 0)
                        break;

                    if (thread_active()) {
                        if (deadline_passed(start, XHCI_HANDOFF_TIMEOUT_MS))
                            return XHCI_ETIMEOUT;

                        delay_ms(1);
                    } else {
                        for (uint32_t spin = 0; spin < 2000u; spin++)
                            __asm__ volatile("pause");
                    }
                }
            } else {
                cap_write32((uint32_t)base, cap | XHCI_LEGSUP_OS_OWNED);
            }

            /* Disable the SMI sources the firmware left enabled. */
            uint32_t control = cap_read32((uint32_t)base + 4u);

            cap_write32((uint32_t)base + 4u,
                        control & ~XHCI_LEGSUP_SMI_ENABLE);

            hc.info.legacy_handoff = true;
            return XHCI_OK;
        }

        uint8_t next = XHCI_XECP_NEXT(cap);

        if (next == 0)
            break;

        base += (uint64_t)next * 4u;
    }

    return XHCI_OK;
}

/* --- rings -------------------------------------------------------------- */

static int ring_init(struct xhci_ring *ring, uint32_t trbs)
{
    uint64_t bytes = (uint64_t)(trbs + 1) * sizeof(struct xhci_trb);
    int rc = dma_alloc(bytes, 64, &ring->dma);

    if (rc != DMA_OK)
        return XHCI_ENOMEM;

    ring->count = trbs;
    ring->index = 0;
    ring->cycle = 1;
    ring->ready = true;

    struct xhci_trb *link = (struct xhci_trb *)ring->dma.virt + trbs;

    memset(link, 0, sizeof(*link));
    link->param_lo = (uint32_t)ring->dma.phys;
    link->param_hi = (uint32_t)(ring->dma.phys >> 32);
    link->control = TRB_TYPE(TRB_LINK) | TRB_LINK_TC | TRB_CYCLE;

    return XHCI_OK;
}

static void ring_reset(struct xhci_ring *ring)
{
    struct xhci_trb *trbs = (struct xhci_trb *)ring->dma.virt;

    memset(trbs, 0, (size_t)(ring->count + 1) * sizeof(struct xhci_trb));

    struct xhci_trb *link = trbs + ring->count;

    link->param_lo = (uint32_t)ring->dma.phys;
    link->param_hi = (uint32_t)(ring->dma.phys >> 32);
    link->control = TRB_TYPE(TRB_LINK) | TRB_LINK_TC | TRB_CYCLE;

    ring->index = 0;
    ring->cycle = 1;
}

static struct xhci_trb *ring_push(struct xhci_ring *ring)
{
    struct xhci_trb *trbs = (struct xhci_trb *)ring->dma.virt;

    if (ring->index >= ring->count) {
        ring->index = 0;
        ring->cycle ^= 1u;

        struct xhci_trb *link = trbs + ring->count;

        link->control = TRB_TYPE(TRB_LINK) | TRB_LINK_TC | ring->cycle;
    }

    struct xhci_trb *trb = &trbs[ring->index++];

    memset(trb, 0, sizeof(*trb));
    trb->control = ring->cycle;
    return trb;
}

static uint64_t ring_trb_phys(const struct xhci_ring *ring, uint32_t index)
{
    return ring->dma.phys + (uint64_t)index * sizeof(struct xhci_trb);
}

/* --- events ------------------------------------------------------------- */

static void event_ring_advance(void)
{
    hc.event_index++;

    if (hc.event_index >= XHCI_EVENT_TRBS) {
        hc.event_index = 0;
        hc.event_cycle ^= 1u;
    }

    uint64_t erdp = hc.event_ring.phys +
                    (uint64_t)hc.event_index * sizeof(struct xhci_trb);

    rt_write32(RT_ERDP, (uint32_t)erdp | (1u << 3));
    rt_write32(RT_ERDP + 4, (uint32_t)(erdp >> 32));
}

static bool event_pending(void)
{
    struct xhci_trb *events = (struct xhci_trb *)hc.event_ring.virt;

    return (events[hc.event_index].control & TRB_CYCLE) == hc.event_cycle;
}

static int event_pop(struct xhci_trb *out)
{
    if (!event_pending())
        return XHCI_ENOTREADY;

    struct xhci_trb *events = (struct xhci_trb *)hc.event_ring.virt;

    *out = events[hc.event_index];
    hc.info.events++;
    event_ring_advance();
    return XHCI_OK;
}

static int wait_event(uint32_t type, uint32_t slot, uint32_t endpoint,
                      struct xhci_trb *out, uint32_t timeout_ms)
{
    uint64_t start = thread_active() ? pit_ticks() : 0;
    uint32_t spins = 0;

    for (;;) {
        struct xhci_trb event;

        while (event_pending()) {
            if (event_pop(&event) != XHCI_OK)
                break;

            uint32_t event_type = (event.control >> 10) & 0x3Fu;

            if (event_type == TRB_PORT_STATUS_CHANGE)
                continue;

            if (event_type != type)
                continue;

            if (slot != 0 && ((event.control >> 24) & 0xFFu) != slot)
                continue;

            if (endpoint != 0 && ((event.control >> 16) & 0x1Fu) != endpoint)
                continue;

            *out = event;
            return XHCI_OK;
        }

        if (thread_active()) {
            if (deadline_passed(start, timeout_ms)) {
                hc.info.timeouts++;
                return XHCI_ETIMEOUT;
            }

            delay_ms(1);
        } else {
            if (++spins > timeout_ms * 20000u) {
                hc.info.timeouts++;
                return XHCI_ETIMEOUT;
            }

            __asm__ volatile("pause");
        }
    }
}

/* --- commands ----------------------------------------------------------- */

static int submit_command(struct xhci_trb *event_out, uint32_t *completion)
{
    uint64_t phys = ring_trb_phys(&hc.cmd, hc.cmd.index - 1);

    /* The controller reports the physical address of the command TRB. */
    doorbell(0, 0);
    hc.info.commands++;

    for (uint32_t attempt = 0; attempt < 4; attempt++) {
        struct xhci_trb event;

        int rc = wait_event(TRB_COMMAND_COMPLETION, 0, 0, &event,
                            XHCI_DEFAULT_TIMEOUT_MS);

        if (rc != XHCI_OK)
            return rc;

        if (event.param_lo != (uint32_t)phys ||
            event.param_hi != (uint32_t)(phys >> 32))
            continue;

        uint32_t code = (event.status >> 24) & 0xFFu;

        if (event_out != 0)
            *event_out = event;

        if (completion != 0)
            *completion = code;

        if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
            hc.info.errors++;
            return code == CC_STALL ? XHCI_ESTALL : XHCI_EIO;
        }

        return XHCI_OK;
    }

    hc.info.errors++;
    return XHCI_EIO;
}

static int command_noop(void)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->control |= TRB_TYPE(TRB_NOOP_CMD);
    return submit_command(0, 0);
}

static int command_disable_slot(uint32_t slot)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->control |= TRB_TYPE(TRB_DISABLE_SLOT) | TRB_SLOT_ID(slot);
    return submit_command(0, 0);
}

static int command_address_device(uint32_t slot, uint64_t input_phys)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->param_lo = (uint32_t)input_phys;
    trb->param_hi = (uint32_t)(input_phys >> 32);
    trb->control |= TRB_TYPE(TRB_ADDRESS_DEVICE) | TRB_SLOT_ID(slot);

    return submit_command(0, 0);
}

static int command_configure_endpoint(uint32_t slot, uint64_t input_phys)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->param_lo = (uint32_t)input_phys;
    trb->param_hi = (uint32_t)(input_phys >> 32);
    trb->control |= TRB_TYPE(TRB_CONFIGURE_ENDPOINT) | TRB_SLOT_ID(slot);

    return submit_command(0, 0);
}

static int command_evaluate_context(uint32_t slot, uint64_t input_phys)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->param_lo = (uint32_t)input_phys;
    trb->param_hi = (uint32_t)(input_phys >> 32);
    trb->control |= TRB_TYPE(TRB_EVALUATE_CONTEXT) | TRB_SLOT_ID(slot);

    return submit_command(0, 0);
}

static int command_reset_endpoint(uint32_t slot, uint8_t endpoint_id)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->control |= TRB_TYPE(TRB_RESET_ENDPOINT) | TRB_SLOT_ID(slot) |
                    TRB_EP_ID(endpoint_id);

    return submit_command(0, 0);
}

static int command_set_tr_dequeue(uint32_t slot, uint8_t endpoint_id,
                                  uint64_t dequeue_phys)
{
    struct xhci_trb *trb = ring_push(&hc.cmd);

    trb->param_lo = (uint32_t)dequeue_phys;
    trb->param_hi = (uint32_t)(dequeue_phys >> 32);
    trb->control |= TRB_TYPE(TRB_SET_TR_DEQUEUE) | TRB_SLOT_ID(slot) |
                    TRB_EP_ID(endpoint_id) | (1u << 9);      /* DCS */

    return submit_command(0, 0);
}

/* --- contexts ----------------------------------------------------------- */

static uint32_t *input_control(struct xhci_slot *slot)
{
    return (uint32_t *)slot->input_ctx.virt;
}

static uint32_t *input_slot_context(struct xhci_slot *slot)
{
    return (uint32_t *)((uint8_t *)slot->input_ctx.virt + hc.context_size);
}

static uint32_t *input_ep_context(struct xhci_slot *slot, uint32_t index)
{
    return (uint32_t *)((uint8_t *)slot->input_ctx.virt +
                        hc.context_size * (1u + index));
}

static void input_clear(struct xhci_slot *slot)
{
    memset(slot->input_ctx.virt, 0, slot->input_ctx.size);
}

static void write_ep_context(uint32_t *context, uint8_t type, uint16_t max_packet,
                             uint64_t ring_phys, uint8_t interval)
{
    context[0] = (uint32_t)interval << 16;              /* EP state, interval */
    context[1] = (3u << 1) | ((uint32_t)type << 3) |
                 ((uint32_t)max_packet << 16);          /* CErr, type, MPS */
    context[2] = (uint32_t)(ring_phys & 0xFFFFFFF0u) | 1u;   /* DCS = 1 */
    context[3] = (uint32_t)(ring_phys >> 32);
    context[4] = 8u << 16;                              /* average TRB length */
}

/* --- init --------------------------------------------------------------- */

static int wait_hc_ready(uint32_t timeout_ms)
{
    uint64_t start = thread_active() ? pit_ticks() : 0;
    uint32_t spins = 0;

    for (;;) {
        if ((op_read32(OP_USBSTS) & USBSTS_CNR) == 0)
            return XHCI_OK;

        if (thread_active()) {
            if (deadline_passed(start, timeout_ms))
                return XHCI_ETIMEOUT;

            delay_ms(1);
        } else {
            if (++spins > timeout_ms * 20000u)
                return XHCI_ETIMEOUT;

            __asm__ volatile("pause");
        }
    }
}

static int wait_halt(uint32_t timeout_ms)
{
    uint64_t start = thread_active() ? pit_ticks() : 0;
    uint32_t spins = 0;

    for (;;) {
        if ((op_read32(OP_USBSTS) & USBSTS_HCH) != 0)
            return XHCI_OK;

        if (thread_active()) {
            if (deadline_passed(start, timeout_ms))
                return XHCI_ETIMEOUT;

            delay_ms(1);
        } else {
            if (++spins > timeout_ms * 20000u)
                return XHCI_ETIMEOUT;

            __asm__ volatile("pause");
        }
    }
}

static void free_setup(void)
{
    for (uint32_t i = 0; i < XHCI_MAX_SLOTS; i++) {
        struct xhci_slot *slot = &hc.slots[i];

        if (slot->ep0.dma.in_use)
            dma_free(&slot->ep0.dma);
        if (slot->ep_in.dma.in_use)
            dma_free(&slot->ep_in.dma);
        if (slot->ep_out.dma.in_use)
            dma_free(&slot->ep_out.dma);
        if (slot->ep_int.dma.in_use)
            dma_free(&slot->ep_int.dma);
        if (slot->ep_int_buf.in_use)
            dma_free(&slot->ep_int_buf);
        if (slot->device_ctx.in_use)
            dma_free(&slot->device_ctx);
        if (slot->input_ctx.in_use)
            dma_free(&slot->input_ctx);

        memset(slot, 0, sizeof(*slot));
    }

    if (hc.cmd.dma.in_use)
        dma_free(&hc.cmd.dma);
    if (hc.event_ring.in_use)
        dma_free(&hc.event_ring);
    if (hc.erst.in_use)
        dma_free(&hc.erst);
    if (hc.dcbaa.in_use)
        dma_free(&hc.dcbaa);
    if (hc.scratchpad_array.in_use)
        dma_free(&hc.scratchpad_array);
    if (hc.scratchpad_pages.in_use)
        dma_free(&hc.scratchpad_pages);

    hc.cmd.dma.in_use = false;
    hc.event_ring.in_use = false;
    hc.erst.in_use = false;
    hc.dcbaa.in_use = false;
    hc.scratchpad_array.in_use = false;
    hc.scratchpad_pages.in_use = false;
}

static int controller_start(void)
{
    uint32_t hcsparams1 = cap_read32(CAP_HCSPARAMS1);
    uint32_t hcsparams2 = cap_read32(CAP_HCSPARAMS2);
    uint32_t hccparams1 = cap_read32(CAP_HCCPARAMS1);

    hc.info.max_slots = (hcsparams1 >> 24) & 0xFFu;
    hc.info.max_interrupters = (hcsparams1 >> 8) & 0x7FFu;
    hc.info.max_ports = hcsparams1 & 0xFFu;
    hc.info.address64 = (hccparams1 & 1u) != 0;
    hc.info.context64 = (hccparams1 & 4u) != 0;
    hc.info.port_power_control = (hccparams1 >> 3) & 1u;

    uint32_t scratchpad_hi = (hcsparams2 >> 21) & 0x1Fu;
    uint32_t scratchpad_lo = (hcsparams2 >> 27) & 0x1Fu;

    hc.info.scratchpad_buffers = (scratchpad_hi << 5) | scratchpad_lo;

    hc.context_size = hc.info.context64 ? 64u : 32u;

    if (hc.info.max_slots == 0)
        return XHCI_EIO;

    if (hc.info.max_slots > XHCI_MAX_SLOTS)
        hc.info.max_slots = XHCI_MAX_SLOTS;

    if (hc.info.max_ports > XHCI_MAX_PORTS)
        hc.info.max_ports = XHCI_MAX_PORTS;

    op_write32(OP_CONFIG, hc.info.max_slots);

    hc.page_size = op_read32(OP_PAGESIZE);

    uint64_t dcbaa_size = (uint64_t)(hc.info.max_slots + 1) * 8u;

    if (dma_alloc(dcbaa_size, 64, &hc.dcbaa) != DMA_OK)
        return XHCI_ENOMEM;

    op_write64(OP_DCBAAP, hc.dcbaa.phys);

    if (hc.info.scratchpad_buffers > 0) {
        uint64_t array_size = (uint64_t)hc.info.scratchpad_buffers * 8u;
        uint64_t pages_size = (uint64_t)hc.info.scratchpad_buffers * hc.page_size;

        if (dma_alloc(array_size, 64, &hc.scratchpad_array) != DMA_OK)
            return XHCI_ENOMEM;

        if (dma_alloc(pages_size, hc.page_size, &hc.scratchpad_pages) != DMA_OK)
            return XHCI_ENOMEM;

        uint64_t *array = (uint64_t *)hc.scratchpad_array.virt;

        for (uint32_t i = 0; i < hc.info.scratchpad_buffers; i++)
            array[i] = hc.scratchpad_pages.phys + (uint64_t)i * hc.page_size;

        ((uint64_t *)hc.dcbaa.virt)[0] = hc.scratchpad_array.phys;
    }

    if (ring_init(&hc.cmd, XHCI_RING_TRBS) != XHCI_OK)
        return XHCI_ENOMEM;

    op_write64(OP_CRCR, hc.cmd.dma.phys | 1u);

    if (dma_alloc((uint64_t)XHCI_EVENT_TRBS * sizeof(struct xhci_trb), 64,
                  &hc.event_ring) != DMA_OK)
        return XHCI_ENOMEM;

    if (dma_alloc(sizeof(struct xhci_erst_entry), 64, &hc.erst) != DMA_OK)
        return XHCI_ENOMEM;

    struct xhci_erst_entry *erst = (struct xhci_erst_entry *)hc.erst.virt;

    erst->base = hc.event_ring.phys;
    erst->size = XHCI_EVENT_TRBS;
    erst->reserved = 0;

    hc.event_index = 0;
    hc.event_cycle = 1;

    rt_write32(RT_ERSTSZ, 1);
    rt_write32(RT_ERSTBA, (uint32_t)hc.erst.phys);
    rt_write32(RT_ERSTBA + 4, (uint32_t)(hc.erst.phys >> 32));
    rt_write32(RT_ERDP, (uint32_t)hc.event_ring.phys | (1u << 3));
    rt_write32(RT_ERDP + 4, (uint32_t)(hc.event_ring.phys >> 32));

    /* Interrupts stay masked: the driver polls the event ring. */
    rt_write32(RT_IMAN, rt_read32(RT_IMAN) | (1u << 1));

    op_write32(OP_USBCMD, USBCMD_RS | USBCMD_HSEE);

    for (uint32_t spin = 0; spin < 100000u; spin++) {
        if ((op_read32(OP_USBSTS) & USBSTS_HCH) == 0)
            return XHCI_OK;

        __asm__ volatile("pause");
    }

    return XHCI_ETIMEOUT;
}

static const struct pci_device *find_controller(void)
{
    const struct pci_table *table = pci_devices();

    for (uint32_t i = 0; i < table->count; i++) {
        const struct pci_device *dev = &table->devices[i];

        if (dev->class_code == PCI_CLASS_SERIAL_BUS &&
            dev->subclass == PCI_SUBCLASS_USB &&
            dev->prog_if == PCI_USB_PROG_IF_XHCI)
            return dev;
    }

    return 0;
}

int xhci_init(void)
{
    memset(&hc, 0, sizeof(hc));

    if (!pci_ready())
        return XHCI_ENOTREADY;

    const struct pci_device *dev = find_controller();

    if (dev == 0)
        return XHCI_ENODEV;

    struct pci_bar bar;

    if (pci_bar_probe(pci_bus(), dev->address, 0, &bar) != 0 || bar.is_io ||
        bar.size == 0)
        return XHCI_ENODEV;

    /* Firmware that leaves the BAR unassigned gives us no registers to talk
     * to; probing physical address zero would only corrupt the IVT. */
    if (bar.address == 0)
        return XHCI_ENODEV;

    hc.info.bus = dev->address.bus;
    hc.info.device = dev->address.device;
    hc.info.function = dev->address.function;
    hc.info.vendor_id = dev->vendor_id;
    hc.info.device_id = dev->device_id;
    hc.info.mmio_phys = bar.address;
    hc.info.mmio_size = bar.size;

    pci_enable_device(pci_bus(), dev);

    /*
     * A function left in D3 by firmware answers every memory read with ones,
     * which looks exactly like a broken BAR.  D0 is restored before the first
     * register read, and memory decoding is enabled above.
     */
    pci_set_power_d0(pci_bus(), dev->address);

    void *mmio = 0;

    if (vmm_map_mmio(bar.address, bar.size, &mmio) != VMM_OK)
        return XHCI_ENOMEM;

    hc.mmio = mmio;

    uint32_t caplen_and_version = cap_read32(CAP_CAPLENGTH);

    hc.caplen = caplen_and_version & 0xFFu;
    hc.info.version_major = (uint8_t)((caplen_and_version >> 24) & 0xFFu);
    hc.info.version_minor = (uint8_t)((caplen_and_version >> 16) & 0xFFu);

    hc.db_offset = cap_read32(CAP_DBOFF) & 0xFFFFFFFCu;
    hc.rt_offset = (cap_read32(CAP_RTSOFF) & 0xFFFFFFE0u) +
                   RT_INTERRUPTER_OFFSET;

    /*
     * Validate the register block against the BAR size before touching it:
     * an unassigned or mis-decoded BAR reads as all ones, and every offset
     * derived from that would walk outside the mapping.
     */
    bool caps_ok = hc.caplen >= 0x20u && hc.caplen <= 0x100u &&
                   (uint64_t)hc.caplen + 0x400u <= bar.size &&
                   hc.db_offset >= hc.caplen &&
                   (uint64_t)hc.db_offset + 4u <= bar.size &&
                   hc.rt_offset >= hc.caplen &&
                   (uint64_t)hc.rt_offset + 0x20u <= bar.size;

    if (!caps_ok) {
        set_stage(XHCI_STAGE_CAPS, XHCI_EIO);
        hc.mmio = 0;
        return XHCI_EIO;
    }

    set_stage(XHCI_STAGE_BAR, XHCI_OK);
    set_stage(XHCI_STAGE_POWER, XHCI_OK);

    int rc = legacy_handoff(cap_read32(CAP_HCCPARAMS1));

    set_stage(XHCI_STAGE_HANDOFF, rc);

    if (rc != XHCI_OK) {
        /* The firmware refused to let go; the reset below usually fails too,
         * so stop here with the reason on record. */
        hc.mmio = 0;
        return rc;
    }

    set_stage(XHCI_STAGE_CAPS, XHCI_OK);

    /*
     * HCRST is only defined while the controller is halted: clear Run/Stop,
     * wait for HCH, and only then request the reset.  Writing HCRST while the
     * controller is still running is ignored by real hardware.
     */
    op_write32(OP_USBCMD, 0);

    rc = wait_halt(XHCI_RESET_TIMEOUT_MS);

    hc.info.halt_wait = rc == XHCI_OK;
    set_stage(XHCI_STAGE_HALT, rc);

    if (rc != XHCI_OK) {
        hc.mmio = 0;
        return rc;
    }

    op_write32(OP_USBCMD, USBCMD_HCRST);

    rc = wait_hc_ready(XHCI_RESET_TIMEOUT_MS);

    if (rc != XHCI_OK) {
        set_stage(XHCI_STAGE_RESET, rc);
        hc.mmio = 0;
        return rc;
    }

    set_stage(XHCI_STAGE_RESET, XHCI_OK);

    rc = controller_start();

    if (rc != XHCI_OK) {
        set_stage(XHCI_STAGE_RINGS, rc);
        free_setup();
        hc.mmio = 0;
        return rc;
    }

    if (hc.info.port_power_control) {
        for (uint32_t port = 1; port <= hc.info.max_ports; port++) {
            uint32_t portsc = port_read32(port);

            if ((portsc & XHCI_PORTSC_PP) == 0)
                port_write32(port, portsc | XHCI_PORTSC_PP);
        }
    }

    hc.ready = true;
    hc.info.present = true;
    hc.info.running = true;

    set_stage(XHCI_STAGE_START, XHCI_OK);

    rc = command_noop();

    if (rc != XHCI_OK) {
        set_stage(XHCI_STAGE_COMMAND, rc);
        hc.ready = false;
        hc.info.running = false;
        free_setup();
        hc.mmio = 0;
        return rc;
    }

    set_stage(XHCI_STAGE_READY, XHCI_OK);
    return XHCI_OK;
}

bool xhci_ready(void)
{
    return hc.ready;
}

const struct xhci_info *xhci_info(void)
{
    return &hc.info;
}

uint32_t xhci_port_count(void)
{
    return hc.ready ? hc.info.max_ports : 0;
}

/* --- ports -------------------------------------------------------------- */

int xhci_port_status(uint32_t port, struct xhci_port *out)
{
    if (!hc.ready || port == 0 || port > hc.info.max_ports)
        return XHCI_EINVAL;

    uint32_t portsc = port_read32(port);

    out->index = port;
    out->portsc = portsc;
    out->connected = (portsc & XHCI_PORTSC_CCS) != 0;
    out->enabled = (portsc & XHCI_PORTSC_PED) != 0;
    out->powered = (portsc & XHCI_PORTSC_PP) != 0;
    out->speed = (uint8_t)((portsc & XHCI_PORTSC_SPEED_MASK) >>
                           XHCI_PORTSC_SPEED_SHIFT);
    out->changed = (portsc & (XHCI_PORTSC_CSC | XHCI_PORTSC_PRC |
                              XHCI_PORTSC_PLC)) != 0;

    return XHCI_OK;
}

void xhci_port_clear_changes(uint32_t port)
{
    if (!hc.ready || port == 0 || port > hc.info.max_ports)
        return;

    uint32_t portsc = port_read32(port);

    /* Write-one-to-clear, keeping the read/write bits intact. */
    port_write32(port, (portsc & ~XHCI_PORTSC_WRITE_CLEAR) |
                           XHCI_PORTSC_WRITE_CLEAR);
}

int xhci_port_reset(uint32_t port, uint8_t *speed)
{
    if (!hc.ready || port == 0 || port > hc.info.max_ports)
        return XHCI_EINVAL;

    uint32_t portsc = port_read32(port);

    if ((portsc & XHCI_PORTSC_CCS) == 0)
        return XHCI_ENODEV;

    xhci_port_clear_changes(port);

    portsc = port_read32(port);
    port_write32(port, portsc | XHCI_PORTSC_PR);

    uint64_t start = thread_active() ? pit_ticks() : 0;
    uint32_t spins = 0;

    for (;;) {
        portsc = port_read32(port);

        /* The reset completes when PR clears and PRC is set; USB2 ports also
         * come back enabled. */
        if ((portsc & XHCI_PORTSC_PR) == 0 &&
            (portsc & (XHCI_PORTSC_PRC | XHCI_PORTSC_CCS)) ==
                (XHCI_PORTSC_PRC | XHCI_PORTSC_CCS))
            break;

        if (thread_active()) {
            if (deadline_passed(start, XHCI_DEFAULT_TIMEOUT_MS)) {
                hc.info.timeouts++;
                return XHCI_ETIMEOUT;
            }

            delay_ms(1);
        } else {
            if (++spins > 20000000u) {
                hc.info.timeouts++;
                return XHCI_ETIMEOUT;
            }

            __asm__ volatile("pause");
        }
    }

    uint8_t port_speed = (uint8_t)((portsc & XHCI_PORTSC_SPEED_MASK) >>
                                   XHCI_PORTSC_SPEED_SHIFT);

    xhci_port_clear_changes(port);

    if (speed != 0)
        *speed = port_speed;

    if ((port_read32(port) & XHCI_PORTSC_PED) == 0)
        return XHCI_ENOTREADY;

    return XHCI_OK;
}

/* --- slots -------------------------------------------------------------- */

static struct xhci_slot *slot_for(uint32_t slot_id)
{
    if (slot_id == 0 || slot_id > hc.info.max_slots)
        return 0;

    return &hc.slots[slot_id - 1];
}

int xhci_slot_enable(uint32_t *slot)
{
    if (!hc.ready || slot == 0)
        return XHCI_EINVAL;

    /* Find a free bookkeeping slot first: a controller slot without a place to
     * keep its rings is useless. */
    uint32_t index = XHCI_MAX_SLOTS;

    for (uint32_t i = 0; i < hc.info.max_slots; i++) {
        if (!hc.slots[i].used) {
            index = i;
            break;
        }
    }

    if (index == XHCI_MAX_SLOTS)
        return XHCI_EFULL;

    struct xhci_trb *trb = ring_push(&hc.cmd);
    struct xhci_trb event;
    uint32_t code;

    trb->control |= TRB_TYPE(TRB_ENABLE_SLOT);

    int rc = submit_command(&event, &code);

    if (rc != XHCI_OK)
        return rc;

    uint32_t slot_id = (event.control >> 24) & 0xFFu;

    if (slot_id == 0 || slot_id > hc.info.max_slots) {
        hc.info.errors++;
        return XHCI_EIO;
    }

    memset(&hc.slots[index], 0, sizeof(hc.slots[index]));
    *slot = slot_id;

    return XHCI_OK;
}

int xhci_slot_disable(uint32_t slot)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0)
        return XHCI_EINVAL;

    int rc = command_disable_slot(slot);

    if (state->ep0.dma.in_use)
        dma_free(&state->ep0.dma);
    if (state->ep_in.dma.in_use)
        dma_free(&state->ep_in.dma);
    if (state->ep_out.dma.in_use)
        dma_free(&state->ep_out.dma);
    if (state->ep_int.dma.in_use)
        dma_free(&state->ep_int.dma);
    if (state->ep_int_buf.in_use)
        dma_free(&state->ep_int_buf);
    if (state->device_ctx.in_use)
        dma_free(&state->device_ctx);
    if (state->input_ctx.in_use)
        dma_free(&state->input_ctx);

    memset(state, 0, sizeof(*state));

    ((uint64_t *)hc.dcbaa.virt)[slot] = 0;

    return rc;
}

uint8_t xhci_default_ep0_packet(uint8_t speed)
{
    /* Returned as a power of two, the form the slot context wants. */
    switch (speed) {
    case USB_SPEED_SUPER:
        return 9;       /* 512 bytes */
    case USB_SPEED_HIGH:
        return 6;       /* 64 bytes */
    default:
        return 3;       /* 8 bytes: correct for low speed, safe for full speed */
    }
}

int xhci_address_device(uint32_t slot, uint8_t port, uint8_t speed,
                        uint8_t max_packet0)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0)
        return XHCI_EINVAL;

    if (dma_alloc((uint64_t)hc.context_size * 32u, 64, &state->device_ctx) != DMA_OK)
        return XHCI_ENOMEM;

    if (dma_alloc((uint64_t)hc.context_size * 33u, 64, &state->input_ctx) != DMA_OK)
        return XHCI_ENOMEM;

    if (ring_init(&state->ep0, XHCI_RING_TRBS) != XHCI_OK)
        return XHCI_ENOMEM;

    state->port = port;
    state->speed = speed;
    state->max_packet0 = max_packet0;
    state->used = true;

    ((uint64_t *)hc.dcbaa.virt)[slot] = state->device_ctx.phys;

    input_clear(state);

    uint32_t *control = input_control(state);
    uint32_t *slot_context = input_slot_context(state);
    uint32_t *ep0 = input_ep_context(state, 1);

    control[1] = 0x3u;      /* add slot context and endpoint 0 */

    slot_context[0] = ((uint32_t)speed << 20) | (1u << 27);
    slot_context[1] = (uint32_t)port << 16;

    write_ep_context(ep0, EP_TYPE_CONTROL,
                     (uint16_t)(1u << max_packet0), state->ep0.dma.phys, 0);

    int rc = command_address_device(slot, state->input_ctx.phys);

    if (rc != XHCI_OK) {
        hc.info.errors++;
        state->used = false;
        return rc;
    }

    return XHCI_OK;
}

int xhci_update_ep0_packet(uint32_t slot, uint8_t max_packet0)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0 || !state->used)
        return XHCI_EINVAL;

    state->max_packet0 = max_packet0;

    input_clear(state);

    uint32_t *control = input_control(state);
    uint32_t *slot_context = input_slot_context(state);

    control[1] = 0x3u;

    slot_context[0] = ((uint32_t)state->speed << 20) | (1u << 27);
    slot_context[1] = (uint32_t)state->port << 16;

    write_ep_context(input_ep_context(state, 1), EP_TYPE_CONTROL,
                     (uint16_t)(1u << max_packet0), state->ep0.dma.phys, 0);

    return command_evaluate_context(slot, state->input_ctx.phys);
}

int xhci_ep_configure(uint32_t slot, const struct usb_endpoint_info *in,
                      const struct usb_endpoint_info *out,
                      const struct usb_endpoint_info *interrupt_in,
                      uint8_t *in_id, uint8_t *out_id)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0 || !state->used)
        return XHCI_EINVAL;

    input_clear(state);

    uint32_t *control = input_control(state);
    uint32_t *slot_context = input_slot_context(state);
    uint32_t entries = 1;

    control[1] = 0x1u;      /* slot context */

    if (in != 0) {
        uint8_t number = in->address & USB_EP_NUMBER_MASK;
        uint8_t dci = (uint8_t)(number * 2u + 1u);

        if (ring_init(&state->ep_in, XHCI_RING_TRBS) != XHCI_OK)
            return XHCI_ENOMEM;

        write_ep_context(input_ep_context(state, dci), EP_TYPE_BULK_IN,
                         in->max_packet, state->ep_in.dma.phys, 0);

        control[1] |= 1u << dci;
        state->ep_in_id = dci;
        state->ep_in_max = in->max_packet;
        entries++;
    }

    if (out != 0) {
        uint8_t number = out->address & USB_EP_NUMBER_MASK;
        uint8_t dci = (uint8_t)(number * 2u);

        if (ring_init(&state->ep_out, XHCI_RING_TRBS) != XHCI_OK)
            return XHCI_ENOMEM;

        write_ep_context(input_ep_context(state, dci), EP_TYPE_BULK_OUT,
                         out->max_packet, state->ep_out.dma.phys, 0);

        control[1] |= 1u << dci;
        state->ep_out_id = dci;
        state->ep_out_max = out->max_packet;
        entries++;
    }

    if (interrupt_in != 0) {
        uint8_t number = interrupt_in->address & USB_EP_NUMBER_MASK;
        uint8_t dci = (uint8_t)(number * 2u + 1u);

        if (ring_init(&state->ep_int, XHCI_RING_TRBS) != XHCI_OK)
            return XHCI_ENOMEM;

        uint8_t interval = interrupt_in->interval;

        /* High/super speed encode 2^(bInterval-1); full/low speed use the
         * frame count directly. */
        if ((state->speed == USB_SPEED_HIGH ||
             state->speed == USB_SPEED_SUPER) && interval > 0)
            interval--;

        write_ep_context(input_ep_context(state, dci), EP_TYPE_INTERRUPT_IN,
                         interrupt_in->max_packet, state->ep_int.dma.phys,
                         interval);

        control[1] |= 1u << dci;
        state->ep_int_id = dci;
        state->ep_int_max = interrupt_in->max_packet;
        state->ep_int_interval = interrupt_in->interval;
        entries++;
    }

    slot_context[0] = ((uint32_t)state->speed << 20) | (entries << 27);
    slot_context[1] = (uint32_t)state->port << 16;

    int rc = command_configure_endpoint(slot, state->input_ctx.phys);

    if (rc != XHCI_OK)
        hc.info.errors++;

    if (in_id != 0)
        *in_id = state->ep_in_id;

    if (out_id != 0)
        *out_id = state->ep_out_id;

    return rc;
}

/* --- transfers ---------------------------------------------------------- */

static int wait_transfer(struct xhci_slot *state, uint8_t endpoint_id,
                         uint64_t trb_phys, uint32_t requested,
                         uint32_t *transferred, uint32_t timeout_ms)
{
    uint32_t slot_id = 0;

    for (uint32_t i = 0; i < hc.info.max_slots; i++) {
        if (&hc.slots[i] == state) {
            slot_id = i + 1;
            break;
        }
    }

    struct xhci_trb event;

    int rc = wait_event(TRB_TRANSFER_EVENT, slot_id, endpoint_id, &event,
                        timeout_ms);

    if (rc != XHCI_OK)
        return rc;

    hc.info.transfers++;

    uint32_t code = (event.status >> 24) & 0xFFu;
    uint32_t residue = event.status & 0xFFFFFFu;

    if (transferred != 0)
        *transferred = residue <= requested ? requested - residue : 0;

    if (event.param_lo != (uint32_t)trb_phys ||
        event.param_hi != (uint32_t)(trb_phys >> 32)) {
        /* The event belongs to an older TRB on this endpoint. */
        return XHCI_EIO;
    }

    switch (code) {
    case CC_SUCCESS:
    case CC_SHORT_PACKET:
        return XHCI_OK;
    case CC_STALL:
        hc.info.errors++;
        return XHCI_ESTALL;
    default:
        hc.info.errors++;
        return XHCI_EIO;
    }
}

int xhci_control(uint32_t slot, uint8_t request_type, uint8_t request,
                 uint16_t value, uint16_t index, void *data, uint16_t length,
                 uint32_t *transferred)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0 || !state->used)
        return XHCI_EINVAL;

    if (transferred != 0)
        *transferred = 0;

    bool data_in = (request_type & USB_REQ_DIR_IN) != 0;
    struct dma_buffer buffer;

    memset(&buffer, 0, sizeof(buffer));

    if (length > 0) {
        if (dma_alloc(length, 64, &buffer) != DMA_OK)
            return XHCI_ENOMEM;

        if (!data_in && data != 0)
            memcpy(buffer.virt, data, length);
    }

    struct xhci_trb *setup = ring_push(&state->ep0);

    setup->param_lo = (uint32_t)request_type | ((uint32_t)request << 8) |
                      ((uint32_t)value << 16);
    setup->param_hi = (uint32_t)index | ((uint32_t)length << 16);
    setup->status = 8;      /* the setup packet is always 8 bytes */
    setup->control |= TRB_TYPE(TRB_SETUP) | TRB_IDT;

    if (length > 0)
        setup->control |= data_in ? TRB_SETUP_IN : TRB_SETUP_OUT;

    if (length > 0) {
        struct xhci_trb *data_trb = ring_push(&state->ep0);

        data_trb->param_lo = (uint32_t)buffer.phys;
        data_trb->param_hi = (uint32_t)(buffer.phys >> 32);
        data_trb->status = length;
        data_trb->control |= TRB_TYPE(TRB_DATA) | (data_in ? TRB_DIR_IN : 0);
    }

    /* The status stage runs in the opposite direction of the data stage. */
    struct xhci_trb *status = ring_push(&state->ep0);

    status->control |= TRB_TYPE(TRB_STATUS) | TRB_IOC |
                       (data_in ? 0 : TRB_DIR_IN);

    uint64_t status_phys = ring_trb_phys(&state->ep0, state->ep0.index - 1);

    doorbell(slot, 1);

    uint32_t moved = 0;

    int rc = wait_transfer(state, 1, status_phys, length, &moved,
                           XHCI_DEFAULT_TIMEOUT_MS);

    if (rc == XHCI_OK) {
        if (data_in && data != 0 && moved > 0)
            memcpy(data, buffer.virt, moved);

        if (transferred != 0)
            *transferred = moved;
    }

    if (buffer.in_use)
        dma_free(&buffer);

    return rc;
}

int xhci_bulk(uint32_t slot, uint8_t endpoint_id, void *data, uint32_t length,
              uint32_t *transferred)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0 || !state->used || length == 0)
        return XHCI_EINVAL;

    bool data_in = (endpoint_id & 1u) != 0;
    struct xhci_ring *ring = data_in ? &state->ep_in : &state->ep_out;

    if (!ring->ready)
        return XHCI_EINVAL;

    if (transferred != 0)
        *transferred = 0;

    struct dma_buffer buffer;

    memset(&buffer, 0, sizeof(buffer));

    if (dma_alloc(length, 64, &buffer) != DMA_OK)
        return XHCI_ENOMEM;

    if (!data_in)
        memcpy(buffer.virt, data, length);

    struct xhci_trb *trb = ring_push(ring);

    trb->param_lo = (uint32_t)buffer.phys;
    trb->param_hi = (uint32_t)(buffer.phys >> 32);
    trb->status = length;
    trb->control |= TRB_TYPE(TRB_NORMAL) | TRB_IOC | (data_in ? TRB_DIR_IN : 0);

    uint64_t trb_phys = ring_trb_phys(ring, ring->index - 1);

    doorbell(slot, endpoint_id);

    uint32_t moved = 0;

    int rc = wait_transfer(state, endpoint_id, trb_phys, length, &moved,
                           XHCI_DEFAULT_TIMEOUT_MS);

    if (rc == XHCI_OK && data_in && moved > 0)
        memcpy(data, buffer.virt, moved);

    if (transferred != 0)
        *transferred = moved;

    dma_free(&buffer);

    return rc;
}

int xhci_interrupt_poll(uint32_t slot, uint8_t endpoint_id, void *data,
                        uint32_t length, uint32_t *transferred)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0 || !state->used || endpoint_id != state->ep_int_id ||
        length == 0 || length > state->ep_int_max)
        return XHCI_EINVAL;

    if (transferred != 0)
        *transferred = 0;

    if (!state->ep_int_pending) {
        if (!state->ep_int_buf.in_use) {
            if (dma_alloc(length, 64, &state->ep_int_buf) != DMA_OK)
                return XHCI_ENOMEM;
            state->ep_int_length = length;
        }

        struct xhci_trb *trb = ring_push(&state->ep_int);

        trb->param_lo = (uint32_t)state->ep_int_buf.phys;
        trb->param_hi = (uint32_t)(state->ep_int_buf.phys >> 32);
        trb->status = length;
        trb->control |= TRB_TYPE(TRB_NORMAL) | TRB_IOC | TRB_DIR_IN;

        doorbell(slot, endpoint_id);
        state->ep_int_pending = true;
        state->ep_int_tick = pit_ticks();
        return 0;
    }

    /* Recover if another transfer path discarded our completion event. */
    if (pit_ticks() - state->ep_int_tick > 2000) {
        (void)xhci_endpoint_reset(slot, endpoint_id);
        state->ep_int_pending = false;
        return 0;
    }

    while (event_pending()) {
        struct xhci_trb event;

        if (event_pop(&event) != XHCI_OK)
            break;

        uint32_t event_type = (event.control >> 10) & 0x3Fu;

        if (event_type != TRB_TRANSFER_EVENT)
            continue;

        if (((event.control >> 24) & 0xFFu) != slot ||
            ((event.control >> 16) & 0x1Fu) != endpoint_id)
            continue;

        state->ep_int_pending = false;
        hc.info.transfers++;

        uint32_t code = (event.status >> 24) & 0xFFu;
        uint32_t residue = event.status & 0xFFFFFFu;
        uint32_t moved = residue <= length ? length - residue : 0;

        if (transferred != 0)
            *transferred = moved;

        if (code == CC_STALL) {
            hc.info.errors++;
            return XHCI_ESTALL;
        }

        if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
            hc.info.errors++;
            return XHCI_EIO;
        }

        if (moved > 0)
            memcpy(data, state->ep_int_buf.virt, moved);

        return 1;
    }

    return 0;
}

int xhci_endpoint_reset(uint32_t slot, uint8_t endpoint_id)
{
    if (!hc.ready)
        return XHCI_EINVAL;

    struct xhci_slot *state = slot_for(slot);

    if (state == 0 || !state->used)
        return XHCI_EINVAL;

    struct xhci_ring *ring = 0;

    if (endpoint_id == 1)
        ring = &state->ep0;
    else if (endpoint_id == state->ep_in_id)
        ring = &state->ep_in;
    else if (endpoint_id == state->ep_out_id)
        ring = &state->ep_out;
    else if (endpoint_id == state->ep_int_id)
        ring = &state->ep_int;

    if (ring == 0)
        return XHCI_EINVAL;

    int rc = command_reset_endpoint(slot, endpoint_id);

    if (rc != XHCI_OK)
        return rc;

    ring_reset(ring);

    return command_set_tr_dequeue(slot, endpoint_id, ring->dma.phys | 1u);
}

const char *xhci_status_string(int status)
{
    switch (status) {
    case XHCI_OK: return "ok";
    case XHCI_EINVAL: return "invalid argument";
    case XHCI_ENODEV: return "no xHCI controller";
    case XHCI_ENOMEM: return "out of DMA memory";
    case XHCI_ETIMEOUT: return "controller timed out";
    case XHCI_EIO: return "controller error";
    case XHCI_ESTALL: return "endpoint stalled";
    case XHCI_ENOTREADY: return "controller not ready";
    case XHCI_EFULL: return "no free slot";
    case XHCI_EBUSY: return "controller busy";
    default: return "unknown error";
    }
}

const char *xhci_stage_string(uint8_t stage)
{
    switch (stage) {
    case XHCI_STAGE_NONE:    return "not started";
    case XHCI_STAGE_BAR:     return "bar mapped";
    case XHCI_STAGE_POWER:   return "pci D0";
    case XHCI_STAGE_CAPS:    return "capabilities";
    case XHCI_STAGE_HANDOFF: return "firmware handoff";
    case XHCI_STAGE_HALT:    return "halt";
    case XHCI_STAGE_RESET:   return "reset";
    case XHCI_STAGE_RINGS:   return "rings";
    case XHCI_STAGE_START:   return "start";
    case XHCI_STAGE_COMMAND: return "command ring";
    case XHCI_STAGE_READY:   return "ready";
    default:                 return "unknown";
    }
}

void xhci_dump_registers(void)
{
    if (hc.mmio == 0)
        return;

    kprintf("  Stage    %s (%s)\n", xhci_stage_string(hc.info.stage),
            xhci_status_string(hc.info.last_status));
    kprintf("  USBCMD   %08x\n", op_read32(OP_USBCMD));
    kprintf("  USBSTS   %08x\n", op_read32(OP_USBSTS));
    kprintf("  CONFIG   %08x\n", op_read32(OP_CONFIG));
    kprintf("  DCBAAP   %08x%08x\n", op_read32(OP_DCBAAP + 4),
            op_read32(OP_DCBAAP));
    kprintf("  CRCR     %08x%08x\n", op_read32(OP_CRCR + 4), op_read32(OP_CRCR));
    kprintf("  ERDP     %08x%08x\n", rt_read32(RT_ERDP + 4), rt_read32(RT_ERDP));

    for (uint32_t port = 1; port <= hc.info.max_ports; port++)
        kprintf("  PORT%u    %08x\n", (unsigned)port, port_read32(port));
}
