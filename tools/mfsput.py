#!/usr/bin/env python3
"""Add or replace a file in an already formatted MerlinFS disk image."""

import math
import argparse
import os
import struct
from pathlib import Path

SECTOR = 512
FS_MAGIC = 0x4D4C4653
DATA_START = 9
XF_HEADER = struct.Struct("<4sIIIIII")
XF_HEADER_V2 = struct.Struct("<4sIIIIIIII")
XF_IMPORT = struct.Struct("<32s32sI")
XF_MAX_IMAGE = 0x00100000
DL_HEADER = struct.Struct("<4sIIIIIII")
DL_MAX_IMAGE = 0x00100000


def fail(message: str) -> None:
    raise ValueError(message)


def bitmap_used(bitmap: bytearray, sector: int) -> bool:
    return bool(bitmap[sector // 8] & (1 << (sector % 8)))


def bitmap_set_range(bitmap: bytearray, start: int, count: int, used: bool) -> None:
    for sector in range(start, start + count):
        byte = sector // 8
        mask = 1 << (sector % 8)
        if used:
            bitmap[byte] |= mask
        else:
            bitmap[byte] &= ~mask


def bitmap_find_range(bitmap: bytearray, hint: int, data_end: int, count: int) -> int:
    for first, last in ((max(DATA_START, hint), data_end), (DATA_START, min(hint, data_end))):
        run_start = -1
        run_length = 0
        for sector in range(first, last):
            if bitmap_used(bitmap, sector):
                run_start = -1
                run_length = 0
                continue
            if run_length == 0:
                run_start = sector
            run_length += 1
            if run_length >= count:
                return run_start

    # The two hint-based passes split the bitmap at the hint. A free run can
    # cross that split, so make one full pass before reporting no space.
    run_start = -1
    run_length = 0
    for sector in range(DATA_START, data_end):
        if bitmap_used(bitmap, sector):
            run_start = -1
            run_length = 0
            continue
        if run_length == 0:
            run_start = sector
        run_length += 1
        if run_length >= count:
            return run_start
    return -1


def main() -> None:
    global DATA_START
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replace", action="store_true", help="replace a matching filename")
    parser.add_argument("--name", help="stored MerlinFS path (for example /bin/hello.xf)")
    parser.add_argument("disk", type=Path)
    parser.add_argument("source", type=Path)
    args = parser.parse_args()

    disk_path = args.disk
    source_path = args.source
    if not disk_path.is_file():
        fail(f"disk image does not exist: {disk_path}")
    if not source_path.is_file():
        fail(f"source file does not exist: {source_path}")

    try:
        name = (args.name or source_path.name).encode("ascii")
    except UnicodeEncodeError:
        fail("destination path must be ASCII")
    if not name or len(name) > 31 or b"\\" in name or b"//" in name or b".." in name:
        fail("destination path must be 1-31 ASCII bytes without traversal")
    if b"/" in name:
        if not name.startswith(b"/") or name.count(b"/") < 2:
            fail("destination paths must be absolute, such as /bin/hello.xf")
        parent = name.rsplit(b"/", 1)[0]
        if parent not in {b"/bin", b"/ld", b"/boot", b"/home", b"/etc", b"/lib", b"/include"}:
            fail("destination parent must be a MerlinOS system directory")
    elif len(name) > 31:
        fail("destination filename must fit in 31 bytes")
    data = source_path.read_bytes()
    if not data:
        fail("source file is empty")
    if source_path.suffix == ".xf":
        if len(data) < XF_HEADER.size:
            fail("source is too short to be an .xf executable")
        magic, version = struct.unpack_from("<4sI", data)
        if version == 1:
            _, _, header_size, image_size, entry, bss, stack = XF_HEADER.unpack_from(data)
            layout_valid = header_size == XF_HEADER.size and len(data) == header_size + image_size
        elif version == 2 and len(data) >= XF_HEADER_V2.size:
            _, _, header_size, image_size, entry, bss, stack, imports_offset, import_count = XF_HEADER_V2.unpack_from(data)
            layout_valid = (
                header_size == XF_HEADER_V2.size
                and 1 <= import_count <= 64
                and imports_offset == header_size + image_size
                and len(data) == imports_offset + import_count * XF_IMPORT.size
            )
        else:
            fail("unsupported MerlinOS .xf version")
        if (
            magic != b"MRLN"
            or image_size <= 0
            or image_size > XF_MAX_IMAGE
            or entry >= image_size
            or bss + image_size > XF_MAX_IMAGE
            or not 4096 <= stack <= 256 * 1024
            or not layout_valid
        ):
            fail("source has an invalid MerlinOS .xf header")
    elif source_path.suffix == ".dl":
        if len(data) < DL_HEADER.size:
            fail("source is too short to be a .dl library")
        magic, version, header_size, image_size, bss, exports_offset, export_count, load_base = DL_HEADER.unpack_from(data)
        if (
            magic != b"MDL1"
            or version != 1
            or header_size != DL_HEADER.size
            or image_size <= 0
            or image_size + bss > DL_MAX_IMAGE
            or exports_offset != header_size + image_size
            or not 1 <= export_count <= 256
            or len(data) != exports_offset + export_count * 36
            or load_base != 0x70000000
        ):
            fail("source has an invalid MerlinOS MDL1 library header")

    disk = disk_path.read_bytes()
    if len(disk) < SECTOR * 9 or len(disk) % SECTOR:
        fail("disk image size is invalid")
    superblock = bytearray(disk[:SECTOR])
    magic, version, total, table_sectors, data_start, file_count, next_sector = struct.unpack_from(
        "<7I", superblock
    )
    total_image_sectors = len(disk) // SECTOR
    max_files = table_sectors * 8
    DATA_START = data_start
    if magic != FS_MAGIC or version != 1:
        fail("no MerlinFS found; format the disk in MerlinOS first")
    if (
        table_sectors < 4
        or table_sectors > 32
        or data_start != table_sectors + 1
        or total < data_start + table_sectors
        or total > total_image_sectors
        or file_count > max_files
        or next_sector < data_start
        or next_sector > total
    ):
        fail("MerlinFS superblock values are invalid")

    stored_bitmap_start, stored_bitmap_sectors = struct.unpack_from("<2I", superblock, 28)
    expected_bitmap_sectors = (total + 4095) // 4096
    if stored_bitmap_start == 0 and stored_bitmap_sectors == 0:
        legacy_bitmap = True
        bitmap_start = total - expected_bitmap_sectors
        bitmap = None
    else:
        legacy_bitmap = False
        bitmap_start = stored_bitmap_start
        if (
            stored_bitmap_sectors != expected_bitmap_sectors
            or bitmap_start != total - expected_bitmap_sectors
        ):
            fail("MerlinFS bitmap location is invalid")
        bitmap_off = bitmap_start * SECTOR
        bitmap_end = bitmap_off + stored_bitmap_sectors * SECTOR
        bitmap = bytearray(disk[bitmap_off:bitmap_end])
        if len(bitmap) != stored_bitmap_sectors * SECTOR:
            fail("MerlinFS bitmap is truncated")
        for reserved in (*range(DATA_START), *range(bitmap_start, total)):
            if not bitmap_used(bitmap, reserved):
                fail("MerlinFS bitmap does not reserve its metadata sectors")
    if bitmap_start <= data_start or next_sector > bitmap_start:
        fail("MerlinFS has no safe data space before its bitmap")

    table = bytearray(disk[SECTOR : SECTOR * (1 + table_sectors)])
    free_slot = -1
    existing_slot = -1
    existing_start = 0
    existing_size = 0
    existing_allocated = 0
    for slot in range(max_files):
        off = slot * 64
        entry = table[off : off + 64]
        used = struct.unpack_from("<I", entry, 40)[0]
        if used == 0:
            if free_slot < 0:
                free_slot = slot
            continue
        if used != 1:
            fail(f"MerlinFS entry {slot} has an invalid used flag")
        existing_name = entry[:32].split(b"\0", 1)[0]
        start, size, _, allocated = struct.unpack_from("<4I", entry, 32)
        entry_type = struct.unpack_from("<I", entry, 48)[0]
        if entry_type == 1:
            if start != 0 or size != 0 or allocated != 0:
                fail(f"MerlinFS directory entry {slot} has invalid metadata")
            if existing_name == name:
                fail(f"{source_path.name} is already a directory")
            continue
        if entry_type != 0:
            fail(f"MerlinFS entry {slot} has an invalid type")
        if existing_name == name:
            if not args.replace:
                fail(f"{source_path.name} already exists; use --replace to update it")
            existing_slot = slot
            existing_start = start
            existing_size = size
            existing_allocated = allocated
        required = max(1, math.ceil(size / SECTOR))
        allocated = allocated or required
        if existing_name == name:
            existing_allocated = allocated
        if (
            start < data_start
            or allocated < required
            or start >= bitmap_start
            or allocated > bitmap_start - start
            or (legacy_bitmap and start + allocated > next_sector)
        ):
            fail(f"MerlinFS entry {slot} has an invalid data extent")
        if bitmap is not None:
            if any(not bitmap_used(bitmap, sector) for sector in range(start, start + allocated)):
                fail(f"MerlinFS bitmap does not reserve file extent in entry {slot}")
    replacing = existing_slot >= 0
    if not replacing and free_slot < 0:
        fail("MerlinFS file table is full")

    sectors = max(1, math.ceil(len(data) / SECTOR))
    data_area = data + bytes(sectors * SECTOR - len(data))

    destination_sector = -1
    new_extent = False
    bitmap_dirty = False
    if bitmap is not None:
        # Prefer a fresh extent for replacement so the old file remains intact
        # until the table entry is switched. Fall back to in-place replacement
        # only when the disk has no spare contiguous run.
        destination_sector = bitmap_find_range(bitmap, next_sector, bitmap_start, sectors)
        if destination_sector >= 0:
            bitmap_set_range(bitmap, destination_sector, sectors, True)
            bitmap_dirty = True
            new_extent = True
        elif replacing and sectors <= existing_allocated:
            destination_sector = existing_start
        else:
            fail("not enough free contiguous MerlinFS space")
    else:
        # Old images are migrated by MerlinOS on first mount. Until then, keep
        # the legacy append cursor below the future bitmap reservation.
        if replacing and next_sector + sectors <= bitmap_start:
            destination_sector = next_sector
            new_extent = True
        elif replacing and sectors <= existing_allocated:
            destination_sector = existing_start
        elif not replacing and next_sector + sectors <= bitmap_start:
            destination_sector = next_sector
            new_extent = True
        else:
            fail("not enough free MerlinFS space")

    with disk_path.open("r+b") as image:
        if bitmap is not None and bitmap_dirty:
            image.seek(bitmap_start * SECTOR)
            image.write(bitmap)
            image.flush()
            os.fsync(image.fileno())

        image.seek(destination_sector * SECTOR)
        image.write(data_area)
        image.flush()
        os.fsync(image.fileno())

        off = (existing_slot if replacing else free_slot) * 64
        if not replacing:
            table[off : off + 64] = bytes(64)
            table[off : off + 32] = name + bytes(32 - len(name))
        struct.pack_into("<4I", table, off + 32, destination_sector, len(data), 1, sectors)
        image.seek(SECTOR)
        image.write(table)
        image.flush()
        os.fsync(image.fileno())

        if bitmap is not None and replacing:
            if new_extent:
                bitmap_set_range(bitmap, existing_start, existing_allocated, False)
                bitmap_dirty = True
            elif existing_allocated > sectors:
                bitmap_set_range(bitmap, existing_start + sectors, existing_allocated - sectors, False)
                bitmap_dirty = True
        if bitmap is not None and bitmap_dirty:
            image.seek(bitmap_start * SECTOR)
            image.write(bitmap)
            image.flush()
            os.fsync(image.fileno())

        if new_extent:
            next_hint = destination_sector + sectors
            if bitmap is not None and next_hint >= bitmap_start:
                next_hint = DATA_START
            struct.pack_into("<I", superblock, 24, next_hint)
        if not replacing:
            struct.pack_into("<I", superblock, 20, file_count + 1)
        image.seek(0)
        image.write(superblock)
        image.flush()
        os.fsync(image.fileno())
    action = "Replaced" if replacing else "Added"
    print(f"{action} {source_path.name} in {disk_path}; other files were kept")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        raise SystemExit(f"mfsput: {exc}")
