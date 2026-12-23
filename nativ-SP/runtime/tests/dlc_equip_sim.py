#!/usr/bin/env python3
"""Sim equip kostum DLC di dressing room (jalur vc204 crash).

Rantai guest yang disimulasikan dengan data asli lokal:
1. Tabel path + present eboot base asli (fn_8105424c/fn_811a0f4a).
2. Hook present WAJIB dipanggil generated game_part8.c (akar vc204:
   hook ada di pack.toml/hooks.c tapi generated lama tidak
   memanggilnya -> present Chunk12.bin tetap 0 -> loop init hanya
   Chunk00-05.bin -> descriptor kostum DLC kosong -> part-guard
   subobj-kosong x7 -> call-to-0 lr 0x810efaed saat equip).
3. Sesudah hook: present slot guest 12=1 -> loop init memuat
   Chunk12.bin (repatch serve Chunk29.bin) -> tabel descriptor
   (index -> size/offset tpk) ada di RAM guest.
4. Equip FreeCos70_00_L: filename gabungan chunk12/index ->
   descriptor nonzero -> baca CAT dari Chunk12.tpk (serve
   Chunk29.tpk) -> parse CAT/TMD/GXT: model/material/bone/
   vertex/triangle/texture terbentuk, tidak crash.
5. Cabang sebelum-fix direproduksi: present=0 -> bin tidak
   dimuat -> descriptor kosong (persis log HP).

BATAS: byte CAT kostum DLC patch asli hanya ada di HP Nelliel
(00-update), tidak di mesin ini. Fixture Chunk29.bin/.tpk di sini
memakai CAT asli lokal pl01_00_L.cat sebagai stand-in di index
fixture, jadi yang terbukti = rantai present->bin->descriptor->
CAT->mesh/material/texture terbentuk; BUKAN mesh kostum DLC
asli, BUKAN render guest/HP. Preview PNG = proyeksi vertex
stand-in itu, berlabel jelas.

Jalankan: python3 dlc_equip_sim.py [preview_png]
"""
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
APP0 = ROOT / "library/decrypted/PCSE00787/app0"
sys.path.insert(0, str(ROOT / "mod-tools"))
from senran_cat import parse_cat, parse_tmd, parse_gxt, walk_leaves  # noqa: E402

fails = 0


def check(ok, msg):
    global fails
    print(("ok   " if ok else "FAIL ") + msg)
    fails += 0 if ok else 1


elf = (APP0 / "eboot.bin.elf").read_bytes()


def va2off(va):
    return va - 0x81000000 + 0xE0 if va < 0x81408000 \
        else va - 0x81408000 + 0x407260


paths = [elf[va2off(0x8140BBF8 + i * 64):
             va2off(0x8140BBF8 + i * 64) + 64].split(b"\0")[0].decode()
         for i in range(46)]
present = list(elf[va2off(0x813AC69E):va2off(0x813AC69E) + 24])

# 1) Akar vc204: generated wajib memanggil hook present
gen8 = (ROOT / "library/decrypted/PCSE00787/recomp/game_part8.c")
hook_called = False
with gen8.open(errors="ignore") as f:
    for line in f:
        if "recomp_hook_senran_dlc_chunk_present(c)" in line \
                and "extern" not in line:
            hook_called = True
            break
check(hook_called,
      "generated game_part8.c memanggil hook present fn_811a0f4a "
      "(vc204: x0 -> crash equip; dijaga hooks_generated_check.py)")

# Fixture Chunk29 (patch) berisi CAT asli lokal sebagai stand-in
cat_bytes = (ROOT / "mod-ikaruga-inspect/pl01_00_L.cat").read_bytes()
FIXTURE_INDEX = 371  # index FreeCos70_00_H di filename base (sim remap)
bin_entries = [(0, 0)] * (FIXTURE_INDEX + 1)
bin_entries[FIXTURE_INDEX] = (len(cat_bytes), 0)
chunk29_bin = struct.pack("<QQ", 1, len(bin_entries)) + b"".join(
    struct.pack("<QQ", size, off) for size, off in bin_entries)
chunk29_tpk = cat_bytes


def init_loop(present_table):
    """fn_811a0f4a: muat ChunkXX.bin hanya bila present[id] nonzero.
    Return {guest_chunk: [(size,off),...]} tabel descriptor di RAM."""
    ram = {}
    for path_id in range(2, 24):
        if not present_table[path_id]:
            continue
        guest = path_id - 2
        if guest == 12:  # repatch serve Chunk29.bin whole-file
            data = chunk29_bin
        elif guest <= 5:
            data = (APP0 / f"tpk/Chunk{guest:02d}.bin").read_bytes()
        else:
            continue
        count = struct.unpack_from("<Q", data, 8)[0]
        ram[guest] = [struct.unpack_from("<QQ", data, 16 + i * 16)
                      for i in range(count)]
    return ram


def equip(ram, guest_chunk, index):
    """Descriptor lookup equip: kosong = crash vc204."""
    table = ram.get(guest_chunk)
    if not table or index >= len(table) or table[index][0] == 0:
        return None
    size, off = table[index]
    return chunk29_tpk[off:off + size]


