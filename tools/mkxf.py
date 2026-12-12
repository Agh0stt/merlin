#!/usr/bin/env python3
"""Pack a linked i386 ELF image into a MerlinOS .xf executable."""

import argparse
import os
import struct
import subprocess
import tempfile
from pathlib import Path

MAGIC = b"MRLN"
XINS_MAGIC = b"XINS"
HEADER_V1 = struct.Struct("<4sIIIIII")
HEADER_V2 = struct.Struct("<4sIIIIIIII")
IMPORT = struct.Struct("<32s32sI")
BASE = 0x40000000
MAX_IMAGE = 0x00100000
DEFAULT_STACK = 64 * 1024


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
                continue
    wanted = {"entry", "__bss_start", "__bss_end"}
    missing = wanted - symbols.keys()
    if missing:
        raise ValueError("ELF is missing symbols: " + ", ".join(sorted(missing)))
    return symbols


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--stack-size", type=int, default=DEFAULT_STACK)
    parser.add_argument("--xins", action="store_true",
        help="write an XINS-marked runnable installer image")
    parser.add_argument("--import", dest="imports", action="append", default=[], metavar="SYMBOL=LIBRARY")
    args = parser.parse_args()

    symbols = read_symbols(args.elf)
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

    entry_offset = symbols["entry"] - BASE
    bss_size = symbols["__bss_end"] - symbols["__bss_start"]
    if not payload or len(payload) > MAX_IMAGE:
        raise ValueError(f"image size must be between 1 and {MAX_IMAGE} bytes")
    if entry_offset < 0 or entry_offset >= len(payload):
        raise ValueError("entry must point inside the file image")
    if bss_size < 0 or len(payload) + bss_size > MAX_IMAGE:
        raise ValueError("image plus BSS exceeds the 1 MiB limit")
    if not 4096 <= args.stack_size <= 256 * 1024:
        raise ValueError("stack size must be between 4096 and 262144 bytes")

    imports = []
    seen = set()
    libraries = set()
    for spec in args.imports:
        if "=" not in spec:
            raise ValueError("imports must use SYMBOL=LIBRARY")
        symbol, library = spec.split("=", 1)
        symbol_bytes = symbol.encode("ascii")
        library_bytes = library.encode("ascii")
        slot_symbol = f"__merlin_import_{symbol}"
        if not symbol_bytes or len(symbol_bytes) > 31 or not library_bytes or len(library_bytes) > 31:
            raise ValueError("import symbol and library names must fit in 31 ASCII bytes")
        if library_bytes[-3:] != b".dl":
            raise ValueError("dynamic imports must name a .dl library")
        if symbol in seen:
            raise ValueError(f"duplicate imported symbol: {symbol}")
        if slot_symbol not in symbols:
            raise ValueError(f"ELF is missing import slot {slot_symbol}")
        slot_offset = symbols[slot_symbol] - BASE
        if slot_offset < 0 or slot_offset + 4 > len(payload) + bss_size:
            raise ValueError(f"import slot is outside the program image: {slot_symbol}")
        imports.append((symbol_bytes, library_bytes, slot_offset))
        seen.add(symbol)
        libraries.add(library)
    if len(imports) > 64:
        raise ValueError("at most 64 dynamic imports are supported")
    if len(libraries) > 1:
        raise ValueError("this loader version supports imports from one .dl library")

    if imports:
        header = HEADER_V2.pack(
            XINS_MAGIC if args.xins else MAGIC,
            2,
            HEADER_V2.size,
            len(payload),
            entry_offset,
            bss_size,
            args.stack_size,
            HEADER_V2.size + len(payload),
            len(imports),
        )
        import_table = b"".join(
            IMPORT.pack(library, symbol, slot) for symbol, library, slot in imports
        )
    else:
        header = HEADER_V1.pack(
            XINS_MAGIC if args.xins else MAGIC,
            1, HEADER_V1.size, len(payload), entry_offset, bss_size,
            args.stack_size
        )
        import_table = b""
    output = header + payload + import_table
    args.output.write_bytes(output)
    print(f"Wrote {args.output} ({len(output)} bytes)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"mkxf: {exc}")
