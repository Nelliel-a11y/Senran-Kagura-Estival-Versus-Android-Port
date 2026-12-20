#!/usr/bin/env python3
"""make_touch_icons_gray.py <aerial-jump-dash.jpg> <attack-heavy-skills.jpg> <secret-henshin.jpg> <dpad-shuriken.jpg> [touch_icons_gray.png]

v87 grey-circle touch-button artwork supplied by Nelliel on 2026-12-16:

  1000255092_45_ft0v.png (2048x1152 JPEG, SHA-256
  bb5ca624ed325699ac3eb77b916d6d15ca0a1e5ec991d2e585ef1b41b38afe61),
  left to right: Aerial (two characters), Jump/Loncat (character + up
  arrow), Dash (character + chevrons).

  1000255091_46_mh5k.png (2048x2048 JPEG, SHA-256
  4e4a5ca6b734601b0376a1b3b57bc9257c2407c83c740ffcb6c77f74275046f6),
  top-left Attack (single katana), top-right Heavy Attack (crossed
  katanas), bottom-left Skill 1 (4-blade shuriken), bottom-right
  Skill 2 (8-blade shuriken).

  1000255093_47_ndhj.png (2048x1152 JPEG, SHA-256
  bd9e971335451d4398c1fd9e6a6a5b27263dac9ef0645b9c1351fd56d44f5c6c),
  left Secret (open scroll), right Henshin (tied/closed scroll; formerly labelled Shinobi).

  1000255098_48_f71w.png (1029x1085 JPEG, SHA-256
  2ebaeedd68791d8239b262c012ea2928372de139f65fe8f032a48b9c3f6bc006):
  the D-pad as a centred grey/white 4-blade shuriken with a centre dot
  on a white page (no grey circle).

The output is one RGBA atlas of eleven 256-pixel cells (v107 appends Frantic: Nelliel 1000255389_0_gytu.png 2048x2048 JPEG SHA-256 bb1dfa2f6d097dfe9679ee29cf7c77925fe1912a356a626f3e27a179bb631e19, grey circle crop (278,289)-(1770,1783) resized to one cell with circular alpha; first ten cells unchanged) in overlay.cpp's
TouchIconGray order: Attack, Heavy, Skill 1, Skill 2, Aerial, Jump,
Dash, Secret, Henshin, D-pad, Frantic. The first nine cells are the supplied
grey circles and white artwork themselves, not tinted masks; alpha is
the circle geometry (with a short antialiased rim), so the white
artwork inside each circle stays opaque and only the white page
outside is removed. The D-pad cell's alpha is the shuriken silhouette:
the exterior white page is flood-filled away at the artwork's faint
outline, keeping its white blades and centre dot.

Regenerate (offline, Pillow only):
    python3 make_touch_icons_gray.py /path/to/1000255092_45_ft0v.png \
        /path/to/1000255091_46_mh5k.png /path/to/1000255093_47_ndhj.png \
        /path/to/1000255098_48_f71w.png
which rewrites touch_icons_gray.png beside this script. runtime/build.py
embeds that PNG as touch_icons_gray_png.h for overlay.cpp.
"""
import hashlib
import math
from collections import deque
import os
import sys

from PIL import Image

CELL = 256
# (name, which sheet, circle crop box measured on that sheet)
ICONS = [
    ("attack", 1, (204, 204, 974, 974)),
    ("heavy", 1, (1074, 204, 1844, 974)),
    ("skill1", 1, (204, 1075, 974, 1845)),
    ("skill2", 1, (1074, 1075, 1844, 1845)),
    ("aerial", 0, (37, 259, 670, 892)),
    ("jump", 0, (708, 260, 1340, 892)),
    ("dash", 0, (1377, 259, 2010, 892)),
    ("secret", 2, (64, 115, 986, 1037)),
    ("henshin", 2, (1062, 115, 1984, 1037)),
    ("dpad", 3, (256, 196, 856, 796)),   # centred on the dot (556, 496)
]
SIZES = [(2048, 1152), (2048, 2048), (2048, 1152), (1029, 1085)]


