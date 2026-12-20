#!/usr/bin/env python3
"""make_touch_icons.py <reference.jpg> [touch_icons.png]: the v86 touch-button icon masks.

Provenance: Nelliel's own reference sheet, supplied 2026-12-16 as
1000255080_42_gtoy.jpg (2048x1152 JPEG, SHA-256
ce18a4c601fca8a7ed565936f17ae1167b8b7840739a9a5e16487740b3480761):
black detailed katana / crossed katana / katana and 3-, 4- and 8-blade
shuriken on white, in a 3x2 grid. The mockup Nelliel approved
(desain-tombol-katana-shuriken-v2.png) maps them Attack / Aerial / Heavy /
Skill 1 / Skill 2 / Secret. Heavy reuses the single-katana mask drawn
visibly smaller in overlay.cpp, so only five masks are stored, in this
order (overlay.cpp's TouchIcon enum is the same list):

    0 katana (Attack, and Heavy smaller)   grid top-left
    1 crossed katana (Aerial)              grid top-middle
    2 3-blade shuriken (Skill 1)           grid bottom-left
    3 4-blade shuriken (Skill 2)           grid bottom-middle
    4 8-blade shuriken (Secret)            grid bottom-right

touch_icons.png is one 8-bit grey image: five 224-pixel cells in a row,
each cell the icon's coverage (alpha). Black ink becomes opaque, the
white paper -- including the icons' own white detail lines (blade
highlight, grip diamonds, hub holes) -- becomes transparent, so the
overlay tints the mask black over the light button fill and the detail
shows as light lines, exactly as on the sheet. Levels 245..40 map to
0..255 to drop JPEG paper noise without thinning the ink.

The 3-blade shuriken's hub is not at its bounding-box centre (hub centre
about (359.5, 909.5) in sheet pixels, bbox (163, 658)-(602, 1076)), so
it is padded asymmetrically into its square with the hub at the square's
centre; the 4- and 8-blade hubs already sit at their bbox centres.
Crop boxes below are the ink bounding boxes measured on the sheet.

Regenerate (offline, Pillow only):
    python3 make_touch_icons.py /path/to/1000255080_42_gtoy.jpg
which rewrites touch_icons.png beside this script. runtime/build.py
embeds that PNG as touch_icons_png.h for overlay.cpp, like prompts.png.
"""
import hashlib
import os
import sys

from PIL import Image

CELL, CONTENT, COLS = 224, 208, 5
# (name, ink bbox on the sheet as PIL crop box, hub centre or None)
ICONS = [
    ("katana", (139, 54, 603, 569), None),
    ("crossed", (780, 54, 1268, 569), None),
    ("shuriken3", (163, 658, 603, 1077), (359.5, 909.5)),
    ("shuriken4", (792, 636, 1256, 1098), None),
    ("shuriken8", (1442, 636, 1908, 1099), None),
]


def alpha_mask(crop):
    """Black-on-white crop -> coverage: luminance 245+ transparent, 40- opaque."""
    lut = [0 if v >= 245 else 255 if v <= 40 else round((245 - v) * 255 / 205)
           for v in range(256)]
    return crop.point(lut)


def main(argv):
    if len(argv) not in (2, 3):
        sys.exit(__doc__)
    src = argv[1]
    out = argv[2] if len(argv) == 3 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "touch_icons.png")
    data = open(src, "rb").read()
    print("source", src, len(data), "byte sha256", hashlib.sha256(data).hexdigest())
    sheet = Image.open(src).convert("L")
    if sheet.size != (2048, 1152):
        sys.exit(f"expected the 2048x1152 reference sheet, got {sheet.size}; "
                 "the crop boxes below are measured on it")
    atlas = Image.new("L", (COLS * CELL, CELL), 0)
    for k, (name, box, hub) in enumerate(ICONS):
        mask = alpha_mask(sheet.crop(box))
        if hub is not None:
            # square whose centre is the hub: side = twice the farthest reach
            hx, hy = hub[0] - box[0], hub[1] - box[1]
            side = int(round(2 * max(hx, hy, mask.width - hx, mask.height - hy)))
            square = Image.new("L", (side, side), 0)
            square.paste(mask, (int(round(side / 2 - hx)), int(round(side / 2 - hy))))
        else:
            side = max(mask.size)
            square = Image.new("L", (side, side), 0)
            square.paste(mask, ((side - mask.width) // 2, (side - mask.height) // 2))
        cell = square.resize((CONTENT, CONTENT), Image.LANCZOS)
        atlas.paste(cell, (k * CELL + (CELL - CONTENT) // 2, (CELL - CONTENT) // 2))
        print(name, "crop", box, "square", side, "-> cell", k)
    atlas.save(out, optimize=True, compress_level=9)
    print("wrote", out, atlas.size, os.path.getsize(out), "byte")


if __name__ == "__main__":
    main(sys.argv)
