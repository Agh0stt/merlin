#!/usr/bin/env python3
"""Generate antialiased 4-bit MerlinOS terminal and UI font atlases."""

from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
FONT_DIR = Path("/usr/share/fonts/truetype/dejavu")


def packed_coverage(image: Image.Image) -> bytes:
    """Pack two 4-bit grayscale coverage values into each byte."""
    pixels = image.load()
    packed = bytearray()
    for y in range(image.height):
        for x in range(0, image.width, 2):
            left = (pixels[x, y] + 8) // 17
            right = (pixels[x + 1, y] + 8) // 17 if x + 1 < image.width else 0
            packed.append(((left & 15) << 4) | (right & 15))
    return bytes(packed)


def main() -> None:
    mono_font = ImageFont.truetype(str(FONT_DIR / "DejaVuSansMono.ttf"), 28)
    ui_font = ImageFont.truetype(str(FONT_DIR / "DejaVuSans.ttf"), 32)

    mono = bytearray()
    ui = bytearray()
    for code in range(128):
        character = chr(code)

        mono_large = Image.new("L", (20, 36), 0)
        if 32 <= code < 127:
            ImageDraw.Draw(mono_large).text((0, -3), character,
                font=mono_font, fill=255)
        mono.extend(packed_coverage(mono_large.resize((10, 18), Image.Resampling.LANCZOS)))

        ui_large = Image.new("L", (32, 44), 0)
        if 32 <= code < 127:
            ImageDraw.Draw(ui_large).text((0, 32), character,
                font=ui_font, fill=255, anchor="ls")
        advance = max(1, min(16, round(ui_font.getlength(character) / 2)))
        ui.append(advance)
        ui.extend(packed_coverage(ui_large.resize((16, 22), Image.Resampling.LANCZOS)))

    out = ROOT / "assets/fonts"
    out.mkdir(parents=True, exist_ok=True)
    (out / "merlin-mono-10x18-4bpp.bin").write_bytes(mono)
    (out / "dejavu-sans-ui-16x22-4bpp.bin").write_bytes(ui)
    print(f"Wrote {len(mono)} bytes of terminal font and {len(ui)} bytes of UI font")


if __name__ == "__main__":
    main()
