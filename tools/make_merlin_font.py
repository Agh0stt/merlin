#!/usr/bin/env python3
"""Rasterize the supplied MS Sans Serif WOFF as a compact 4bpp UI atlas."""

from __future__ import annotations

import io
import struct
import zlib
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
FONT_DIR = ROOT / "assets" / "fonts"
SOURCE = FONT_DIR / "ms-sans-serif-1.woff"
OUTPUT = FONT_DIR / "ms-sans-serif-ui-16x16-4bpp.bin"
WIDTH = 16
HEIGHT = 16
GLYPH_BYTES = 1 + (WIDTH * HEIGHT // 2)


def checksum(data: bytes) -> int:
    padded = data + b"\0" * ((-len(data)) & 3)
    return sum(struct.unpack(f">{len(padded) // 4}I", padded)) & 0xFFFFFFFF


def woff_to_sfnt(raw: bytes) -> tuple[bytes, int]:
    if len(raw) < 44:
        raise ValueError("WOFF header is truncated")
    (signature, flavor, declared_length, count, reserved, total_size,
     _major, _minor, _meta_offset, _meta_length, _meta_orig_length,
     _private_offset, _private_length) = struct.unpack_from(">4s4sIHHIHHIIIII", raw)
    if signature != b"wOFF" or reserved != 0:
        raise ValueError("input is not a supported WOFF 1 font")
    if declared_length > len(raw) or count == 0:
        raise ValueError("invalid WOFF table directory")

    tables: dict[bytes, bytes] = {}
    fs_type = 0
    for i in range(count):
        tag, offset, compressed_len, original_len, _table_checksum = struct.unpack_from(
            ">4sIIII", raw, 44 + i * 20
        )
        if offset + compressed_len > len(raw):
            raise ValueError(f"WOFF table {tag!r} exceeds file")
        compressed = raw[offset:offset + compressed_len]
        table = zlib.decompress(compressed) if compressed_len < original_len else compressed
        if len(table) != original_len:
            raise ValueError(f"WOFF table {tag!r} has a bad uncompressed size")
        tables[tag] = table
        if tag == b"OS/2" and len(table) >= 10:
            fs_type = struct.unpack_from(">H", table, 8)[0]

    ordered = sorted(tables.items())
    table_count = len(ordered)
    power = 1 << (table_count.bit_length() - 1)
    search_range = power * 16
    entry_selector = power.bit_length() - 1
    range_shift = table_count * 16 - search_range
    offset = 12 + table_count * 16
    records: list[tuple[bytes, int, int, bytes]] = []
    for tag, table in ordered:
        offset = (offset + 3) & ~3
        content = bytearray(table)
        if tag == b"head" and len(content) >= 12:
            content[8:12] = b"\0\0\0\0"
        records.append((tag, checksum(bytes(content)), offset, bytes(content)))
        offset += len(content)

    output = bytearray((offset + 3) & ~3)
    struct.pack_into(">4sHHHH", output, 0, flavor, table_count,
                     search_range, entry_selector, range_shift)
    for i, (tag, table_sum, table_offset, table) in enumerate(records):
        struct.pack_into(">4sIIII", output, 12 + i * 16,
                         tag, table_sum, table_offset, len(table), 0)
        output[table_offset:table_offset + len(table)] = table

    head_offset = next((r[2] for r in records if r[0] == b"head"), None)
    if head_offset is None:
        raise ValueError("WOFF has no head table")
    adjustment = (0xB1B0AFBA - checksum(bytes(output))) & 0xFFFFFFFF
    struct.pack_into(">I", output, head_offset + 8, adjustment)
    if total_size and total_size != len(output):
        raise ValueError("WOFF totalSfntSize does not match its tables")
    return bytes(output), fs_type


def pack_alpha(image: Image.Image) -> bytes:
    pixels = image.load()
    result = bytearray()
    for y in range(HEIGHT):
        for x in range(0, WIDTH, 2):
            left = (pixels[x, y] + 8) // 17
            right = (pixels[x + 1, y] + 8) // 17
            result.append((left << 4) | right)
    return bytes(result)


def main() -> None:
    sfnt, fs_type = woff_to_sfnt(SOURCE.read_bytes())
    # fsType bit 1 is Restricted License Embedding. Refuse to bundle a font
    # whose own metadata explicitly forbids embedding.
    if fs_type & 0x0002:
        raise SystemExit("font metadata marks this file as restricted for embedding")
    font = ImageFont.truetype(io.BytesIO(sfnt), 15)
    atlas = bytearray()
    for code in range(128):
        char = chr(code)
        advance = max(1, min(WIDTH, round(font.getlength(char)))) if code >= 32 else 0
        glyph = Image.new("L", (WIDTH, HEIGHT), 0)
        if 32 <= code <= 126:
            ImageDraw.Draw(glyph).text((0, 13), char, font=font,
                                       fill=255, anchor="ls")
        atlas.append(advance)
        atlas.extend(pack_alpha(glyph))
    if len(atlas) != 128 * GLYPH_BYTES:
        raise AssertionError("font atlas has an unexpected size")
    OUTPUT.write_bytes(atlas)
    print(f"Wrote {OUTPUT.name}: {len(atlas)} bytes; OS/2 fsType=0x{fs_type:04x}")


if __name__ == "__main__":
    main()
