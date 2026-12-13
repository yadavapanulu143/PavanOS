#!/usr/bin/env python3
"""Build the PavanOS Live USB image.

The result is a raw disk image that boots on BIOS and on UEFI machines, and
that Rufus can write to a stick in either mode:

  * DD mode (recommended, "Write in DD image mode") copies the image byte for
    byte, so the layout below is exactly what the firmware sees.
  * ISO mode extracts the files and builds a new partition table; it works
    because the image is a plain MBR disk with a FAT partition that holds the
    EFI boot loader and the kernel.

Layout (512-byte sectors):

  LBA 0            MBR, with GRUB's boot.img
  LBA 1..8191      GRUB core.img (BIOS stage 1.5), embedded, self-contained
  LBA 8192         partition 1: FAT32 "PAVANOS", type 0x0C, 36 MiB
                   /EFI/BOOT/BOOTX64.EFI   UEFI boot loader (GRUB standalone)
                   /boot/pavanos/kernel.elf
                   /boot/grub/grub.cfg
                   /README.TXT
  next             partition 2: PavanFS, type 0x99, 16 MiB (PFS v1 maximum)

Both boot loaders embed the same GRUB configuration, and that configuration
picks Multiboot 2 on EFI and Multiboot 1 on BIOS, so the kernel is entered the
way each firmware can support.
"""

from __future__ import annotations

import os
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "build")

SECTOR = 512
GAP_SECTORS = 8192          # 4 MiB reserved for GRUB core.img
FAT_SECTORS = 73728         # 36 MiB: FAT32 needs 65525+ clusters
PFS_SECTORS = 32768         # 16 MiB, PFS v1 maximum
FAT_LABEL = "PAVANOS"

FAT_TYPE = 0x0C
PFS_TYPE = 0x99

# The BIOS core image must fit below the first partition, so it carries only
# what the embedded configuration uses.
GRUB_MODULES_BIOS = (
    "biosdisk part_msdos fat normal configfile search search_label test "
    "multiboot"
)
GRUB_MODULES_EFI = (
    "part_msdos part_gpt fat normal configfile search search_label test "
    "multiboot multiboot2 video video_fb all_video efi_gop"
)

README = """PavanOS Live USB
================

This stick boots PavanOS on BIOS and UEFI machines.

  * The first partition (label PAVANOS) holds the boot loader and the kernel.
    Do not delete it: the machine will not start without it.
  * The second partition is the PavanOS file system (PavanFS). It appears as
    drive C: inside PavanOS. PavanFS v1 is limited to 16 MiB.
  * Windows may offer to format the second partition. Decline: formatting it
    would erase drive C:.

Creating the stick with Rufus (Windows)
---------------------------------------

  1. Run Rufus as administrator.
  2. Device: select the USB stick (everything on it will be erased).
  3. Boot selection: Disk or ISO image, then choose pavanos-usb.img.
  4. Partition scheme: MBR. Target system: BIOS or UEFI.
  5. Start, accept the warning, and wait for "READY".
  6. Eject, plug the stick into the target machine and boot from it. On UEFI
     machines you may need to pick the stick in the boot menu (F12/F9/ESC).

Writing from Linux or macOS
---------------------------

    sudo dd if=pavanos-usb.img of=/dev/sdX bs=4M conv=fsync status=progress

Replace /dev/sdX with the whole device (not a partition). This destroys
everything on the stick.

Notes
-----

  * Secure Boot must be off: PavanOS boots through GRUB, which is not signed
    for this image.
  * PavanOS never writes to the internal disk while it runs from USB: the
    internal ATA disks are marked read-only in live mode.
"""


def find_tool(name: str, *fallbacks: str) -> str:
    path = shutil.which(name)

    if path is not None:
        return path

    for candidate in fallbacks:
        if os.path.exists(candidate):
            return candidate

    raise SystemExit(
        f"{name} not found. Install the GRUB tools: grub-pc-bin, grub-efi-amd64-bin, "
        "dosfstools, mtools"
    )