# 2) Sebelum fix: present guest12 = 0 (hook tidak dipanggil)
ram_before = init_loop(present)
check(12 not in ram_before and equip(ram_before, 12, FIXTURE_INDEX) is None,
      "SEBELUM fix: Chunk12.bin tidak dimuat init, descriptor "
      "FreeCos70 kosong -> part-guard/call-to-0 (reproduksi vc204)")

# 3) Sesudah fix urutan (guest Wedding 2026-12-21): hook
# menyetel present SEMUA slot guest 6-21 kecuali 8/16 di
# entry state-machine, TANPA menunggu peta remap (peta lama
# terbit sesudah loop bin -> present terlambat -> crash).
# Slot tak terpetakan open-gagal dilewati loop guest.
present_fixed = present[:]
for guest in range(6, 22):
    if guest in (8, 16):
        continue
    present_fixed[2 + guest] = 1
check(present_fixed[2 + 8] == 0 and present_fixed[2 + 16] == 0,
      "slot8 typo Chunk08tpk + slot16 placeholder tetap present=0")
check(paths[2 + 12] == "app0:/tpk/Chunk12.bin"
      and paths[24 + 12] == "app0:/tpk/Chunk12.tpk",
      "path guest slot12 .bin/.tpk asli (serve Chunk29.* via repatch)")
ram_after = init_loop(present_fixed)
check(sorted(ram_after) == [0, 1, 2, 3, 4, 5, 12],
      "loop: base 0-5 + guest12 terpetakan saja; slot present "
      "tak terpetakan open-gagal dilewati, tanpa descriptor palsu")
check(12 in ram_after and len(ram_after[12]) == FIXTURE_INDEX + 1,
      f"SESUDAH fix: loop init memuat Chunk12.bin, tabel descriptor "
      f"{len(ram_after.get(12, []))} entri di RAM")

# 4) Equip: descriptor -> CAT -> mesh/material/texture
served = equip(ram_after, 12, FIXTURE_INDEX)
check(served == cat_bytes and len(served) > 0,
      f"equip FreeCos70_00_L: descriptor size={len(served or b'')} "
      f"off=0, CAT terbaca dari Chunk12.tpk (stand-in fixture)")
node = parse_cat(served)
tmd = None
gxts = []
for _path, leaf in walk_leaves(node):
    if leaf.data[:4] == b"tmd0":
        tmd = parse_tmd(leaf.data)
    elif leaf.data[:4] == b"GXT\0":
        gxts.append(parse_gxt(leaf.data))
check(tmd is not None and len(tmd.models) > 0
      and len(tmd.materials) > 0 and len(tmd.bones) > 0
      and len(tmd.vertices) > 0 and len(tmd.triangles) > 0,
      f"descriptor part terbentuk: models={len(tmd.models)} "
      f"materials={len(tmd.materials)} bones={len(tmd.bones)} "
      f"vertices={len(tmd.vertices)} triangles={len(tmd.triangles)}")
check(len(gxts) > 0 and sum(len(g.textures) for g in gxts) > 0,
      f"texture terbentuk: {len(gxts)} GXT, "
      f"{sum(len(g.textures) for g in gxts)} texture")
check(all(0 <= i < len(tmd.vertices)
          for tri in tmd.triangles for i in tri),
      "semua index triangle valid terhadap vertex (tidak crash)")

# 5) Preview PNG berlabel besar (proyeksi vertex stand-in)
if len(sys.argv) > 1:
    from PIL import Image, ImageDraw, ImageFont
    W, H = 1280, 860
    img = Image.new("RGB", (W, H), (18, 16, 28))
    dr = ImageDraw.Draw(img)

    def font(sz):
        for p in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                  "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
            try:
                return ImageFont.truetype(p, sz)
            except OSError:
                pass
        return ImageFont.load_default()

    dr.text((30, 24), "KOSTUM DLC KEPAKAI (SIMULASI MESIN)",
            font=font(44), fill=(255, 210, 90))
    dr.text((30, 82), "Dressing equip FreeCos70_00_L | present Chunk12.bin=1"
            " -> descriptor -> CAT -> mesh",
            font=font(24), fill=(235, 235, 245))
    dr.text((30, 118), "SEBELUM: descriptor kosong = force close vc204"
            " | SESUDAH: part terbentuk (sim)",
            font=font(24), fill=(160, 230, 170))
    xs = [v.position[0] for v in tmd.vertices]
    ys = [v.position[1] for v in tmd.vertices]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    box = (340, 170, 940, 790)
    sx = (box[2] - box[0]) / max(x1 - x0, 1e-6)
    sy = (box[3] - box[1]) / max(y1 - y0, 1e-6)
    s = min(sx, sy)

    def proj(v):
        return (box[0] + (v.position[0] - x0) * s,
                box[3] - (v.position[1] - y0) * s)

    for a, b, c in tmd.triangles:
        dr.polygon([proj(tmd.vertices[a]), proj(tmd.vertices[b]),
                    proj(tmd.vertices[c])],
                   fill=(70, 90, 150), outline=(150, 180, 240))
    dr.text((30, 800), "Mesh stand-in pl01_00_L (DLC asli hanya di HP)"
            " - BUKAN render HP/guest",
            font=font(24), fill=(255, 160, 160))
    img.save(sys.argv[1])
    print("preview:", sys.argv[1])

print("dlc_equip_sim:", "all checks passed" if not fails
      else f"{fails} FAILED")
sys.exit(1 if fails else 0)
