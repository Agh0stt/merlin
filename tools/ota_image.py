#!/usr/bin/env python3
"""Create Merlin's additive, partitioned OTA test disk and its FAT16 boot area."""

from __future__ import annotations

import argparse
import math
import os
import shutil
import struct
from pathlib import Path

from mfsresize import resize_bytes

SECTOR = 512
DISK_SECTORS = 262144                 # 128 MiB complete disk image
BOOT_START = 2048
BOOT_SECTORS = 30720                  # 15 MiB FAT16
MFS_START = 32768
MFS_SECTORS = 229376                  # 112 MiB MerlinFS, after 16 MiB boot area
LEGACY_DISK_SECTORS = 163840          # earlier 80 MiB OTA image
LEGACY_MFS_SECTORS = 131072           # earlier 64 MiB MerlinFS partition
KERNEL_CAPACITY = 4 * 1024 * 1024
FAT_ROOT_ENTRIES = 512


def fail(message: str) -> None:
    raise ValueError(message)


def fat_layout() -> tuple[int, int, int]:
    root_sectors = (FAT_ROOT_ENTRIES * 32 + SECTOR - 1) // SECTOR
    fat_sectors = 1
    while True:
        clusters = BOOT_SECTORS - 1 - 2 * fat_sectors - root_sectors
        clusters = clusters  # one sector per cluster
        needed = math.ceil((clusters + 2) * 2 / SECTOR)
        if needed == fat_sectors:
            break
        fat_sectors = needed
    if not 4085 <= clusters < 65525:
        fail(f"FAT16 cluster count is outside its valid range: {clusters}")
    return fat_sectors, root_sectors, clusters


def partition_entry(kind: int, first: int, count: int) -> bytes:
    return struct.pack("<B3sB3sII", 0, b"\xFE\xFF\xFF", kind,
        b"\xFE\xFF\xFF", first, count)


def write_boot_volume(image, kernel: bytes, recovery_kernel: bytes,
    boot_start: int) -> int:
    fat_sectors, root_sectors, cluster_count = fat_layout()
    reserved = 1
    root_start = boot_start + reserved + 2 * fat_sectors
    data_start = root_start + root_sectors
    boot_sector = bytearray(SECTOR)
    boot_sector[0:3] = b"\xEB\x3C\x90"
    boot_sector[3:11] = b"MERLINOS"
    struct.pack_into("<HBHBHHBHHHII", boot_sector, 11,
        SECTOR, 1, reserved, 2, FAT_ROOT_ENTRIES, BOOT_SECTORS,
        0xF8, fat_sectors, 63, 255, boot_start, 0)
    boot_sector[36] = 0x80
    boot_sector[38] = 0x29
    struct.pack_into("<I", boot_sector, 39, 0x4D45524C)
    boot_sector[43:54] = b"MERLIN OTA "
    boot_sector[54:62] = b"FAT16   "
    boot_sector[510:512] = b"\x55\xAA"
    image.seek(boot_start * SECTOR)
    image.write(boot_sector)

    files: list[tuple[bytes, bytes, bytes]] = [
        (b"KERNELA ELF", kernel, b"KERNELA ELF"),
        (b"KERNELB ELF", kernel, b"KERNELB ELF"),
        (b"RECOVERY ELF", recovery_kernel, b"RECOVERY ELF"),
    ]
    cfg = ("set merlin_recovery=0\n"
           "set merlin_active=A\n"
           f"set merlin_kernel_size={len(kernel)}\n"
           "set merlin_trial=0\n"
           "set merlin_previous=A\n"
           f"set merlin_previous_size={len(kernel)}\n"
           "set merlin_tries=0\n").encode("ascii")
    files.append((b"BOOTCFG TXT", cfg, b"BOOTCFG TXT"))

    fat = bytearray(fat_sectors * SECTOR)
    struct.pack_into("<H", fat, 0, 0xFFF8)
    struct.pack_into("<H", fat, 2, 0xFFFF)
    root = bytearray(root_sectors * SECTOR)
    next_cluster = 2
    for index, (name, data, _label) in enumerate(files):
        if index < 3:
            file_size = KERNEL_CAPACITY
            content = data + bytes(KERNEL_CAPACITY - len(data))
        else:
            file_size = SECTOR
            content = data + bytes(SECTOR - len(data))
        count = math.ceil(file_size / SECTOR)
        if next_cluster + count > cluster_count + 2:
            fail("FAT boot partition is too small for kernel slots")
        first_cluster = next_cluster
        for item in range(count):
            current = first_cluster + item
            following = current + 1 if item + 1 < count else 0xFFFF
            struct.pack_into("<H", fat, current * 2, following)
        entry = index * 32
        base, extension = name.split(b" ", 1)
        root[entry:entry + 8] = base.ljust(8, b" ")
        root[entry + 8:entry + 11] = extension.ljust(3, b" ")
        root[entry + 11] = 0x20
        struct.pack_into("<H", root, entry + 26, first_cluster)
        struct.pack_into("<I", root, entry + 28, file_size)
        data_sector = data_start + first_cluster - 2
        image.seek(data_sector * SECTOR)
        image.write(content)
        next_cluster += count

    image.seek((boot_start + reserved) * SECTOR)
    image.write(fat)
    image.write(fat)
    image.write(root)
    return len(kernel)


