#!/usr/bin/env python3
"""Seed a MerlinFS image file only when its stored path does not exist."""

import argparse
import struct
import subprocess
import sys
from pathlib import Path

SECTOR = 512
FS_MAGIC = 0x4D4C4653


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--name", required=True)
    parser.add_argument("disk", type=Path)
    parser.add_argument("source", type=Path)
    args = parser.parse_args()
    try:
        name = args.name.encode("ascii")
    except UnicodeEncodeError as error:
        raise SystemExit("destination path must be ASCII") from error
    if not args.disk.is_file():
        raise SystemExit(f"disk image does not exist: {args.disk}")
    data = args.disk.read_bytes()
    if len(data) < SECTOR * 9 or len(data) % SECTOR:
        raise SystemExit("disk image size is invalid")
    magic, version, _total, table_sectors, data_start = struct.unpack_from(
        "<5I", data, 0
    )
    if (magic != FS_MAGIC or version != 1 or table_sectors < 4
            or table_sectors > 32 or data_start != table_sectors + 1):
        raise SystemExit("no supported MerlinFS image found")
    table = data[SECTOR : SECTOR * (1 + table_sectors)]
    for slot in range(table_sectors * 8):
        entry = table[slot * 64 : (slot + 1) * 64]
        if struct.unpack_from("<I", entry, 40)[0] == 1 and entry[:32].split(b"\0", 1)[0] == name:
            print(f"Preserved existing {args.name} in {args.disk}")
            return
    subprocess.run(
        [sys.executable, str(Path(__file__).with_name("mfsput.py")),
         "--name", args.name, str(args.disk), str(args.source)],
        check=True,
    )


if __name__ == "__main__":
    main()
