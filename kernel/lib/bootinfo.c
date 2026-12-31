#include <bootinfo.h>

#include <mb2.h>
#include <multiboot.h>
#include <stddef.h>
#include <string.h>

#define MB1_INFO_BYTES (sizeof(struct multiboot_info) + 4096u)

static void parse_multiboot1(const struct multiboot_info *info,
                             struct boot_info *out)
{
    out->protocol = BOOT_PROTOCOL_MULTIBOOT1;

    if ((info->flags & MULTIBOOT_INFO_CMDLINE) != 0 && info->cmdline != 0) {
        out->cmdline = (const char *)(uintptr_t)info->cmdline;
        out->flags |= BOOT_FLAG_CMDLINE;
    }

    if ((info->flags & MULTIBOOT_INFO_BOOT_LOADER) != 0 &&
        info->boot_loader_name != 0) {
        out->loader = (const char *)(uintptr_t)info->boot_loader_name;
        out->flags |= BOOT_FLAG_LOADER;
    }

    if ((info->flags & MULTIBOOT_INFO_BOOTDEV) != 0) {
        out->boot_drive = (info->boot_device >> 24) & 0xFFu;
        out->flags |= BOOT_FLAG_BOOT_DRIVE;
    }

    if ((info->flags & MULTIBOOT_INFO_MEMORY) != 0) {
        out->mem_lower_kib = info->mem_lower;
        out->mem_upper_kib = info->mem_upper;
        out->flags |= BOOT_FLAG_MEMINFO;
    }

    const void *mmap_data = NULL;

    if ((info->flags & MULTIBOOT_INFO_MEM_MAP) != 0 && info->mmap_addr != 0)
        mmap_data = (const void *)(uintptr_t)info->mmap_addr;

    (void)memmap_parse(info, mmap_data, &out->memmap);

    /*
     * Multiboot 1 under UEFI carries no video information at all, so the
     * firmware is BIOS unless the loader says otherwise on the command line.
     */
    out->firmware = BOOT_FIRMWARE_BIOS;
}

