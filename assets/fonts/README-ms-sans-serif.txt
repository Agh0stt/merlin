Merlin UI glyph atlas
====================

`ms-sans-serif-1.woff` is the MS Sans Serif 1 file supplied by the project
maintainer from OnlineWebFonts.com. `ms-sans-serif-ui-16x16-4bpp.bin` is a
16 by 16, 4-bit raster atlas generated from it for Merlin's framebuffer UI.

Attribution: OnlineWebFonts.com, “MS Sans Serif 1”,
http://www.onlinewebfonts.com/ . The supplied archive identifies the font as
CC BY 4.0; its complete license text is retained in
`onlinewebfonts-license.txt`.

The supplied font reports OS/2 `fsType=0x0004` (preview and print embedding).
Merlin uses only pre-rasterized glyphs to display UI text; it does not install
or expose the font as an editable font resource.

Regenerate the atlas in the project's WSL environment with:

    python3 tools/make_merlin_font.py
