#!/usr/bin/env python3
"""Installer icons from the FlightCore Simulations logo (flightcore_logo.png: dark mark and wordmark on light grey).

Writes into <out>:
  mark.png        the mark alone, dark on transparent (1024 px tall), for the installer windows
  logo.ico        the same mark for the Windows window (drawn at 56 px)
  icon_1024.png   app icon: the mark on a light rounded tile
  AppIcon.icns    macOS app icon (iconutil)
  app.ico         Windows app icon
Usage: make_icon.py <out folder> [logo.png]
"""
import os
import subprocess
import sys
from PIL import Image, ImageDraw, ImageFilter

out = sys.argv[1]
source = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "flightcore_logo.png")
INK = (29, 29, 29)          # the logo's dark grey
PAPER = (230, 230, 230)     # the logo's background

# ---- the mark: dark pixels above its lower edge (the wordmark starts under the mark's lower-left edge) ----
logo = Image.open(source).convert("L")
w, h = logo.size
px = logo.load()
# corners of the mark in the 1956 x 1702 artwork: tip (437, 764), top right (1284, 274), bottom right (1284, 1253)
sx, sy = w / 1956.0, h / 1702.0
tip_x, tip_y, right_x, bottom_y = 437 * sx, 764 * sy, 1284 * sx, 1253 * sy
slope = (bottom_y - tip_y) / (right_x - tip_x)
box = (int(tip_x) - 6, int(274 * sy) - 6, int(right_x) + 6, int(bottom_y) + 6)
alpha = Image.new("L", (box[2] - box[0], box[3] - box[1]), 0)
ap = alpha.load()
for y in range(box[1], box[3]):
    for x in range(box[0], box[2]):
        if y > tip_y + (x - tip_x) * slope + 4 * sy:      # below the mark: the wordmark
            continue
        value = (PAPER[0] - px[x, y]) / float(PAPER[0] - INK[0])
        ap[x - box[0], y - box[1]] = max(0, min(255, int(round(value * 255))))
alpha = alpha.crop(alpha.getbbox())
mark = Image.new("RGBA", alpha.size, INK + (0,))
mark.putalpha(alpha)

os.makedirs(out, exist_ok=True)
scale = 1024.0 / mark.height
mark_big = mark.resize((int(round(mark.width * scale)), 1024), Image.LANCZOS)
mark_big.save(os.path.join(out, "mark.png"))

def square_mark(size, fill=0.86):
    """The mark centred on a transparent square, fill = height share."""
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    mh = int(round(size * fill))
    m = mark.resize((max(1, int(round(mark.width * mh / mark.height))), mh), Image.LANCZOS)
    canvas.alpha_composite(m, ((size - m.width) // 2, (size - mh) // 2))
    return canvas

square_mark(256).save(os.path.join(out, "logo.ico"), sizes=[(32, 32), (48, 48), (64, 64), (96, 96), (128, 128), (256, 256)])

# ---- app icon: light rounded tile (macOS grid: 824 px tile in 1024), soft shadow, the mark ----
S = 1024
icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
ImageDraw.Draw(shadow).rounded_rectangle([100, 112, S - 100, S - 88], radius=185, fill=(0, 0, 0, 90))
icon.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(14)))
tile = Image.new("RGBA", (S, S))
td = ImageDraw.Draw(tile)
for y in range(S):                                  # subtle top-to-bottom shading around the logo grey
    t = y / S
    g = int(244 - 26 * t)
    td.line([(0, y), (S, y)], fill=(g, g, g, 255))
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle([100, 100, S - 100, S - 100], radius=185, fill=255)
icon.paste(tile, (0, 0), mask)
mh = 560
m = mark.resize((int(round(mark.width * mh / mark.height)), mh), Image.LANCZOS)
# optical centre: the mark's mass sits right of its bounding box centre, nudge it left
icon.alpha_composite(m, ((S - m.width) // 2 - 18, (S - mh) // 2))
icon.save(os.path.join(out, "icon_1024.png"))

iconset = os.path.join(out, "AppIcon.iconset")
os.makedirs(iconset, exist_ok=True)
for size in (16, 32, 128, 256, 512):
    icon.resize((size, size), Image.LANCZOS).save(os.path.join(iconset, f"icon_{size}x{size}.png"))
    icon.resize((size * 2, size * 2), Image.LANCZOS).save(os.path.join(iconset, f"icon_{size}x{size}@2x.png"))
subprocess.run(["iconutil", "-c", "icns", iconset, "-o", os.path.join(out, "AppIcon.icns")], check=True)
# Windows: the tile fills more of the square (no macOS grid margin)
win = icon.crop((84, 84, S - 84, S - 84)).resize((256, 256), Image.LANCZOS)
win.save(os.path.join(out, "app.ico"), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
print("icons written to", out)
