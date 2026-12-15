#!/usr/bin/env python3
"""Generate the few files the GLQuake core insists on at startup, so no Quake data (pak0.pak) is needed:
   gfx.wad (conchars only), gfx/palette.lmp, gfx/colormap.lmp, gfx/conback.lmp.
Usage: python3 make_boot_assets.py <out dir>   (e.g. .../assets/gamedata/cstrike)
Needs Pillow. The font is a stand-in 8x8 charset; replace gfx.wad's conchars with your own later."""
import os, struct, sys
from PIL import Image, ImageDraw, ImageFont

out = sys.argv[1]
os.makedirs(os.path.join(out, "gfx"), exist_ok=True)

# palette: 0 black (transparent in the font), 1-15 gray ramp (15 white), 16-31 gold ramp, 32-255 colour cube
pal = [(0, 0, 0)]
pal += [(int(i * 255 / 15),) * 3 for i in range(1, 16)]
pal += [(int(60 + 195 * i / 15), int(40 + 160 * i / 15), int(10 + 50 * i / 15)) for i in range(16)]
levels = [0, 51, 102, 153, 204, 255]
cube = [(r, g, b) for r in levels for g in levels for b in levels]          # 216
pal += cube[:224]
pal = (pal + [(255, 255, 255)] * 256)[:256]
open(os.path.join(out, "gfx", "palette.lmp"), "wb").write(bytes(c for rgb in pal for c in rgb))

def nearest(rgb):
    return min(range(256), key=lambda i: sum((pal[i][k] - rgb[k]) ** 2 for k in range(3)))

# colormap: 64 light levels (0 = full bright, 63 = dark), then 4 zero-ish bytes region is part of the table
cm = bytearray()
for lvl in range(64):
    f = 1.0 - lvl / 64.0
    cm += bytes(nearest(tuple(int(c * f) for c in pal[i])) for i in range(256))
cm[8192:8196] = b"\0\0\0\0"            # vid.fullbright = 256 - this -> no fullbright colours
open(os.path.join(out, "gfx", "colormap.lmp"), "wb").write(bytes(cm))

# conback: 320x200, dark blue-gray (the engine writes the version string into it)
dark = nearest((20, 24, 32))
open(os.path.join(out, "gfx", "conback.lmp"), "wb").write(struct.pack("<ii", 320, 200) + bytes([dark]) * (320 * 200))

# conchars: 16x16 grid of 8x8 glyphs; chars 0-127 white, 128-255 gold (the "selected" charset)
try:
    font = ImageFont.load_default(size=8)
except TypeError:
    font = ImageFont.load_default()
img = Image.new("L", (128, 128), 0)
d = ImageDraw.Draw(img)
for c in range(32, 127):
    d.text(((c % 16) * 8, (c // 16) * 8 - 1), chr(c), fill=255, font=font)
px = img.load()
data = bytearray(128 * 128)
for y in range(128):
    for x in range(128):
        v = px[x, y]
        if y < 64:
            data[y * 128 + x] = 15 if v > 100 else 0
    # rows 64..127 are the gold copy of rows 0..63
for y in range(64):
    for x in range(128):
        data[(y + 64) * 128 + x] = 31 if data[y * 128 + x] else 0
for c in (0x01, 0x02, 0x0d):          # a few control glyphs the console uses (bullet etc.): leave blank
    pass
# WAD2 with one lump
name = b"conchars" + b"\0" * 8
filepos = 12
info = struct.pack("<iiibbbb16s", filepos, len(data), len(data), 0x44, 0, 0, 0, name)   # 0x44 = TYP_QPIC-less raw ('D')
wad = b"WAD2" + struct.pack("<ii", 1, filepos + len(data)) + bytes(data) + info
open(os.path.join(out, "gfx.wad"), "wb").write(wad)
Image.frombytes("P", (128, 128), bytes(data)).save(os.path.join(os.environ.get("TMPDIR", "/tmp"), "conchars_preview.png"))
print("wrote boot assets to", out)
