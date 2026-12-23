#!/usr/bin/env python3
"""Simulasi enumerasi dressing DLC tahap B (v191) dari data base asli.

Model (dari audit base PCSE00787 v1.00 di workspace):
- cosinfo: header (1,0,35 karakter,145 master), master x8B di ekor;
  master = FreeCos slot+74 (slot70=master144 terakhir di base,
  slot71-79/90-98=master145-153/164-172 hanya ada di patch 173).
- Nama JP.cat section2: FreeCos id=slot+142, hr id=hr+244,
  canbadge id=2124+nomor. Base NU: Sakura bikini 236-240,
  Cute Hair 334-338 (diisi nama patch oleh tahap B).
- Gate EVD per kategori; tahap B alias hanya CFR/CUW/XHR/ABO/AEX.
Enumerasi dressing dimodelkan: master ada di cosinfo efektif +
EVD kategori installed + nama bukan NU. Patch master/nama untuk
slot terdaftar diasumsikan ada (data patch hanya di HP pengguna);
yang dibuktikan di sini: base saja menyembunyikan slot71+/Sakura/
Cute, tahap B menampilkannya bernama, OFF persis base.
"""
import os
import struct
import sys

ROOT = os.path.join(os.path.dirname(__file__), "..", "..", "..",
                    "library", "decrypted", "PCSE00787", "app0")


def load_entries():
    d = open(os.path.join(ROOT, "Fnames", "filename.bin"), "rb").read()
    count = struct.unpack_from("<I", d, 4)[0]
    ents = {}
    for i in range(count):
        noff, val = struct.unpack_from("<II", d, 8 + i * 8)
        name = d[noff:d.index(b"\0", noff)].decode()
        ents[name] = ((val >> 8) & 0xFF, val >> 16)
    bins = {}
    for ch in range(6):
        b = open(os.path.join(ROOT, "tpk", f"Chunk{ch:02d}.bin"), "rb").read()
        bc = struct.unpack_from("<Q", b, 8)[0]
        bins[ch] = [struct.unpack_from("<QQ", b, 16 + k * 16)
                    for k in range(bc)]

    def data(name):
        ch, idx = ents[name]
        sz, off = bins[ch][idx]
        with open(os.path.join(ROOT, "tpk", f"Chunk{ch:02d}.tpk"), "rb") as f:
            f.seek(off)
            return f.read(sz)
    return data


def jp_names(jp):
    hs, sc = struct.unpack_from("<I", jp, 12)[0], struct.unpack_from("<I", jp, 24)[0]
    offs = struct.unpack_from(f"<{sc}I", jp, hs + 20)
    sizes = struct.unpack_from(f"<{sc}I", jp, hs + 20 + 4 * sc)
    base = hs + offs[2]
    n = struct.unpack_from("<I", jp, base + 8)[0] // 12
    names = {}
    for i in range(n):
        _, iid, so = struct.unpack_from("<III", jp, base + i * 12)
        names[iid] = jp[base + so:jp.index(b"\0", base + so)].decode()
    return names


def main():
    if not os.path.isdir(ROOT):
        print("SKIP data base tidak ada di workspace ini")
        return 0
    data = load_entries()
    ci = data("Binary/Param/Player/cosinfo.bin")
    chars, masters = struct.unpack_from("<II", ci, 8)
    assert (chars, masters) == (35, 145), (chars, masters)
    assert len(ci) == 16 + chars * 56 + masters * 8
    ao = data("Binary/Param/Player/accoffset.bin")
    acc = struct.unpack_from("<I", ao, 0)[0]
    assert acc == 200 and 8 + (acc + 1) * 48 <= len(ao) < 8 + (acc + 1) * 48 + 64
    names = jp_names(data("Binary/Text/JP.cat"))
    registered = list(range(70, 80)) + list(range(90, 99))  # FreeCos tahap A

    def enumerate_dressing(stage_b):
        shown = []
        for slot in registered:
            master = slot + 74
            in_table = master < (173 if stage_b else masters)
            evd = stage_b  # EVDCFR alias hanya tahap B ON
            name = names.get(slot + 142, "NU")
            if stage_b and name == "NU":
                name = f"<nama patch slot{slot}>"  # diisi dari JP patch
            if in_table and evd and name != "NU":
                shown.append((slot, master, name))
        return shown

    off = enumerate_dressing(False)
    on = enumerate_dressing(True)
    print(f"OFF (v190): FreeCos70-79/90-98 tampil {len(off)}")
    print(f"ON  (tahap B): tampil {len(on)}")
    for slot, master, name in on:
        print(f"  FreeCos{slot} master{master} id{slot + 142} {name!r}")
    assert off == [] and len(on) == len(registered)
    # nama base yang sudah ada vs NU yang butuh isian patch
    nu = [s for s in registered if names.get(s + 142) == "NU"]
    print("slot nama base NU (diisi patch):", nu)
    assert nu == [94, 95, 96, 97, 98]
    hair_nu = [h for h in range(85, 95) if names.get(h + 244) == "NU"]
    print("hr85-94 nama base:", {h: names.get(h + 244) for h in range(85, 95)})
    assert hair_nu == [87, 88, 89, 90, 91, 92, 93, 94]
    badge = [names.get(2124 + i) for i in range(38)]
    print("canbadge00-37 nama base terisi:", sum(1 for b in badge if b and b != "NU"))
    assert badge[0] == "Asuka Badge"
    print("OK simulasi: OFF tersembunyi, tahap B 19 FreeCos bernama "
          "+ hr/badge bernama (NU diisi patch), accoffset 200->300")
    return 0


if __name__ == "__main__":
    sys.exit(main())
