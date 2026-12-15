#ifndef PAVANOS_MB2_H
#define PAVANOS_MB2_H

#include <stdint.h>

/* Multiboot 2 specification structures (the tags PavanOS consumes). */

#define MB2_HEADER_MAGIC 0xE85250D6u
#define MB2_BOOTLOADER_MAGIC 0x36D76289u

#define MB2_TAG_END            0u
#define MB2_TAG_CMDLINE        1u
#define MB2_TAG_LOADER_NAME    2u
#define MB2_TAG_MODULE         3u
#define MB2_TAG_BASIC_MEMINFO  4u
#define MB2_TAG_BOOTDEV        5u
#define MB2_TAG_MMAP           6u
#define MB2_TAG_VBE            7u
#define MB2_TAG_FRAMEBUFFER    8u
#define MB2_TAG_ELF_SECTIONS   9u
#define MB2_TAG_APM            10u
#define MB2_TAG_EFI32          11u
#define MB2_TAG_EFI64          12u
#define MB2_TAG_SMBIOS         13u
#define MB2_TAG_ACPI_OLD       14u
#define MB2_TAG_ACPI_NEW       15u
#define MB2_TAG_NETWORK        16u
#define MB2_TAG_EFI_MMAP       17u
#define MB2_TAG_EFI_BS         18u
#define MB2_TAG_EFI32_IH       19u
#define MB2_TAG_EFI64_IH       20u
#define MB2_TAG_LOAD_BASE_ADDR 21u

/* The memory map uses the same type numbers as Multiboot 1. */
#define MB2_MEMORY_AVAILABLE 1u
#define MB2_MEMORY_RESERVED  2u
#define MB2_MEMORY_ACPI      3u
#define MB2_MEMORY_NVS       4u
#define MB2_MEMORY_BAD       5u

struct mb2_tag {
    uint32_t type;
    uint32_t size;
} __attribute__((packed));

struct mb2_tag_string {
    uint32_t type;
    uint32_t size;
    char text[];
} __attribute__((packed));

struct mb2_tag_acpi {
    uint32_t type;
    uint32_t size;
    uint64_t rsdp_address;
} __attribute__((packed));

struct mb2_tag_basic_meminfo {
    uint32_t type;
    uint32_t size;
    uint32_t mem_lower;
    uint32_t mem_upper;
} __attribute__((packed));

struct mb2_tag_bootdev {
    uint32_t type;
    uint32_t size;
    uint32_t biosdev;
    uint32_t partition;
    uint32_t sub_partition;
} __attribute__((packed));

struct mb2_tag_mmap {
    uint32_t type;
    uint32_t size;
    uint32_t entry_size;
    uint32_t entry_version;
} __attribute__((packed));

struct mb2_mmap_entry {
    uint64_t addr;
    uint64_t len;
    uint32_t type;
    uint32_t zero;
} __attribute__((packed));

struct mb2_tag_framebuffer {
    uint32_t type;
    uint32_t size;
    uint64_t address;
    uint32_t pitch;
    uint32_t width;
    uint32_t height;
    uint8_t bpp;
    uint8_t buffer_type;
    uint16_t reserved;
} __attribute__((packed));

struct mb2_tag_framebuffer_palette {
    uint32_t type;
    uint32_t size;
    uint64_t address;
    uint32_t pitch;
    uint32_t width;
    uint32_t height;
    uint8_t bpp;
    uint8_t buffer_type;
    uint16_t reserved;
    uint32_t palette_num_colors;
} __attribute__((packed));

/* Each colour descriptor is a size and a bit position, two bytes per channel. */
struct mb2_color_descriptor {
    uint8_t size;
    uint8_t position;
} __attribute__((packed));

struct mb2_tag_efi64 {
    uint32_t type;
    uint32_t size;
    uint64_t pointer;
} __attribute__((packed));

#define MB2_FRAMEBUFFER_INDEXED 0u
#define MB2_FRAMEBUFFER_RGB     1u
#define MB2_FRAMEBUFFER_EGA_TEXT 2u

#endif