def circle_cell(sheet, box):
    crop = sheet.crop(box).convert("RGB")
    w, h = crop.size
    if w != h:
        raise ValueError(f"circle crop {box} is {w}x{h}, expected square")
    # Alpha from the circle geometry at source resolution: opaque inside,
    # transparent outside, feathered over about two source pixels so the
    # rim stays smooth after the downscale to one cell. Building it per
    # row keeps this dependency-free apart from Pillow.
    alpha = Image.new("L", (w, h), 0)
    px = alpha.load()
    c = (w - 1) / 2.0
    r = w / 2.0 - 1.0
    feather = 2.0
    for y in range(h):
        dy = y - c
        for x in range(w):
            d = math.hypot(x - c, dy)
            if d <= r - feather:
                px[x, y] = 255
            elif d < r + feather:
                px[x, y] = round(255 * (r + feather - d) / (2 * feather))
    cell = crop.resize((CELL, CELL), Image.LANCZOS).convert("RGBA")
    cell.putalpha(alpha.resize((CELL, CELL), Image.LANCZOS))
    return cell


def dpad_cell(sheet, box):
    """White-page shuriken -> RGBA: flood the exterior page away.

    The blades are white like the page, separated only by the artwork's
    faint outline (luminance just under 245); pixels at/above 245 that
    connect to the crop border are page, everything else is artwork.
    """
    crop = sheet.crop(box).convert("RGB")
    lum = crop.convert("L")
    w, h = crop.size
    lp = lum.load()
    exterior = bytearray(w * h)
    queue = deque()
    for x in range(w):
        for y in (0, h - 1):
            if lp[x, y] >= 245 and not exterior[y * w + x]:
                exterior[y * w + x] = 1
                queue.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            if lp[x, y] >= 245 and not exterior[y * w + x]:
                exterior[y * w + x] = 1
                queue.append((x, y))
    while queue:
        x, y = queue.popleft()
        for xx, yy in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if 0 <= xx < w and 0 <= yy < h and not exterior[yy * w + xx] \
                    and lp[xx, yy] >= 245:
                exterior[yy * w + xx] = 1
                queue.append((xx, yy))
    alpha = Image.new("L", (w, h), 0)
    ap = alpha.load()
    for y in range(h):
        row = y * w
        for x in range(w):
            if not exterior[row + x]:
                ap[x, y] = 255
    cell = crop.resize((CELL, CELL), Image.LANCZOS).convert("RGBA")
    cell.putalpha(alpha.resize((CELL, CELL), Image.LANCZOS))
    return cell


def main(argv):
    if len(argv) not in (5, 6):
        sys.exit(__doc__)
    sheets = []
    for i, path in enumerate(argv[1:5]):
        data = open(path, "rb").read()
        print("source", path, len(data), "byte sha256",
              hashlib.sha256(data).hexdigest())
        sheet = Image.open(path).convert("RGB")
        if sheet.size != SIZES[i]:
            sys.exit(f"expected the {SIZES[i][0]}x{SIZES[i][1]} reference "
                     f"sheet, got {sheet.size}; the crop boxes are measured on it")
        sheets.append(sheet)
    out = argv[5] if len(argv) == 6 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "touch_icons_gray.png")
    atlas = Image.new("RGBA", (len(ICONS) * CELL, CELL), (0, 0, 0, 0))
    for k, (name, which, box) in enumerate(ICONS):
        atlas.paste(dpad_cell(sheets[which], box) if name == "dpad" else circle_cell(sheets[which], box), (k * CELL, 0))
        print(name, "sheet", which, "crop", box, "-> cell", k)
    atlas.save(out, optimize=True, compress_level=9)
    print("wrote", out, atlas.size, os.path.getsize(out), "byte")


if __name__ == "__main__":
    main(sys.argv)
