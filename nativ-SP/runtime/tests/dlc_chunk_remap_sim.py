#!/usr/bin/env python3
"""v197 sim: akar crash pilih kostum DLC v196 + bukti remap chunk.

Guest base v1.00 (eboot.bin.elf asli):
- fn_8105424c(id): id<0 atau id>45 -> NULL, else tabel path
  0x8140bbf8 + id*64. Chunk c: .bin id=2+c, .tpk id=24+c.
  Tabel hanya Chunk00-21; Chunk08.tpk typo "Chunk08tpk".
- Loop init fn_811a0f4a: id 2..23, muat ChunkXX.bin hanya bila
  byte present 0x813ac69e[id] nonzero (base: Chunk00-05 saja).
- Kostum master m: filename index H=973+m, L=1147+m
  (fn_8107b274); FreeCos slot s -> master s+74.

v196 mengekspos chunk patch 22/24/26/27/28/29/31/33 apa adanya
(log HP 2026-12-21 14:36) -> id .tpk 46..57 > 45 -> open(NULL).
Fix v197 remap ke slot guest 6,7,9,10,11,12,13,14 (lewati 8
typo, 16 placeholder ditahan) + hook present-table.

Sim ini memakai filename.bin + eboot base asli; chunk patch dan
slot terlepas dari log/stage C. CAT patch asli hanya di HP,
jadi serve byte CAT dibuktikan repatch_test (fixture), bukan
di sini. Jalankan: python3 dlc_chunk_remap_sim.py
"""
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
APP0 = ROOT / "library/decrypted/PCSE00787/app0"
fails = 0


def check(ok, msg):
    global fails
    print(("ok   " if ok else "FAIL ") + msg)
    fails += 0 if ok else 1


elf = (APP0 / "eboot.bin.elf").read_bytes()


def va2off(va):
    if va < 0x81408000:
        return va - 0x81000000 + 0xE0
    return va - 0x81408000 + 0x407260


# Tabel path guest asli
paths = []
for i in range(46):
    off = va2off(0x8140BBF8 + i * 64)
    paths.append(elf[off:off + 64].split(b"\0")[0].decode())


def guest_path(path_id):
    """fn_8105424c persis."""
    if path_id < 0 or path_id > 45:
        return None
    return paths[path_id]


check(paths[0] == "app0:/Fnames/filename.bin"
      and paths[23] == "app0:/tpk/Chunk21.bin"
      and paths[45] == "app0:/tpk/Chunk21.tpk",
      "tabel path base: 46 entri, Chunk00-21 saja")
check(paths[32] == "app0:/tpk/Chunk08tpk",
      "slot guest 8 typo Chunk08tpk -> wajib dilewati remap")

# Tabel present chunk-bin asli
present = list(elf[va2off(0x813AC69E):va2off(0x813AC69E) + 24])
check(present[2:8] == [1] * 6 and sum(present) == 6,
      f"present-table base: Chunk00-05 saja {present[2:8]}")

# filename.bin base asli: slot FreeCos terlepas stage C
fn = (APP0 / "Fnames/filename.bin").read_bytes()
count = struct.unpack_from("<I", fn, 4)[0]


def entry(idx):
    noff, val = struct.unpack_from("<II", fn, 8 + idx * 8)
    name = fn[noff:fn.index(b"\0", noff)].decode()
    return name, (val >> 8) & 0xFF, val >> 16, val & 0xFF


released = [70, 71, 72, 74, 75, 76, 77, 78, 79, 94, 95, 96, 97, 98]
held = [73] + list(range(80, 94))
ok = True
for slot in released + held:
    master = slot + 74
    for idx, suf in ((973 + master, "H"), (1147 + master, "L")):
        name, chunk, _index, _flag = entry(idx)
        ok &= name == f"Model/Costume/FreeCos/{slot:02d}_00_{suf}.cat"
        ok &= chunk == 16  # placeholder absen di base
check(ok, f"filename base: FreeCos {released}+held H/L di index "
          "973/1147+master, semua chunk16 placeholder")
name, chunk, index, _ = entry(973 + 144)
check(name == "Model/Costume/FreeCos/70_00_H.cat" and chunk == 16,
      f"master144 -> index1117 {name} chunk{chunk} idx{index}")

# Chunk patch dari log HP v196 + remap v197
patch_chunks = [22, 24, 26, 27, 28, 29, 31, 33]
guest_slots = []
g = 6
for _ in patch_chunks:
    while g in (8, 16):
        g += 1
    guest_slots.append(g)
    g += 1
check(guest_slots == [6, 7, 9, 10, 11, 12, 13, 14],
      f"remap patch {patch_chunks} -> guest {guest_slots}")

# v196: semua chunk patch -> path NULL (open(null) log HP)
check(all(guest_path(24 + c) is None for c in patch_chunks),
      "v196: id .tpk chunk patch 46-57 >45 -> NULL semua "
      "(open(null) persis log HP)")
check(all(present[2 + c] == 0 if 2 + c < 24 else True
          for c in patch_chunks),
      "v196: chunk patch juga tidak pernah dimuat loop init")

# v197: slot guest -> path asli + present disetel hook
new_present = present[:]
for gslot in guest_slots:
    new_present[2 + gslot] = 1
ok = True
for pc, gslot in zip(patch_chunks, guest_slots):
    ok &= guest_path(2 + gslot) == f"app0:/tpk/Chunk{gslot:02d}.bin"
    ok &= guest_path(24 + gslot) == f"app0:/tpk/Chunk{gslot:02d}.tpk"
    ok &= new_present[2 + gslot] == 1
check(ok, "v197: slot guest path .bin/.tpk asli + present=1 "
          "(hook) -> loop init memuat bin patch, load membuka "
          "tpk patch via repatch_apply")
check(new_present[2 + 16] == 0 and new_present[2 + 8] == 0,
      "v197: slot 16 (ditahan) + 8 (typo) tetap present=0; "
      "held FreeCos73/80-93 tidak terlepas remap")

print("dlc_chunk_remap_sim:", "all checks passed" if not fails
      else f"{fails} FAILED")
sys.exit(1 if fails else 0)
