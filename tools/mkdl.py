#!/usr/bin/env python3
"""Pack a fixed-address i386 library ELF into the MerlinOS MDL1 format."""

import argparse
import struct
import subprocess
import tempfile
from pathlib import Path

MAGIC = b"MDL1"
HEADER = struct.Struct("<4sIIIIIII")
EXPORT = struct.Struct("<32sI")
BASE = 0x70000000
MAX_IMAGE = 0x00100000


def read_symbols(elf: Path) -> dict[str, int]:
    output = subprocess.run(
        ["nm", "-n", str(elf)], check=True, text=True, capture_output=True
    ).stdout
    symbols: dict[str, int] = {}
    for line in output.splitlines():
        fields = line.split()
        if len(fields) >= 3:
            try:
                symbols[fields[-1]] = int(fields[0], 16)
            except ValueError:
                pass
    return symbols


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--export", action="append", required=True)
    args = parser.parse_args()
    symbols = read_symbols(args.elf)
    for required in ("__bss_start", "__bss_end"):
        if required not in symbols:
            raise ValueError(f"ELF is missing linker symbol {required}")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as tmp:
        payload_path = Path(tmp.name)
    try:
        subprocess.run(
            ["objcopy", "-O", "binary", str(args.elf), str(payload_path)],
            check=True,
        )
        payload = payload_path.read_bytes()
    finally:
        payload_path.unlink(missing_ok=True)

    bss_size = symbols["__bss_end"] - symbols["__bss_start"]
    if not payload or len(payload) + bss_size > MAX_IMAGE:
        raise ValueError("library image plus BSS must fit within 1 MiB")
    if len(args.export) > 256:
        raise ValueError("at most 256 exports are supported")

    export_bytes = bytearray()
    seen = set()
    for name in args.export:
        encoded = name.encode("ascii")
        if not encoded or len(encoded) > 31 or name in seen:
            raise ValueError(f"invalid or duplicate export name: {name}")
        if name not in symbols:
            raise ValueError(f"export is missing from ELF: {name}")
        offset = symbols[name] - BASE
        if offset < 0 or offset >= len(payload):
            raise ValueError(f"export is outside the file image: {name}")
        export_bytes.extend(EXPORT.pack(encoded, offset))
        seen.add(name)

    header = HEADER.pack(
        MAGIC,
        1,
        HEADER.size,
        len(payload),
        bss_size,
        HEADER.size + len(payload),
        len(args.export),
        BASE,
    )
    args.output.write_bytes(header + payload + export_bytes)
    print(f"Wrote {args.output} ({len(header) + len(payload) + len(export_bytes)} bytes)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"mkdl: {exc}")
