#!/usr/bin/env python3
"""make_touch_icons_gray.py <aerial-jump-dash> <attack-heavy-skills> <secret-henshin> <dpad-shuriken-lama> <frantic> <guard-lock> <dpad-baru-transparan> [touch_icons_gray.png]

Grey-circle touch-button artwork supplied by Nelliel:

  1000255092_45_ft0v.png (2048x1152 JPEG, SHA-256
  bb5ca624ed325699ac3eb77b916d6d15ca0a1e5ec991d2e585ef1b41b38afe61),
  left to right: Aerial (two characters), Jump/Loncat (character + up
  arrow), Dash (character + chevrons). (v87, 2026-12-16)

  1000255091_46_mh5k.png (2048x2048 JPEG, SHA-256
  4e4a5ca6b734601b0376a1b3b57bc9257c2407c83c740ffcb6c77f74275046f6),
  top-left Attack (single katana), top-right Heavy Attack (crossed
  katanas), bottom-left Skill 1 (4-blade shuriken), bottom-right
  Skill 2 (8-blade shuriken).

  1000255093_47_ndhj.png (2048x1152 JPEG, SHA-256
  bd9e971335451d4398c1fd9e6a6a5b27263dac9ef0645b9c1351fd56d44f5c6c),
  left Secret (open scroll), right Henshin (tied/closed scroll).

  D-pad BARU Nelliel 2026-12-21 (1000258262_11_nbwl.jpg, bentuk salib
  abu-150/putih tanpa lingkaran plate; aset transparan hasil proses
  ui/dpad_baru_abu150.png 2020x2020) menggantikan shuriken lama
  1000255098_48_f71w di sel D-pad. Akar vc199 D-pad tidak keganti:
  aset baru hanya masuk preview, sel atlas masih shuriken lama.

  1000255389_0_gytu.png (2048x2048 JPEG, SHA-256
  bb1dfa2f6d097dfe9679ee29cf7c77925fe1912a356a626f3e27a179bb631e19):
  Frantic (v107), grey circle crop (278,289)-(1770,1783).

  1000258256_8_wfuj.png (2048x1152 JPEG, SHA-256
  d9a4fc86d7969f1a678aa31d718056b2a0c4fed9de0263a25d2cdecf20aec0e1):
  Guard/Block shield (left) and Lock target (right) on grey circles
  (v197, 2026-12-21).

The output is one RGBA atlas of thirteen 256-pixel cells in
overlay.cpp's TouchIconGray order: Attack, Heavy, Skill 1, Skill 2,
Aerial, Jump, Dash, Secret, Henshin, D-pad, Frantic, Guard, Lock.
Alpha is the circle geometry (short antialiased rim), so the white
artwork inside each circle stays opaque and only the white page
outside is removed. The D-pad cell's alpha is the shuriken silhouette:
the exterior white page is flood-filled away at the artwork's faint
outline, keeping its white blades and centre dot.

v197 warna sama: the supplied sheets' grey circles differ per sheet
(median grey 98 attack/heavy/skills, 132 Frantic, 145 secret/henshin,
148 guard/lock, 157 aerial/jump/dash), so every circle cell's grey
background is normalised to grey 150 (the preview's grey) with a
piecewise luminance remap that keeps white artwork white and the
shading order; hue is preserved by scaling RGB by the luminance
ratio. The D-pad cell is exempt: its grey is the shuriken's outline
on transparent, and overlay.cpp draws the grey-150 circle behind it
in Mobile mode, so normalising it would camouflage the blades.

Regenerate (offline, Pillow only):
    python3 make_touch_icons_gray.py /path/to/1000255092_45_ft0v.png \
        /path/to/1000255091_46_mh5k.png /path/to/1000255093_47_ndhj.png \
        /path/to/1000255098_48_f71w.png /path/to/1000255389_0_gytu.png \
        /path/to/1000258256_8_wfuj.png ui/dpad_baru_abu150.png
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
    ("dpad", 6, (0, 0, 2020, 2020)),   # vc200: salib baru Nelliel, transparan, tanpa plate
    ("frantic", 4, (278, 289, 1770, 1783)),   # v107: 1492x1494, resized to the cell
    ("guard", 5, (64, 116, 985, 1037)),   # v197 shield, bbox centre (524, 576)
    ("lock", 5, (1062, 116, 1983, 1037)),   # v197 target, bbox centre (1523, 576)
]
SIZES = [(2048, 1152), (2048, 2048), (2048, 1152), (1029, 1085),
         (2048, 2048), (2048, 1152), (2020, 2020)]
GREY = 150   # v197: the one Mobile button grey (preview warna sama)


def circle_cell(sheet, box):
    crop = sheet.crop(box).convert("RGB")
    w, h = crop.size
    if w != h:
        # Frantic's measured crop is 1492x1494: resize to the cell and
        # take the circular alpha in cell space (as the v107 cell was made).
        cell = crop.resize((CELL, CELL), Image.LANCZOS).convert("RGBA")
        alpha = Image.new("L", (CELL, CELL), 0)
        px = alpha.load()
        c, r, feather = (CELL - 1) / 2.0, CELL / 2.0 - 1.0, 1.0
        for y in range(CELL):
            for x in range(CELL):
                d = math.hypot(x - c, y - c)
                if d <= r - feather:
                    px[x, y] = 255
                elif d < r + feather:
                    px[x, y] = round(255 * (r + feather - d) / (2 * feather))
        cell.putalpha(alpha)
        return cell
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


def normalize_grey(cell):
    """Remap a circle cell's grey background to GREY (v197 warna sama).

    The background grey is the median of the opaque grey-ish pixels;
    luminance is remapped piecewise (background -> GREY, white -> 255,
    black -> 0, order preserved) and RGB scaled by the luminance
    ratio so coloured artwork keeps its hue. Alpha is untouched.
    Returns (cell, median_before)."""
    px = list(cell.getdata())
    greys = sorted(p[0] for p in px if p[3] > 200
                   and max(p[:3]) - min(p[:3]) <= 12 and 60 < p[0] < 230)
    med = greys[len(greys) // 2]
    out = []
    for r, g, b, a in px:
        lum = (r + g + b) / 3.0
        if lum <= 0:
            out.append((r, g, b, a))
            continue
        mapped = (lum * GREY / med if lum <= med
                  else GREY + (lum - med) * (255 - GREY) / (255 - med))
        k = mapped / lum
        out.append((min(255, round(r * k)), min(255, round(g * k)),
                    min(255, round(b * k)), a))
    cell.putdata(out)
    return cell, med


def dpad_cell(sheet, box):
    """vc200: transparent cross artwork -> resize to cell as-is."""
    if sheet.mode == "RGBA":
        return sheet.crop(box).resize((CELL, CELL), Image.LANCZOS)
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
    if len(argv) not in (8, 9):
        sys.exit(__doc__)
    sheets = []
    for i, path in enumerate(argv[1:8]):
        data = open(path, "rb").read()
        print("source", path, len(data), "byte sha256",
              hashlib.sha256(data).hexdigest())
        sheet = Image.open(path).convert("RGBA" if i == 6 else "RGB")
        if sheet.size != SIZES[i]:
            sys.exit(f"expected the {SIZES[i][0]}x{SIZES[i][1]} reference "
                     f"sheet, got {sheet.size}; the crop boxes are measured on it")
        sheets.append(sheet)
    out = argv[8] if len(argv) == 9 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "touch_icons_gray.png")
    atlas = Image.new("RGBA", (len(ICONS) * CELL, CELL), (0, 0, 0, 0))
    for k, (name, which, box) in enumerate(ICONS):
        if name == "dpad":
            cell, med = dpad_cell(sheets[which], box), None   # exempt, see docstring
        else:
            cell, med = normalize_grey(circle_cell(sheets[which], box))
        atlas.paste(cell, (k * CELL, 0))
        print(name, "sheet", which, "crop", box, "-> cell", k,
              "grey", med, "->", GREY if med is not None else "exempt")
    atlas.save(out, optimize=True, compress_level=9)
    print("wrote", out, atlas.size, os.path.getsize(out), "byte")


if __name__ == "__main__":
    main(sys.argv)
