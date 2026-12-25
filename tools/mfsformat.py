#!/usr/bin/env python3
"""Create a MerlinFS image, formatting only a missing or completely blank image."""

import argparse
import os
import struct
from pathlib import Path

SECTOR_SIZE = 512
FS_MAGIC = 0x4D4C4653
FS_VERSION = 1
TABLE_SECTORS = 8
MIN_TABLE_SECTORS = 8
MAX_TABLE_SECTORS = 32


def fail(message: str) -> None:
    raise ValueError(message)


def image_is_zero(path: Path) -> bool:
    with path.open("rb") as image:
        while True:
            chunk = image.read(1024 * 1024)
            if not chunk:
                return True
            if any(chunk):
                return False


def format_image(path: Path, sectors: int, table_sectors: int) -> None:
    if not MIN_TABLE_SECTORS <= table_sectors <= MAX_TABLE_SECTORS:
        fail(f"file table must use {MIN_TABLE_SECTORS}..{MAX_TABLE_SECTORS} sectors")
    data_start = table_sectors + 1
    if sectors <= data_start + 1:
        fail("image is too small for MerlinFS")
    expected_bytes = sectors * SECTOR_SIZE
    created = not path.exists()
    if created:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as image:
            image.truncate(expected_bytes)
    elif path.stat().st_size != expected_bytes:
        fail(f"{path} has the wrong size; leaving it untouched")

    bitmap_sectors = (sectors + 4095) // 4096
    bitmap_start = sectors - bitmap_sectors
    if bitmap_start <= data_start:
        fail("image has no safe MerlinFS data area")

    with path.open("rb") as image:
        header = image.read(SECTOR_SIZE)
    if len(header) == SECTOR_SIZE:
        values = struct.unpack_from("<9I", header)
        magic, version, total, stored_table_sectors, stored_data_start = values[:5]
        stored_bitmap_start, stored_bitmap_sectors = values[7:9]
        if (magic == FS_MAGIC and version == FS_VERSION and total == sectors
                and MIN_TABLE_SECTORS <= stored_table_sectors <= MAX_TABLE_SECTORS
                and stored_data_start == stored_table_sectors + 1
                and stored_bitmap_start == bitmap_start
                and stored_bitmap_sectors == bitmap_sectors):
            print(f"MerlinFS already present in {path}; preserving it")
            return

    if not created and not image_is_zero(path):
        fail(f"{path} is not a blank or compatible MerlinFS image; leaving it untouched")

    bitmap = bytearray(bitmap_sectors * SECTOR_SIZE)
    for reserved in (*range(data_start), *range(bitmap_start, sectors)):
        bitmap[reserved // 8] |= 1 << (reserved % 8)

    superblock = bytearray(SECTOR_SIZE)
    struct.pack_into(
        "<9I", superblock, 0,
        FS_MAGIC, FS_VERSION, sectors, table_sectors, data_start,
        0, data_start, bitmap_start, bitmap_sectors,
    )

    with path.open("r+b") as image:
        # Keep the superblock invalid until the table and allocation bitmap
        # are written. MerlinFS writes its magic last for the same reason.
        image.seek(0)
        image.write(bytes(SECTOR_SIZE))
        image.seek(SECTOR_SIZE)
        image.write(bytes(table_sectors * SECTOR_SIZE))
        image.seek(bitmap_start * SECTOR_SIZE)
        image.write(bitmap)
        image.flush()
        os.fsync(image.fileno())
        image.seek(0)
        image.write(superblock)
        image.flush()
        os.fsync(image.fileno())

    action = "Created and formatted" if created else "Formatted blank"
    print(f"{action} MerlinFS image {path} ({sectors} sectors)")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sectors", type=int, default=131072)
    parser.add_argument("--table-sectors", type=int, default=TABLE_SECTORS,
        help="file table size in sectors (8..32; default: 8)")
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    format_image(args.image, args.sectors, args.table_sectors)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        raise SystemExit(f"mfsformat: {exc}")
