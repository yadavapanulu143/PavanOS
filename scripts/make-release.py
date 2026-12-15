#!/usr/bin/env python3
"""Assemble the PavanOS release bundle and write SHA-256 checksums.

The build outputs stay in build/.  This script copies the two boot media,
the repository documentation and the release notes into one directory, checks
the image layout before publishing it and writes a manifest with the exact
sizes and hashes.  It never builds or modifies a boot image.

Usage:
    python3 scripts/make-release.py --iso build/pavanos.iso \
        --usb build/pavanos-usb.img --version 1.0.0-rc1 \
        --out build/release
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import os
import shutil
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

FAT_TYPE = 0x0C
PFS_TYPE = 0x99
PFS_MAGIC = b"PAVANFS1"
ISO_MAGIC = b"CD001"


class ReleaseError(Exception):
    pass


def sha256(path: str) -> str:
    digest = hashlib.sha256()

    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)

    return digest.hexdigest()


def read_partitions(image: str) -> list[tuple[int, int, int]]:
    with open(image, "rb") as handle:
        sector = handle.read(512)

        if len(sector) != 512 or sector[510:512] != b"\x55\xaa":
            raise ReleaseError("USB image has no MBR signature")

        entries = []

        for slot in range(4):
            entry = sector[446 + slot * 16:462 + slot * 16]
            kind = entry[4]
            start, sectors = struct.unpack_from("<II", entry, 8)

            if kind != 0 and sectors != 0:
                entries.append((kind, start, sectors))

    return entries


def validate_iso(path: str) -> None:
    with open(path, "rb") as handle:
        handle.seek(16 * 2048)
        descriptor = handle.read(6)

    if descriptor[1:6] != ISO_MAGIC:
        raise ReleaseError("ISO image has no ISO-9660 primary descriptor")


def validate_usb(path: str) -> list[tuple[int, int, int]]:
    partitions = read_partitions(path)
    fat = [p for p in partitions if p[0] == FAT_TYPE]
    pfs = [p for p in partitions if p[0] == PFS_TYPE]

    if len(fat) != 1:
        raise ReleaseError("USB image needs exactly one FAT32 partition")

    if len(pfs) != 1:
        raise ReleaseError("USB image needs exactly one PavanFS partition")

    kind, start, sectors = pfs[0]

    if sectors < 32768:
        raise ReleaseError("PavanFS partition is smaller than 16 MiB")

    with open(path, "rb") as handle:
        handle.seek(start * 512)
        magic = handle.read(len(PFS_MAGIC))

    if magic != PFS_MAGIC:
        raise ReleaseError("PavanFS partition has no PFS superblock")

    return partitions


def copy_file(source: str, destination: str) -> None:
    if not os.path.exists(source):
        raise ReleaseError(f"missing release input: {source}")

    shutil.copyfile(source, destination)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", default=os.path.join(ROOT, "build",
                                                      "pavanos.iso"))
    parser.add_argument("--usb", default=os.path.join(ROOT, "build",
                                                      "pavanos-usb.img"))
    parser.add_argument("--version", default="1.0.0-rc1")
    parser.add_argument("--out", default=os.path.join(ROOT, "build",
                                                      "release"))
    args = parser.parse_args()

    try:
        validate_iso(args.iso)
        partitions = validate_usb(args.usb)
    except (OSError, ReleaseError) as error:
        print(f"error: {error}")
        return 1

    os.makedirs(args.out, exist_ok=True)

    iso_name = f"pavanos-{args.version}.iso"
    usb_name = f"pavanos-{args.version}-usb.img"
    files = [
        (args.iso, iso_name),
        (args.usb, usb_name),
        (os.path.join(ROOT, "README.md"), "README.md"),
        (os.path.join(ROOT, "AGENTS.md"), "AGENTS.md"),
        (os.path.join(ROOT, "RELEASE-NOTES.md"), "RELEASE-NOTES.md"),
    ]

    for source, name in files:
        copy_file(source, os.path.join(args.out, name))

    manifest = [
        "PavanOS release bundle",
        f"Version: {args.version}",
        f"Generated: {datetime.datetime.now(datetime.timezone.utc).isoformat()}",
        "",
        "Boot media:",
        f"  ISO  {iso_name}  BIOS (GRUB El Torito) and UEFI",
        f"  USB  {usb_name}  BIOS and UEFI, FAT32 boot partition + PavanFS",
        "",
        "USB layout (512-byte sectors):",
    ]

    for kind, start, sectors in partitions:
        label = "FAT32" if kind == FAT_TYPE else (
            "PavanFS" if kind == PFS_TYPE else f"type 0x{kind:02x}")
        manifest.append(
            f"  {label:8s} LBA {start:6d}  {sectors:6d} sectors "
            f"({sectors * 512 // 1024} KiB)")

    manifest += [
        "",
        "Files:",
    ]

    checksums = []

    for source, name in files:
        destination = os.path.join(args.out, name)
        size = os.path.getsize(destination)
        digest = sha256(destination)
        manifest.append(f"  {name:34s} {size:10d} bytes  {digest}")
        checksums.append(f"{digest}  {name}")

    manifest += [
        "",
        "Install the USB image with dd (whole device, not a partition):",
        f"  sudo dd if={usb_name} of=/dev/sdX bs=4M conv=fsync status=progress",
        "",
        "Secure Boot must be off: the GRUB EFI loader is unsigned.",
        "The internal ATA disks are marked read-only in Live USB mode.",
    ]

    with open(os.path.join(args.out, "SHA256SUMS"), "w") as handle:
        handle.write("\n".join(checksums) + "\n")

    with open(os.path.join(args.out, "RELEASE-MANIFEST.txt"), "w") as handle:
        handle.write("\n".join(manifest) + "\n")

    print(f"release: {args.out}")
    print(f"  version {args.version}")
    print(f"  ISO  {iso_name}")
    print(f"  USB  {usb_name}")
    print("  SHA256SUMS and RELEASE-MANIFEST.txt written")
    return 0


if __name__ == "__main__":
    sys.exit(main())
