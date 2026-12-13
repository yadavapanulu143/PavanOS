#ifndef PAVANOS_PCI_IO_H
#define PAVANOS_PCI_IO_H

#include <pci.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * x86_64 PCI access through the legacy 0xCF8/0xCFC configuration mechanism.
 * QEMU's i440fx machine has no MMCONFIG/ECAM window, and CAM works on every
 * PC, so the kernel uses it unconditionally and reports the mechanism in the
 * diagnostics.
 */

int pci_probe(void);
bool pci_ready(void);
const struct pci_table *pci_devices(void);
const struct pci_bus_ops *pci_bus(void);

#endif