def build_image(mfs_path: Path, kernel_path: Path, recovery_kernel_path: Path,
    output_path: Path) -> None:
    if output_path.resolve() in (mfs_path.resolve(), kernel_path.resolve(),
        recovery_kernel_path.resolve()):
        fail("OTA output must be a new, separate image path")
    expected_mfs = MFS_SECTORS * SECTOR
    if not mfs_path.is_file() or mfs_path.stat().st_size != expected_mfs:
        fail(f"MerlinFS source must be exactly {expected_mfs} bytes")
    kernel = kernel_path.read_bytes()
    if not kernel or len(kernel) > KERNEL_CAPACITY:
        fail(f"kernel must be 1..{KERNEL_CAPACITY} bytes")
    recovery_kernel = recovery_kernel_path.read_bytes()
    if not recovery_kernel or len(recovery_kernel) > KERNEL_CAPACITY:
        fail(f"recovery kernel must be 1..{KERNEL_CAPACITY} bytes")
    output_path.parent.mkdir(parents=True, exist_ok=True)
    temporary = output_path.with_name(output_path.name + ".new")
    with temporary.open("w+b") as image:
        image.truncate(DISK_SECTORS * SECTOR)
        mbr = bytearray(SECTOR)
        mbr[446:462] = partition_entry(0x06, BOOT_START, BOOT_SECTORS)
        mbr[462:478] = partition_entry(0xDA, MFS_START, MFS_SECTORS)
        mbr[510:512] = b"\x55\xAA"
        image.seek(0)
        image.write(mbr)
        write_boot_volume(image, kernel, recovery_kernel, BOOT_START)
        image.seek(MFS_START * SECTOR)
        with mfs_path.open("rb") as source:
            shutil.copyfileobj(source, image, 1024 * 1024)
        image.flush()
        os.fsync(image.fileno())
    os.replace(temporary, output_path)
    print(f"Created {output_path}: FAT16 boot partition + preserved MerlinFS partition")


def clone_base(source: Path, destination: Path) -> None:
    if not source.is_file():
        fail("source MerlinOS image is missing")
    if source.resolve() == destination.resolve():
        fail("OTA base must be separate from the existing MerlinFS image")
    destination.parent.mkdir(parents=True, exist_ok=True)
    source_size = source.stat().st_size
    if source_size == MFS_SECTORS * SECTOR:
        source_data = source.read_bytes()
        source_mfs_sectors = MFS_SECTORS
    elif source_size == LEGACY_MFS_SECTORS * SECTOR:
        source_data = source.read_bytes()
        source_mfs_sectors = LEGACY_MFS_SECTORS
    elif source_size in (DISK_SECTORS * SECTOR, LEGACY_DISK_SECTORS * SECTOR):
        with source.open("rb") as image:
            mbr = image.read(SECTOR)
            if mbr[510:512] != b"\x55\xAA":
                fail("source OTA image has no valid MBR signature")
            entry = mbr[462:478]
            if entry[4] != 0xDA:
                fail("source OTA image has no MerlinFS partition")
            first, count = struct.unpack_from("<II", entry, 8)
            expected_count = MFS_SECTORS if source_size == DISK_SECTORS * SECTOR else LEGACY_MFS_SECTORS
            if first != MFS_START or count != expected_count:
                fail("source OTA MerlinFS partition has unexpected bounds")
            image.seek(first * SECTOR)
            source_data = image.read(count * SECTOR)
            source_mfs_sectors = count
        if len(source_data) != source_mfs_sectors * SECTOR:
            fail("source OTA image has a truncated MerlinFS partition")
    else:
        fail("source must be a MerlinFS image or a supported 80/128 MiB OTA disk")
    expanded = resize_bytes(source_data, MFS_SECTORS, table_sectors=32)
    temporary = destination.with_name(destination.name + ".expanded")
    temporary.write_bytes(expanded)
    os.replace(temporary, destination)
    print(f"Prepared 112 MiB MerlinFS from {source} at {destination} with 256 paths")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    clone = commands.add_parser("clone", help="copy the current MerlinFS image")
    clone.add_argument("source", type=Path)
    clone.add_argument("destination", type=Path)
    build = commands.add_parser("build", help="create the partitioned OTA image")
    build.add_argument("--mfs", required=True, type=Path)
    build.add_argument("--kernel", required=True, type=Path)
    build.add_argument("--recovery-kernel", required=True, type=Path)
    build.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if args.command == "clone":
        clone_base(args.source, args.destination)
    else:
        build_image(args.mfs, args.kernel, args.recovery_kernel, args.output)


if __name__ == "__main__":
    main()