static void parse_multiboot2(uint32_t info_addr, struct boot_info *out)
{
    const uint8_t *base = (const uint8_t *)(uintptr_t)info_addr;
    uint32_t total = *(const uint32_t *)base;
    uint32_t offset = 8;
    bool have_map = false;

    out->protocol = BOOT_PROTOCOL_MULTIBOOT2;
    out->info_bytes = total;
    out->firmware = BOOT_FIRMWARE_BIOS;
    memmap_reset(&out->memmap);

    while (offset + sizeof(struct mb2_tag) <= total) {
        const struct mb2_tag *tag = (const struct mb2_tag *)(base + offset);

        if (tag->size < sizeof(struct mb2_tag))
            break;

        switch (tag->type) {
        case MB2_TAG_CMDLINE: {
            const struct mb2_tag_string *text =
                (const struct mb2_tag_string *)tag;

            out->cmdline = text->text;
            out->flags |= BOOT_FLAG_CMDLINE;
            break;
        }
        case MB2_TAG_LOADER_NAME: {
            const struct mb2_tag_string *text =
                (const struct mb2_tag_string *)tag;

            out->loader = text->text;
            out->flags |= BOOT_FLAG_LOADER;
            break;
        }
        case MB2_TAG_BASIC_MEMINFO: {
            const struct mb2_tag_basic_meminfo *mem =
                (const struct mb2_tag_basic_meminfo *)tag;

            out->mem_lower_kib = mem->mem_lower;
            out->mem_upper_kib = mem->mem_upper;
            out->flags |= BOOT_FLAG_MEMINFO;
            break;
        }
        case MB2_TAG_BOOTDEV: {
            const struct mb2_tag_bootdev *dev =
                (const struct mb2_tag_bootdev *)tag;

            out->boot_drive = dev->biosdev;
            out->flags |= BOOT_FLAG_BOOT_DRIVE;
            break;
        }
        case MB2_TAG_MMAP: {
            const struct mb2_tag_mmap *mmap = (const struct mb2_tag_mmap *)tag;
            uint32_t stride = mmap->entry_size;
            uint32_t pos = offset + sizeof(*mmap);

            if (stride < sizeof(struct mb2_mmap_entry))
                break;

            while (pos + stride <= offset + tag->size) {
                const struct mb2_mmap_entry *entry =
                    (const struct mb2_mmap_entry *)(base + pos);

                memmap_add(&out->memmap, entry->addr, entry->len, entry->type);
                pos += stride;
            }

            have_map = true;
            break;
        }
        case MB2_TAG_FRAMEBUFFER: {
            const struct mb2_tag_framebuffer *fb =
                (const struct mb2_tag_framebuffer *)tag;

            out->fb.address = fb->address;
            out->fb.pitch = fb->pitch;
            out->fb.width = fb->width;
            out->fb.height = fb->height;
            out->fb.bpp = fb->bpp;
            out->fb.type = fb->buffer_type;
            out->flags |= BOOT_FLAG_FRAMEBUFFER;


            if (fb->buffer_type == MB2_FRAMEBUFFER_RGB &&
                tag->size >= sizeof(*fb) + 3 * sizeof(struct mb2_color_descriptor)) {
                const struct mb2_color_descriptor *mask =
                    (const struct mb2_color_descriptor *)((const uint8_t *)fb +
                                                          sizeof(*fb));

                out->fb.red_size = mask[0].size;
                out->fb.red_shift = mask[0].position;
                out->fb.green_size = mask[1].size;
                out->fb.green_shift = mask[1].position;
                out->fb.blue_size = mask[2].size;
                out->fb.blue_shift = mask[2].position;
            }
            break;
        }
        case MB2_TAG_ACPI_OLD:
        case MB2_TAG_ACPI_NEW: {
            /*
             * The tag payload is a *copy* of the RSDP, not a pointer to it
             * (Multiboot 2 spec, tags 14/15).  Reading it as an address is
             * what made physical UEFI boots report "RSDP not found": the
             * first eight payload bytes are the "RSD PTR " signature, which
             * is not a physical address.  A payload of exactly eight bytes
             * is the older draft's address form and is still accepted.
             */
            const uint8_t *payload = (const uint8_t *)tag +
                                     sizeof(struct mb2_tag);
            uint32_t payload_bytes = tag->size - (uint32_t)sizeof(*tag);

            if (payload_bytes >= 20u &&
                payload_bytes <= BOOT_RSDP_MAX &&
                memcmp(payload, "RSD PTR ", 8) == 0) {
                memcpy(out->acpi_rsdp, payload, payload_bytes);
                out->acpi_rsdp_bytes = (uint8_t)payload_bytes;
                out->flags |= BOOT_FLAG_ACPI;
            } else if (payload_bytes == 8) {
                uint64_t address;

                memcpy(&address, payload, 8);

                if (address != 0) {
                    out->acpi_rsdp_phys = address;
                    out->flags |= BOOT_FLAG_ACPI;
                }
            }
            break;
        }
        case MB2_TAG_EFI32:
        case MB2_TAG_EFI64: {
            const struct mb2_tag_efi64 *efi =
                (const struct mb2_tag_efi64 *)tag;

            if (tag->size >= sizeof(*efi))
                out->efi_system_table = efi->pointer;

            out->firmware = BOOT_FIRMWARE_UEFI;
            break;
        }
        default:
            break;
        }

        if (tag->type == MB2_TAG_END)
            break;

        offset = (offset + tag->size + 7u) & ~7u;
    }

    if (have_map)
        out->memmap.used_mmap = true;
    else if ((out->flags & BOOT_FLAG_MEMINFO) != 0)
        memmap_add(&out->memmap, 0, (uint64_t)out->mem_lower_kib * 1024u,
                   MB2_MEMORY_AVAILABLE);

    if ((out->flags & BOOT_FLAG_MEMINFO) != 0 && !have_map &&
        out->mem_upper_kib != 0)
        memmap_add(&out->memmap, 0x100000ull,
                   (uint64_t)out->mem_upper_kib * 1024u, MB2_MEMORY_AVAILABLE);
}

