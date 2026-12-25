#!/usr/bin/env python3
"""Rename an existing regular file entry inside a MerlinFS image."""

import argparse
import struct
from pathlib import Path

SECTOR_SIZE = 512
FS_MAGIC = 0x4D4C4653
FS_VERSION = 1
ENTRY_SIZE = 64


def fail(message: str) -> None:
    raise ValueError(message)


def path_bytes(value: str) -> bytes:
    try:
        encoded = value.encode("ascii")
    except UnicodeEncodeError:
        fail("MerlinFS paths must be ASCII")
    if (not encoded.startswith(b"/") or len(encoded) > 31
            or b"//" in encoded or b".." in encoded
            or encoded.rsplit(b"/", 1)[0] not in
            {b"/bin", b"/ld", b"/boot", b"/home", b"/etc", b"/lib", b"/include"}):
        fail("paths must be valid absolute MerlinFS file paths")
    return encoded


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("old_path", help="existing absolute MerlinFS path")
    parser.add_argument("new_path", help="replacement absolute MerlinFS path")
    parser.add_argument("disk", type=Path)
    args = parser.parse_args()

    old_name = path_bytes(args.old_path)
    new_name = path_bytes(args.new_path)
    if old_name == new_name:
        return
    if old_name.rsplit(b"/", 1)[0] != new_name.rsplit(b"/", 1)[0]:
        fail("renames must stay within the same MerlinFS directory")
    if not args.disk.is_file():
        fail(f"disk image does not exist: {args.disk}")
    if args.disk.stat().st_size % SECTOR_SIZE:
        fail("disk image size is not sector aligned")

    with args.disk.open("r+b") as image:
        header = image.read(SECTOR_SIZE)
        if len(header) != SECTOR_SIZE:
            fail("disk image is truncated")
        magic, version, total, table_sectors, data_start, file_count, _ = \
            struct.unpack_from("<7I", header)
        max_files = table_sectors * 8
        if (magic != FS_MAGIC or version != FS_VERSION
                or table_sectors < 4 or table_sectors > 32
                or data_start != table_sectors + 1
                or total * SECTOR_SIZE != args.disk.stat().st_size
                or file_count > max_files):
            fail("disk image does not contain a valid MerlinFS volume")

        table = bytearray(image.read(table_sectors * SECTOR_SIZE))
        if len(table) != table_sectors * SECTOR_SIZE:
            fail("MerlinFS file table is truncated")

        old_slot = -1
        new_slot = -1
        for slot in range(max_files):
            offset = slot * ENTRY_SIZE
            entry = table[offset:offset + ENTRY_SIZE]
            used = struct.unpack_from("<I", entry, 40)[0]
            if used == 0:
                continue
            if used != 1:
                fail(f"MerlinFS entry {slot} has an invalid used flag")
            name = entry[:32].split(b"\0", 1)[0]
            entry_type = struct.unpack_from("<I", entry, 48)[0]
            if name == old_name:
                if entry_type != 0:
                    fail(f"source path is not a regular file: {args.old_path}")
                old_slot = slot
            if name == new_name:
                new_slot = slot

        if old_slot < 0:
            print(f"No existing {args.old_path} entry to rename")
            return
        if new_slot >= 0:
            fail(f"destination already exists: {args.new_path}")

        offset = old_slot * ENTRY_SIZE
        table[offset:offset + 32] = new_name + bytes(32 - len(new_name))
        image.seek(SECTOR_SIZE)
        image.write(table)
        image.flush()
    print(f"Renamed {args.old_path} to {args.new_path} in {args.disk}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as exc:
        raise SystemExit(f"mfsrename: {exc}")
