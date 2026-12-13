/*
 * PCI configuration space access for x86_64 (legacy CAM mechanism).
 */

#include <io.h>
#include <pci_io.h>

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static struct pci_table table;
static bool ready;

static uint32_t cam_read32(void *ctx, struct pci_address address, uint8_t offset)
{
    (void)ctx;

    outl(PCI_CONFIG_ADDRESS, pci_config_address(address, offset));
    return inl(PCI_CONFIG_DATA);
}

static void cam_write32(void *ctx, struct pci_address address, uint8_t offset,
                        uint32_t value)
{
    (void)ctx;

    outl(PCI_CONFIG_ADDRESS, pci_config_address(address, offset));
    outl(PCI_CONFIG_DATA, value);
}

static const struct pci_bus_ops cam_ops = {
    .read32 = cam_read32,
    .write32 = cam_write32,
    .ctx = 0,
};

int pci_probe(void)
{
    int count = pci_enumerate(&cam_ops, &table);

    ready = count > 0;
    return count;
}

bool pci_ready(void)
{
    return ready;
}

const struct pci_table *pci_devices(void)
{
    return &table;
}

const struct pci_bus_ops *pci_bus(void)
{
    return &cam_ops;
}