int bootinfo_parse(uint32_t magic, uint32_t info_addr,
                   struct boot_info *out)
{
    if (out == NULL)
        return -1;

    memset(out, 0, sizeof(*out));
    out->boot_drive = BOOT_NO_DRIVE;
    out->info_phys = info_addr;

    if (info_addr == 0)
        return -2;

    if (magic == MULTIBOOT1_BOOTLOADER_MAGIC) {
        out->info_bytes = MB1_INFO_BYTES;
        parse_multiboot1((const struct multiboot_info *)(uintptr_t)info_addr,
                         out);
    } else if (magic == MULTIBOOT2_BOOTLOADER_MAGIC) {
        parse_multiboot2(info_addr, out);
    } else {
        return -3;
    }

    /* The command line can override firmware detection for unusual setups. */
    if (bootinfo_cmdline_option(out, "pavanos.firmware", "uefi"))
        out->firmware = BOOT_FIRMWARE_UEFI;
    else if (bootinfo_cmdline_option(out, "pavanos.firmware", "bios"))
        out->firmware = BOOT_FIRMWARE_BIOS;

    if (memmap_finalise(&out->memmap) != MEMMAP_OK)
        return -4;

    out->magic = BOOTINFO_MAGIC;
    return 0;
}

static struct boot_info boot_state;

int bootinfo_init(uint32_t magic, uint32_t info_addr)
{
    return bootinfo_parse(magic, info_addr, &boot_state);
}

const struct boot_info *bootinfo_get(void)
{
    return &boot_state;
}

static bool token_equals(const char *start, const char *end, const char *key,
                         const char *value)
{
    size_t key_len = strlen(key);
    size_t value_len = value != NULL ? strlen(value) : 0;

    if ((size_t)(end - start) < key_len)
        return false;

    if (strncmp(start, key, key_len) != 0)
        return false;

    if (value == NULL)
        return end - start == (ptrdiff_t)key_len;

    if (end - start != (ptrdiff_t)(key_len + 1 + value_len))
        return false;

    return start[key_len] == '=' &&
           strncmp(start + key_len + 1, value, value_len) == 0;
}

static bool scan_cmdline(const struct boot_info *info, const char *key,
                         const char *value, bool allow_bare)
{
    if (info == NULL || info->cmdline == NULL)
        return false;

    const char *p = info->cmdline;

    while (*p != '\0') {
        while (*p == ' ')
            p++;

        const char *start = p;

        while (*p != '\0' && *p != ' ')
            p++;

        if (p == start)
            break;

        if (token_equals(start, p, key, value))
            return true;

        if (allow_bare && token_equals(start, p, key, NULL))
            return true;
    }

    return false;
}

bool bootinfo_cmdline_has(const struct boot_info *info, const char *key,
                          const char *value)
{
    return scan_cmdline(info, key, value, true);
}

bool bootinfo_cmdline_option(const struct boot_info *info, const char *key,
                             const char *value)
{
    return scan_cmdline(info, key, value, false);
}

const char *bootinfo_firmware_name(const struct boot_info *info)
{
    switch (info != NULL ? info->firmware : BOOT_FIRMWARE_UNKNOWN) {
    case BOOT_FIRMWARE_BIOS:
        return "BIOS";
    case BOOT_FIRMWARE_UEFI:
        return "UEFI";
    default:
        return "unknown";
    }
}

const char *bootinfo_protocol_name(const struct boot_info *info)
{
    switch (info != NULL ? info->protocol : BOOT_PROTOCOL_NONE) {
    case BOOT_PROTOCOL_MULTIBOOT1:
        return "Multiboot 1";
    case BOOT_PROTOCOL_MULTIBOOT2:
        return "Multiboot 2";
    default:
        return "none";
    }
}
