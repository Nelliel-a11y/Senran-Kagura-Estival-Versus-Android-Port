#!/usr/bin/env python3
"""Restore runtime PNG assets stored as .png.b64 text in this repository.

The snapshot push used for this repo carries UTF-8 text only, so the four
PNGs the runtime build embeds are stored base64-encoded beside their
original paths. Run once after cloning, before building libmain:

    python3 tools/restore_binary_assets.py
"""
import base64
import gzip
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = [
    "nativ-SP/runtime/ui/touch_icons.png",
    "nativ-SP/runtime/ui/touch_icons_gray.png",
    "nativ-SP/runtime/ui/settings_skin.png",
    "nativ-SP/third_party/kenney-prompts/prompts.png",
]


def main():
    for rel in ASSETS:
        src = os.path.join(ROOT, rel + ".b64")
        dst = os.path.join(ROOT, rel)
        if not os.path.isfile(src):
            print("missing", src)
            return 1
        with open(src, "rb") as f:
            data = base64.b64decode(f.read())
        with open(dst, "wb") as f:
            f.write(data)
        print("restored", rel, len(data), "byte")
    # Generated FSR shader header, stored gzipped+base64 (too large for one push).
    rel = "nativ-SP/runtime/gfx/fsr_shaders.h"
    src = os.path.join(ROOT, rel + ".gz.b64")
    if not os.path.isfile(src):
        print("missing", src)
        return 1
    with open(src, "rb") as f:
        data = gzip.decompress(base64.b64decode(f.read()))
    with open(os.path.join(ROOT, rel), "wb") as f:
        f.write(data)
    print("restored", rel, len(data), "byte")
    return 0


if __name__ == "__main__":
    sys.exit(main())
