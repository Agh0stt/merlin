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
DATA_START = 9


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


def format_image(path: Path, sectors: int) -> None:
    if sectors <= DATA_START + TABLE_SECTORS:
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
    if bitmap_start <= DATA_START:
        fail("image has no safe MerlinFS data area")

    with path.open("rb") as image:
        header = image.read(SECTOR_SIZE)
    if len(header) == SECTOR_SIZE:
        values = struct.unpack_from("<9I", header)
        magic, version, total, table_sectors, data_start = values[:5]
        stored_bitmap_start, stored_bitmap_sectors = values[7:9]
        if (magic == FS_MAGIC and version == FS_VERSION and total == sectors
                and TABLE_SECTORS <= table_sectors <= 32
                and data_start == table_sectors + 1
                and stored_bitmap_start == bitmap_start
                and stored_bitmap_sectors == bitmap_sectors):
            print(f"MerlinFS already present in {path}; preserving it")
            return

    if not created and not image_is_zero(path):
        fail(f"{path} is not a blank or compatible MerlinFS image; leaving it untouched")

    bitmap = bytearray(bitmap_sectors * SECTOR_SIZE)
    for reserved in (*range(DATA_START), *range(bitmap_start, sectors)):
        bitmap[reserved // 8] |= 1 << (reserved % 8)

    superblock = bytearray(SECTOR_SIZE)
    struct.pack_into(
        "<9I", superblock, 0,
        FS_MAGIC, FS_VERSION, sectors, TABLE_SECTORS, DATA_START,
        0, DATA_START, bitmap_start, bitmap_sectors,
    )

    with path.open("r+b") as image:
        # Keep the superblock invalid until the table and allocation bitmap
        # are written. MerlinFS writes its magic last for the same reason.
        image.seek(0)
        image.write(bytes(SECTOR_SIZE))
        image.seek(SECTOR_SIZE)
        image.write(bytes(TABLE_SECTORS * SECTOR_SIZE))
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
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    format_image(args.image, args.sectors)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        raise SystemExit(f"mfsformat: {exc}")
