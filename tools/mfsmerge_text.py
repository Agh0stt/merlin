#!/usr/bin/env python3
"""Append missing default service lines to a text file stored in MerlinFS."""

from __future__ import annotations

import argparse
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SECTOR = 512
FS_MAGIC = 0x4D4C4653


def read_file(image_path: Path, stored_name: bytes) -> bytes | None:
    image = image_path.read_bytes()
    if len(image) < SECTOR * 5 or len(image) % SECTOR:
        raise ValueError("MerlinFS image size is invalid")
    magic, version, total, table_sectors, data_start, file_count, _ = struct.unpack_from(
        "<7I", image, 0
    )
    if magic != FS_MAGIC or version != 1 or table_sectors < 4:
        raise ValueError("image does not contain supported MerlinFS")
    max_files = table_sectors * 8
    if file_count > max_files or total > len(image) // SECTOR:
        raise ValueError("MerlinFS superblock is invalid")
    table = image[SECTOR : SECTOR * (table_sectors + 1)]
    for slot in range(max_files):
        entry = table[slot * 64 : (slot + 1) * 64]
        if len(entry) != 64 or struct.unpack_from("<I", entry, 40)[0] != 1:
            continue
        name = entry[:32].split(b"\0", 1)[0]
        if name != stored_name:
            continue
        start, size = struct.unpack_from("<2I", entry, 32)
        entry_type = struct.unpack_from("<I", entry, 48)[0]
        if entry_type != 0 or start < data_start or size > total * SECTOR:
            raise ValueError("startup config entry has invalid metadata")
        offset = start * SECTOR
        if offset > len(image) or size > len(image) - offset:
            raise ValueError("startup config data extends past the image")
        return image[offset : offset + size]
    return None


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--name", required=True, help="absolute MerlinFS file path")
    parser.add_argument("disk", type=Path)
    parser.add_argument("defaults", type=Path)
    args = parser.parse_args()
    try:
        stored_name = args.name.encode("ascii")
        if len(stored_name) > 31 or not stored_name.startswith(b"/"):
            raise ValueError("destination must be a valid absolute MerlinFS path")
        defaults = args.defaults.read_bytes()
        existing = read_file(args.disk, stored_name)
        if existing is None:
            merged = defaults
        else:
            existing_lines = existing.decode("utf-8", "strict").splitlines()
            seen = {line.strip() for line in existing_lines}
            additions = []
            for line in defaults.decode("utf-8", "strict").splitlines():
                value = line.strip()
                if value.startswith("/bin/") and value not in seen:
                    additions.append(line)
                    seen.add(value)
            merged_text = "\n".join(existing_lines + additions).rstrip("\n") + "\n"
            merged = merged_text.encode("utf-8")
        if not merged:
            raise ValueError("default configuration is empty")
        with tempfile.NamedTemporaryFile(prefix="merlin-mfs-merge-", delete=True) as temp:
            temp.write(merged)
            temp.flush()
            subprocess.run(
                [sys.executable, str(Path(__file__).with_name("mfsput.py")), "--replace",
                 "--name", args.name, str(args.disk), temp.name],
                check=True,
            )
    except (OSError, UnicodeError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
