#ifndef PAVANOS_BOOTINFO_H
#define PAVANOS_BOOTINFO_H

#include <memmap.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * PavanOS boot information.
 *
 * The kernel can be entered by two boot protocols:
 *
 *   Multiboot 1  - used by the BIOS path (`multiboot` in GRUB)
 *   Multiboot 2  - used by the UEFI path (`multiboot2` in GRUB)
 *
 * Both are documented, firmware agnostic hand-over formats.  The UEFI path
 * needs Multiboot 2 because Multiboot 1 has no way to describe the linear
 * framebuffer: GRUB under OVMF sets no video information at all, so a
 * Multiboot 1 kernel cannot draw on a machine without VGA text mode.
 *
 * bootinfo_init() turns either format into the single structure below, so
 * everything after it - the physical allocator, the console, the storage
 * layer and the shell - is written once and shared by both firmware paths.
 *
 * Fields are filled from what the firmware reported; nothing here is
 * hard-coded, and `cmdline` / `loader` point into the boot structure that the
 * allocator reserves before handing out memory.
 */

#define BOOTINFO_MAGIC 0x50415642u /* "PAVB" */

/* Longest RSDP: the ACPI 2.0+ structure is 36 bytes. */
#define BOOT_RSDP_MAX 36u

#define MULTIBOOT1_BOOTLOADER_MAGIC 0x2BADB002u
#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36D76289u

enum boot_protocol {
    BOOT_PROTOCOL_NONE = 0,
    BOOT_PROTOCOL_MULTIBOOT1 = 1,
    BOOT_PROTOCOL_MULTIBOOT2 = 2,
};

enum boot_firmware {
    BOOT_FIRMWARE_UNKNOWN = 0,
    BOOT_FIRMWARE_BIOS = 1,
    BOOT_FIRMWARE_UEFI = 2,
};

/* Boot drive is unknown (UEFI does not have one). */
#define BOOT_NO_DRIVE 0xFFFFFFFFu

enum {
    BOOT_FLAG_CMDLINE = 1u << 0,
    BOOT_FLAG_LOADER = 1u << 1,
    BOOT_FLAG_BOOT_DRIVE = 1u << 2,
    BOOT_FLAG_FRAMEBUFFER = 1u << 3,
    BOOT_FLAG_MEMINFO = 1u << 4,
    BOOT_FLAG_ACPI = 1u << 5,
};

struct boot_framebuffer {
    uint64_t address;  /* physical address of the linear framebuffer */
    uint32_t pitch;    /* bytes per scan line */
    uint32_t width;    /* pixels */
    uint32_t height;   /* pixels */
    uint8_t bpp;       /* bits per pixel: 15, 16, 24 or 32 */
    uint8_t type;      /* 1 = direct RGB, 0 = indexed */
    uint8_t red_size;
    uint8_t red_shift;
    uint8_t green_size;
    uint8_t green_shift;
    uint8_t blue_size;
    uint8_t blue_shift;
};

struct boot_info {
    uint32_t magic;             /* BOOTINFO_MAGIC once bootinfo_init() ran */
    uint8_t protocol;           /* enum boot_protocol */
    uint8_t firmware;           /* enum boot_firmware */
    uint8_t flags;              /* BOOT_FLAG_* */
    uint32_t boot_drive;        /* BIOS drive number or BOOT_NO_DRIVE */
    uint64_t acpi_rsdp_phys;    /* RSDP address from the loader, 0 if absent */
    uint8_t acpi_rsdp[BOOT_RSDP_MAX]; /* Multiboot2 tag 14/15 payload copy */
    uint8_t acpi_rsdp_bytes;    /* valid bytes in acpi_rsdp, 0 when absent */
    uint64_t efi_system_table;  /* Multiboot2 EFI tag, 0 when absent */
    const char *loader;         /* boot loader name, may be NULL */
    const char *cmdline;        /* kernel command line, may be NULL */
    uintptr_t info_phys;        /* structure handed over by the firmware */
    uint32_t info_bytes;        /* how much of it to reserve */
    uint32_t mem_lower_kib;     /* BIOS reported conventional memory */
    uint32_t mem_upper_kib;     /* BIOS reported memory above 1 MiB */
    struct memmap memmap;       /* normalised memory map */
    struct boot_framebuffer fb; /* valid when BOOT_FLAG_FRAMEBUFFER is set */
};

/*
 * Parse the boot structure the loader handed over.  `magic` and `info_addr`
 * are exactly what the boot stub received in EAX/EBX.  Returns 0 on success,
 * a negative value when the magic is unknown or the memory map is unusable.
 * `out` is fully initialised even on failure, so diagnostics can still print
 * what was detected.
 */
int bootinfo_parse(uint32_t magic, uint32_t info_addr, struct boot_info *out);

/* Parse into the kernel-wide instance that diagnostics read. */
int bootinfo_init(uint32_t magic, uint32_t info_addr);

/* The parsed boot information.  Never NULL; magic is 0 before bootinfo_init. */
const struct boot_info *bootinfo_get(void);

/* True when the kernel command line contains `key` or `key=value`. */
bool bootinfo_cmdline_has(const struct boot_info *info, const char *key,
                          const char *value);

/* True when the kernel command line contains `key=value`. */
bool bootinfo_cmdline_option(const struct boot_info *info, const char *key,
                             const char *value);

const char *bootinfo_firmware_name(const struct boot_info *info);
const char *bootinfo_protocol_name(const struct boot_info *info);

#endif