def run(command: list[str]) -> None:
    result = subprocess.run(command, capture_output=True, text=True)

    if result.returncode != 0:
        sys.stderr.write(" ".join(command) + "\n")
        sys.stderr.write(result.stdout + result.stderr)
        raise SystemExit(f"command failed: {command[0]}")


def chs(lba: int) -> bytes:
    heads, sectors = 255, 63
    cylinder = lba // (heads * sectors)
    head = (lba // sectors) % heads
    sector = lba % sectors + 1

    if cylinder > 1023:
        cylinder, head, sector = 1023, 254, 63

    return bytes((head, ((cylinder >> 2) & 0xC0) | sector, cylinder & 0xFF))


def partition_entry(bootable: bool, kind: int, start: int, sectors: int) -> bytes:
    entry = struct.pack(
        "<B3sB3sII",
        0x80 if bootable else 0x00,
        chs(start),
        kind,
        chs(start + sectors - 1),
        start,
        sectors,
    )
    assert len(entry) == 16
    return entry


def write_partition_table(image: str, fat_start: int, pfs_start: int) -> None:
    table = b"\x00" * 446
    table += partition_entry(True, FAT_TYPE, fat_start, FAT_SECTORS)
    table += partition_entry(False, PFS_TYPE, pfs_start, PFS_SECTORS)
    table += b"\x00" * 32
    table += b"\x55\xaa"

    with open(image, "r+b") as handle:
        handle.seek(0)
        handle.write(table)


def read_partition_table(image: str) -> list[tuple[int, int, int]]:
    with open(image, "rb") as handle:
        sector = handle.read(SECTOR)

    if sector[510:512] != b"\x55\xaa":
        raise SystemExit("image has no MBR signature")

    entries = []

    for slot in range(4):
        entry = sector[446 + slot * 16 : 462 + slot * 16]
        kind = entry[4]
        start, sectors = struct.unpack_from("<II", entry, 8)

        if kind != 0 and sectors != 0:
            entries.append((kind, start, sectors))

    return entries


def install_bios_boot(image: str, core: str) -> None:
    """Install GRUB's BIOS stage 1, doing what grub-bios-setup does.

    grub-bios-setup only accepts a block device and resolves it through the
    mount table, which a container without loop devices cannot provide.  The
    install is two writes: boot.img in sector 0 with the partition table kept
    in place, and core.img in the sectors right after it.  grub-mkimage already
    built core.img with a blocklist that covers that contiguous placement, so
    the two images line up without further patching.
    """
    grub_dir = "/usr/lib/grub/i386-pc"
    boot_img = os.path.join(grub_dir, "boot.img")

    if not os.path.exists(boot_img):
        raise SystemExit(f"{boot_img} not found (install grub-pc-bin)")

    with open(image, "rb") as handle:
        table = handle.read(SECTOR)[446:510]

    with open(boot_img, "rb") as handle:
        stage1 = bytearray(handle.read(SECTOR))

    if len(stage1) != SECTOR:
        raise SystemExit("boot.img is not one sector")

    stage1[446:510] = table
    stage1[510:512] = b"\x55\xaa"
    struct.pack_into("<I", stage1, 0x5C, 1)  # core.img starts at LBA 1

    with open(core, "rb") as handle:
        stage15 = handle.read()

    with open(image, "r+b") as handle:
        handle.seek(0)
        handle.write(stage1)
        handle.write(stage15)


def build_fat_image(path: str, root: str) -> None:
    run([find_tool("mkfs.vfat", "/usr/sbin/mkfs.vfat"), "-F", "32", "-n",
         FAT_LABEL, path])

    entries = sorted(os.listdir(root))
    run([find_tool("mcopy"), "-s", "-i", path,
         *[os.path.join(root, name) for name in entries], "::"])


def main() -> int:
    kernel = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "kernel.elf")
    output = sys.argv[2] if len(sys.argv) > 2 else os.path.join(BUILD, "pavanos-usb.img")

    if not os.path.exists(kernel):
        raise SystemExit(f"kernel not found: {kernel} (run make kernel)")

    work = os.path.join(BUILD, "usb")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "root", "EFI", "BOOT"))
    os.makedirs(os.path.join(work, "root", "boot", "pavanos"))
    os.makedirs(os.path.join(work, "root", "boot", "grub"))

    config = os.path.join(ROOT, "boot", "grub-usb.cfg")
    shutil.copy(config, os.path.join(work, "root", "boot", "grub", "grub.cfg"))
    shutil.copy(kernel, os.path.join(work, "root", "boot", "pavanos", "kernel.elf"))

    with open(os.path.join(work, "root", "README.TXT"), "w") as handle:
        handle.write(README)

    # BIOS: one self-contained core image, embedded by grub-bios-setup below.
    core = os.path.join(work, "core.img")
    run([
        find_tool("grub-mkstandalone"), "-O", "i386-pc", "-o", core,
        "--modules=" + GRUB_MODULES_BIOS,
        "--install-modules=" + GRUB_MODULES_BIOS,
        "--locales=", "--fonts=", "--themes=",
        f"boot/grub/grub.cfg={config}",
    ])

    # UEFI: the default boot loader path, /EFI/BOOT/BOOTX64.EFI.
    efi = os.path.join(work, "root", "EFI", "BOOT", "BOOTX64.EFI")
    run([
        find_tool("grub-mkstandalone"), "-O", "x86_64-efi", "-o", efi,
        "--modules=" + GRUB_MODULES_EFI,
        "--install-modules=" + GRUB_MODULES_EFI,
        "--locales=", "--themes=",
        f"boot/grub/grub.cfg={config}",
    ])

    core_size = os.path.getsize(core)

    if core_size > (GAP_SECTORS - 1) * SECTOR:
        raise SystemExit(
            f"core.img is {core_size} bytes and does not fit in the "
            f"{(GAP_SECTORS - 1) * SECTOR}-byte gap"
        )

    fat = os.path.join(work, "fat.img")
    with open(fat, "wb") as handle:
        handle.truncate(FAT_SECTORS * SECTOR)

    build_fat_image(fat, os.path.join(work, "root"))

    pfs = os.path.join(work, "pfs.img")
    with open(pfs, "wb") as handle:
        handle.truncate(PFS_SECTORS * SECTOR)

    run([sys.executable, os.path.join(ROOT, "scripts", "mkfs_pfs.py"), pfs,
         str(PFS_SECTORS)])

    fat_start = GAP_SECTORS
    pfs_start = fat_start + FAT_SECTORS
    total = pfs_start + PFS_SECTORS

    with open(output, "wb") as image:
        image.truncate(total * SECTOR)

    write_partition_table(output, fat_start, pfs_start)

    with open(output, "r+b") as image:
        for path, start in ((fat, fat_start), (pfs, pfs_start)):
            image.seek(start * SECTOR)

            with open(path, "rb") as source:
                shutil.copyfileobj(source, image, 1 << 20)

    install_bios_boot(output, core)

    entries = read_partition_table(output)

    if [entry for entry in entries if entry[0] == FAT_TYPE] == []:
        raise SystemExit("FAT partition disappeared from the partition table")

    size = os.path.getsize(output)
    print(f"usb: {output} ({size // (1024 * 1024)} MiB)")
    print(f"  MBR       bootable FAT32 partition at LBA {fat_start}")
    print(f"  PFS       partition at LBA {pfs_start}, {PFS_SECTORS} sectors")
    print(f"  core.img  {core_size} bytes at LBA 1")
    print(f"  EFI       BOOTX64.EFI {os.path.getsize(efi)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
