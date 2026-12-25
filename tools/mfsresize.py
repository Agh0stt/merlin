#!/usr/bin/env python3
"""Resize a MerlinFS image while preserving every directory and file."""

from __future__ import annotations

import argparse
import math
import os
import shutil
import struct
import tempfile
from pathlib import Path


SECTOR_SIZE = 512
FS_MAGIC = 0x4D4C4653
FS_VERSION = 1
NEW_TABLE_SECTORS = 8
NEW_DATA_START = 1 + NEW_TABLE_SECTORS
NEW_MAX_FILES = NEW_TABLE_SECTORS * 8


def fail(message: str) -> None:
    raise ValueError(message)


def bitmap_set(bitmap: bytearray, sector: int) -> None:
    bitmap[sector // 8] |= 1 << (sector % 8)


def read_entries(disk: bytes) -> tuple[int, list[tuple[bytes, int, bytes]]]:
    if len(disk) < SECTOR_SIZE * 8 or len(disk) % SECTOR_SIZE:
        fail("disk image size is invalid")
    magic, version, total, table_sectors, data_start, entry_count, _, bitmap_start, bitmap_count = struct.unpack_from(
        "<9I", disk, 0
    )
    if magic != FS_MAGIC or version != FS_VERSION:
        fail("image does not contain a supported MerlinFS")
    if total != len(disk) // SECTOR_SIZE:
        fail("superblock disk size does not match the image")
    if table_sectors < 4 or table_sectors > 32 or data_start != table_sectors + 1:
        fail("unsupported MerlinFS table layout")
    capacity = table_sectors * 8
    bitmap_sectors = (total + 4095) // 4096
    expected_bitmap_start = total - bitmap_sectors
    if bitmap_start == 0 and bitmap_count == 0:
        bitmap_start = expected_bitmap_start
        bitmap = None
    else:
        if bitmap_start != expected_bitmap_start or bitmap_count != bitmap_sectors:
            fail("MerlinFS bitmap layout is invalid")
        bitmap_offset = bitmap_start * SECTOR_SIZE
        bitmap = disk[bitmap_offset : bitmap_offset + bitmap_count * SECTOR_SIZE]
        if len(bitmap) != bitmap_count * SECTOR_SIZE:
            fail("MerlinFS bitmap is truncated")

    if entry_count > capacity or bitmap_start <= data_start:
        fail("MerlinFS metadata values are invalid")
    table_offset = SECTOR_SIZE
    table = disk[table_offset : table_offset + table_sectors * SECTOR_SIZE]
    if len(table) != table_sectors * SECTOR_SIZE:
        fail("MerlinFS file table is truncated")

    entries: list[tuple[bytes, int, bytes]] = []
    extents: list[tuple[int, int]] = []
    for slot in range(capacity):
        entry = table[slot * 64 : (slot + 1) * 64]
        used = struct.unpack_from("<I", entry, 40)[0]
        if used == 0:
            continue
        if used != 1:
            fail(f"MerlinFS table slot {slot} has an invalid used flag")
        name = entry[:32]
        if not name.split(b"\0", 1)[0]:
            fail(f"MerlinFS table slot {slot} has an empty path")
        start, size, _, allocated = struct.unpack_from("<4I", entry, 32)
        entry_type = struct.unpack_from("<I", entry, 48)[0]
        if entry_type == 1:
            if start or size or allocated:
                fail(f"MerlinFS directory slot {slot} has invalid metadata")
            entries.append((name, 1, b""))
            continue
        if entry_type != 0:
            fail(f"MerlinFS table slot {slot} has an invalid type")
        required = max(1, math.ceil(size / SECTOR_SIZE))
        allocated = allocated or required
        if (
            start < data_start
            or allocated < required
            or start >= bitmap_start
            or allocated > bitmap_start - start
        ):
            fail(f"MerlinFS file slot {slot} has an invalid data extent")
        for previous_start, previous_end in extents:
            if start < previous_end and previous_start < start + allocated:
                fail("MerlinFS file extents overlap")
        extents.append((start, start + allocated))
        if bitmap is not None:
            for sector in range(start, start + allocated):
                if not (bitmap[sector // 8] & (1 << (sector % 8))):
                    fail(f"MerlinFS bitmap omits file data sector {sector}")
        byte_start = start * SECTOR_SIZE
        data = disk[byte_start : byte_start + size]
        if len(data) != size:
            fail(f"MerlinFS file slot {slot} data is truncated")
        entries.append((name, 0, data))
    if len(entries) != entry_count:
        fail("MerlinFS superblock entry count does not match its file table")
    names = [entry[0].split(b"\0", 1)[0] for entry in entries]
    if len(set(names)) != len(names):
        fail("MerlinFS contains duplicate paths")
    return total, entries


def resize_bytes(source: bytes, sectors: int, table_sectors: int = NEW_TABLE_SECTORS) -> bytes:
    _, entries = read_entries(source)
    if table_sectors < 4 or table_sectors > 32:
        fail("target MerlinFS table must use 4..32 sectors")
    data_start = table_sectors + 1
    max_files = table_sectors * 8
    if sectors < 16384:
        fail("target image must be at least 8 MiB")
    bitmap_sectors = (sectors + 4095) // 4096
    bitmap_start = sectors - bitmap_sectors
    if bitmap_start <= data_start or len(entries) > max_files:
        fail("target image has insufficient metadata space")

    output = bytearray(sectors * SECTOR_SIZE)
    bitmap = bytearray(bitmap_sectors * SECTOR_SIZE)
    for reserved in (*range(data_start), *range(bitmap_start, sectors)):
        bitmap_set(bitmap, reserved)

    cursor = data_start
    table_offset = SECTOR_SIZE
    for slot, (name, entry_type, data) in enumerate(entries):
        offset = table_offset + slot * 64
        output[offset : offset + 32] = name
        if entry_type == 1:
            struct.pack_into("<4I", output, offset + 32, 0, 0, 1, 0)
            struct.pack_into("<I", output, offset + 48, 1)
            continue

        allocation = max(1, math.ceil(len(data) / SECTOR_SIZE))
        if cursor + allocation > bitmap_start:
            fail("existing files do not fit in the target image")
        byte_offset = cursor * SECTOR_SIZE
        output[byte_offset : byte_offset + len(data)] = data
        for sector in range(cursor, cursor + allocation):
            bitmap_set(bitmap, sector)
        struct.pack_into("<4I", output, offset + 32,
            cursor, len(data), 1, allocation)
        struct.pack_into("<I", output, offset + 48, 0)
        cursor += allocation

    next_sector = data_start if cursor >= bitmap_start else cursor
    struct.pack_into("<9I", output, 0,
        FS_MAGIC, FS_VERSION, sectors, table_sectors, data_start,
        len(entries), next_sector, bitmap_start, bitmap_sectors)
    output[bitmap_start * SECTOR_SIZE :] = bitmap
    return bytes(output)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    parser.add_argument("--sectors", type=int, default=131072)
    parser.add_argument("--table-sectors", type=int, default=NEW_TABLE_SECTORS,
        help="file-table size in sectors (4..32; default: 8)")
    parser.add_argument("--in-place", action="store_true",
        help="replace the input image after making a .before-resize backup")
    args = parser.parse_args()
    source_path = args.image
    if not source_path.is_file():
        fail(f"disk image does not exist: {source_path}")
    if args.in_place == (args.output is not None):
        fail("provide an output path, or use --in-place")
    target_path = source_path if args.in_place else args.output
    assert target_path is not None
    if not args.in_place and target_path.resolve() == source_path.resolve():
        fail("use --in-place to replace the input image")
    source_data = source_path.read_bytes()
    current_total, current_entries = read_entries(source_data)
    current_layout = struct.unpack_from("<9I", source_data, 0)
    if (args.in_place and current_total == args.sectors and
        current_layout[3] == args.table_sectors and
        current_layout[4] == args.table_sectors + 1):
        print(f"MerlinFS already uses {args.sectors * SECTOR_SIZE} bytes; preserving it")
        return
    resized = resize_bytes(source_data, args.sectors, args.table_sectors)
    # Validate the finished image before it is made visible at its destination.
    read_entries(resized)
    target_path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(prefix=f".{target_path.name}.resize-",
        dir=target_path.parent, delete=False) as temporary:
        temporary_path = Path(temporary.name)
        temporary.write(resized)
        temporary.flush()
        os.fsync(temporary.fileno())
    try:
        if args.in_place:
            backup_path = source_path.with_suffix(source_path.suffix + ".before-resize")
            if backup_path.exists():
                fail(f"backup already exists; leaving files untouched: {backup_path}")
            shutil.copy2(source_path, backup_path)
        os.replace(temporary_path, target_path)
    finally:
        if temporary_path.exists():
            temporary_path.unlink()
    print(f"Resized MerlinFS to {args.sectors * SECTOR_SIZE} bytes; preserved {len(current_entries)} entries in {target_path}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        raise SystemExit(f"mfsresize: {exc}")
