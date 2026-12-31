#ifndef PAVANOS_POWER_H
#define PAVANOS_POWER_H

#include <stdbool.h>
#include <stdint.h>

/*
 * System power transitions.
 *
 * PavanOS only powers off or resets through firmware information it has
 * validated: the FADT's PM1 control block for ACPI S5 and the FADT's reset
 * register for a reset.  When that information is missing or unusable the
 * kernel halts the CPU and says so; it never writes to a guessed port and it
 * never claims a power-off that did not happen.
 */

/* 1 when the FADT describes a PM1 control block we can write S5 to. */
bool power_can_power_off(void);

/* 1 when the FADT reset register is present and supported. */
bool power_can_reset(void);

/* Human-readable description of the shutdown path, for diagnostics. */
const char *power_shutdown_method(void);
const char *power_reset_method(void);

/*
 * Terminate user processes, unmount the file system and quiesce devices.
 * Returns the number of user processes that were terminated.  Safe to call
 * from the shell; does not disable interrupts.
 */
int power_prepare(void);

/* Never returns: request ACPI S5, or halt if that is unavailable. */
void power_shutdown(void) __attribute__((noreturn));

/* Never returns: request a platform reset, or halt if that is unavailable. */
void power_reboot(void) __attribute__((noreturn));

/* Never returns: disable interrupts and halt the CPU. */
void power_halt(void) __attribute__((noreturn));

/* Reset without an ACPI reset register: the chipset reset control port. */
bool power_pci_reset(void);

#endif
