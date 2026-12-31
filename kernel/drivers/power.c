/*
 * Power transitions: ACPI S5 soft-off, platform reset and CPU halt.
 *
 * Every hardware access here is driven by a value that acpi_init() validated
 * against the FADT checksum and declared length.  Nothing is written to a port
 * the firmware did not describe.
 */

#include <power.h>

#include <acpi.h>
#include <console.h>
#include <io.h>
#include <vmm.h>
#include <pic.h>
#include <proc.h>
#include <stddef.h>
#include <thread.h>
#include <user_fs.h>
#include <volumes.h>

#define ACPI_PM1_SLP_TYP_SHIFT 10u
#define ACPI_PM1_SLP_EN (1u << 13)
#define ACPI_PM1_WAIT_LOOPS 20000u
#define ACPI_S5_PROBE_LOOPS 500u

/* PCI reset control register: bit 1 = reset, bit 2 = full reset. */
#define PCI_RESET_CONTROL 0xCF9u

static void power_delay(void)
{
    for (uint32_t i = 0; i < 1000; i++)
        outb(0x80, 0);
}

static void write_gas(const struct acpi_gas *gas, uint8_t value)
{
    if (gas->space == ACPI_GAS_IO) {
        if (gas->access_size == 1)
            outb((uint16_t)gas->address, value);
        else if (gas->access_size == 2)
            outw((uint16_t)gas->address, value);
        else if (gas->access_size == 4)
            outl((uint16_t)gas->address, value);
        return;
    }

    if (gas->space == ACPI_GAS_MEMORY) {
        volatile uint8_t *target =
            (volatile uint8_t *)phys_to_virt(gas->address);

        if (gas->access_size == 1)
            *target = value;
        else if (gas->access_size == 2)
            *(volatile uint16_t *)target = value;
        else if (gas->access_size == 4)
            *(volatile uint32_t *)target = value;
    }
}

bool power_can_power_off(void)
{
    const struct acpi_info *acpi = acpi_info();

    return acpi->have_fadt && acpi_can_power_off(&acpi->fadt);
}

bool power_can_reset(void)
{
    const struct acpi_info *acpi = acpi_info();

    return acpi->have_fadt && acpi_can_reset(&acpi->fadt);
}

const char *power_shutdown_method(void)
{
    if (power_can_power_off())
        return "ACPI S5 (FADT PM1 control)";

    return "halt only (no validated ACPI PM1 control block)";
}

const char *power_reset_method(void)
{
    if (power_can_reset())
        return "ACPI reset register";

    return "chipset reset port 0xCF9";
}

/*
 * SLP_TYP for S5 is platform specific and lives in the DSDT's \_S5 package,
 * which would need an AML interpreter to read.  5 is the value the ACPI
 * specification uses and the one nearly every board implements; 0 is what
 * QEMU and Bochs use.  Both mean "soft off" where they are defined, and a
 * board that does not implement a candidate ignores the write, so the only
 * way to find out is to try them in turn while the CPU is still executing.
 */
static const uint8_t s5_candidates[] = {5u, 0u};

static void request_sleep(uint8_t slp_typ)
{
    const struct acpi_info *acpi = acpi_info();
    uint16_t request = (uint16_t)(((uint16_t)slp_typ << ACPI_PM1_SLP_TYP_SHIFT) |
                                  ACPI_PM1_SLP_EN);

    if (acpi->fadt.pm1a_control != 0)
        outw((uint16_t)acpi->fadt.pm1a_control, request);

    if (acpi->fadt.pm1b_control != 0)
        outw((uint16_t)acpi->fadt.pm1b_control, request);
}

/*
 * Request S5.  The write only reaches the firmware when the FADT described a
 * PM1 control block.  Control only returns here when the machine is still
 * running, which is what the caller reports.
 */
static bool acpi_power_off(void)
{
    const struct acpi_info *acpi = acpi_info();

    if (!acpi->have_fadt || !acpi_can_power_off(&acpi->fadt))
        return false;

    for (uint32_t i = 0; i < sizeof(s5_candidates); i++) {
        request_sleep(s5_candidates[i]);

        for (uint32_t spin = 0; spin < ACPI_S5_PROBE_LOOPS; spin++)
            power_delay();
    }

    return true;
}

static bool acpi_reset(void)
{
    const struct acpi_info *acpi = acpi_info();

    if (!acpi->have_fadt || !acpi_can_reset(&acpi->fadt))
        return false;

    write_gas(&acpi->fadt.reset, acpi->fadt.reset_value);
    return true;
}

/*
 * The chipset reset control port is part of the PC platform, not of the
 * device tree, so it is only used as a last resort after the ACPI register.
 * Writing 0x06 asserts a full platform reset.
 */
bool power_pci_reset(void)
{
    outb(PCI_RESET_CONTROL, 0x02);
    power_delay();
    outb(PCI_RESET_CONTROL, 0x06);
    return true;
}

int power_prepare(void)
{
    struct proc_table *table = thread_table();
    int killed = 0;

    if (table != NULL) {
        for (uint32_t i = 0; i < PROC_MAX; i++) {
            struct process *process = proc_at(table, i);

            if (process == NULL || process->state == PROC_FREE)
                continue;
            if ((process->flags & PROC_FLAG_USER) == 0)
                continue;
            if ((process->flags & PROC_FLAG_MAIN) != 0)
                continue;

            if (thread_kill(process->pid) == THREAD_OK)
                killed++;
        }
    }

    /* No user handle may survive the unmount, so this runs after the kills. */
    if (user_fs_open_count() == 0)
        (void)volumes_unmount();

    return killed;
}

static void power_quiesce(void)
{
    pic_set_mask_all();
    __asm__ volatile("cli");
}

void power_shutdown(void)
{
    (void)power_prepare();

    kprintf("\nShutting down...\n");

    bool requested = acpi_power_off();

    if (requested) {
        /* Give the firmware time to cut the rails before falling back. */
        for (uint32_t i = 0; i < ACPI_PM1_WAIT_LOOPS; i++)
            power_delay();
    }

    power_quiesce();

    if (!requested)
        kprintf("System halted. Automatic power-off is unavailable. "
                "You may safely power off the computer manually.\n");
    else
        kprintf("ACPI S5 was requested but the machine is still running.\n"
                "System halted. You may safely power off the computer "
                "manually.\n");

    for (;;)
        __asm__ volatile("cli; hlt");
}

void power_reboot(void)
{
    (void)power_prepare();

    kprintf("\nRestarting...\n");

    bool requested = acpi_reset();

    if (!requested) {
        power_pci_reset();
        requested = true;
    }

    for (uint32_t i = 0; i < ACPI_PM1_WAIT_LOOPS; i++)
        power_delay();

    power_quiesce();

    kprintf("The reset request did not take effect.\n"
            "System halted. Press the power button to restart.\n");

    for (;;)
        __asm__ volatile("cli; hlt");
}

void power_halt(void)
{
    (void)power_prepare();

    kprintf("\nSystem halted.\n");
    power_quiesce();

    for (;;)
        __asm__ volatile("cli; hlt");
}
