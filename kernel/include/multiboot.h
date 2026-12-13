#ifndef PAVANOS_MULTIBOOT_H
#define PAVANOS_MULTIBOOT_H

#include <stdint.h>

/* Multiboot 1 specification structures (the subset PavanOS consumes). */

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u
#define MULTIBOOT_HEADER_MAGIC     0x1BADB002u

#define MULTIBOOT_INFO_MEMORY        (1u << 0)   /* mem_lower / mem_upper */
#define MULTIBOOT_INFO_BOOTDEV       (1u << 1)
#define MULTIBOOT_INFO_CMDLINE       (1u << 2)
#define MULTIBOOT_INFO_MODS          (1u << 3)
#define MULTIBOOT_INFO_SYMS          ((1u << 4) | (1u << 5))
#define MULTIBOOT_INFO_MEM_MAP       (1u << 6)   /* mmap_length / mmap_addr */
#define MULTIBOOT_INFO_DRIVES        (1u << 7)
#define MULTIBOOT_INFO_CONFIG        (1u << 8)
#define MULTIBOOT_INFO_BOOT_LOADER   (1u << 9)

#define MULTIBOOT_MEMORY_AVAILABLE   1
#define MULTIBOOT_MEMORY_RESERVED    2
#define MULTIBOOT_MEMORY_ACPI        3
#define MULTIBOOT_MEMORY_NVS         4
#define MULTIBOOT_MEMORY_BAD         5

struct multiboot_info {
    uint32_t flags;
    uint32_t mem_lower;
    uint32_t mem_upper;
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count;
    uint32_t mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
    uint32_t drives_length;
    uint32_t drives_addr;
    uint32_t config_table;
    uint32_t boot_loader_name;
    uint32_t apm_table;
    uint32_t vbe_control_info;
    uint32_t vbe_mode_info;
    uint16_t vbe_mode;
    uint16_t vbe_interface_seg;
    uint16_t vbe_interface_off;
    uint16_t vbe_interface_len;
} __attribute__((packed));

/* One memory map entry. `size` counts the bytes after the size field itself
 * (20 for the base layout, some loaders append a reserved field). */
struct multiboot_mmap_entry {
    uint32_t size;
    uint64_t addr;
    uint64_t len;
    uint32_t type;
} __attribute__((packed));

struct multiboot_module {
    uint32_t mod_start;
    uint32_t mod_end;
    uint32_t cmdline;
    uint32_t reserved;
} __attribute__((packed));

#endif
