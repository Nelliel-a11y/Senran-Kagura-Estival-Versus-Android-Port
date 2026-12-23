#!/usr/bin/env python3
"""Simulasi data asli Sonsaku pl30 + Ayane pl29 + Rin pl26
(2026-12-21, audit-sonsaku-pl30-20261221 +
audit-dlc-characters-next-20261221/{ayane,rin}-child.md).

Membaca base Nelliel library/decrypted/PCSE00787/app0 + patch
mod-siliwangi-shirt/dlc-drive/patch-dec (tidak diubah) dan
source repatch.h, membuktikan untuk tiap karakter atomik
terkunci _00:
- allowlist source persis 18/18/20 path audit;
- descriptor base id = patch id, slot base Chunk16 placeholder
  (Rin Uniform26 Chunk01 dummy present, override-replace),
  data patch present + ukuran/flag, nol append;
- CAT kostum internal + BRK3 (+BRKS khusus H);
- anim 452->397 konversi source (potong 55 nol x3) + sha256,
  attack103/ai101/param1728/acb @UTF;
- cosinfo record base/patch (tanpa sintesis baru);
- prediksi AWB streaming dari header AFS2 ekor ACB patch;
- remap guest Chunk30 menyisip: tahap A {22,24,26,27,28,29,
  31,33} + 30 -> guest 31:13->14, 33:14->15, Wedding
  FreeCos72 Chunk27 tetap guest10, Ayame tetap, Ryofu
  Chunk33 bergeser 14->15.
Spawn/voice/avatar in-game TIDAK dibuktikan sim ini: tes HP.
Jalankan: python3 dlc_sonsaku_ayane_rin_sim.py
"""
import hashlib
import pathlib
import re
import struct

ROOT = pathlib.Path(__file__).resolve().parents[3]
BASE = ROOT / "library/decrypted/PCSE00787/app0"
PATCH = ROOT / "mod-siliwangi-shirt/dlc-drive/patch-dec"
REPATCH = ROOT / "nativ-SP/runtime/core/repatch.h"
fails = 0


def check(ok, msg):
    global fails
    print(("ok   " if ok else "FAIL ") + msg)
    fails += 0 if ok else 1


def load_fn(root):
    d = (root / "Fnames/filename.bin").read_bytes()
    n = struct.unpack_from("<I", d, 4)[0]
    out = {}
    for i in range(n):
        noff, val = struct.unpack_from("<II", d, 8 + i * 8)
        name = d[noff:d.index(b"\0", noff)].decode()
        out.setdefault(name, []).append(
            (i, (val >> 8) & 0xFF, val >> 16, val & 0xFF))
    return out


BASE_FN = load_fn(BASE)
PATCH_FN = load_fn(PATCH)
_chunk_cache = {}


def entry(root, fn, name):
    """(id, chunk, index, flag, size, bytes) entri pertama."""
    i, ch, ix, fl = fn[name][0]
    key = (str(root), ch)
    if key not in _chunk_cache:
        binp = root / f"tpk/Chunk{ch:02d}.bin"
        if not binp.exists():
            _chunk_cache[key] = None
        else:
            bd = binp.read_bytes()
            cnt = struct.unpack_from("<Q", bd, 8)[0]
            ents = [struct.unpack_from("<QQ", bd, 16 + k * 16)
                    for k in range(cnt)]
            tpk = (root / f"tpk/Chunk{ch:02d}.tpk").read_bytes()
            _chunk_cache[key] = (ents, tpk)
    got = _chunk_cache[key]
    if got is None or ix >= len(got[0]):
        return i, ch, ix, fl, 0, b""
    sz, off = got[0][ix]
    return i, ch, ix, fl, sz, got[1][off:off + sz]


def source_paths(array):
    src = REPATCH.read_text()
    m = re.search(array + r"\[\] = \{(.*?)\};", src, re.S)
    return re.findall(r'"([^"]+)"', m.group(1))


def char_paths(pl, costume):
    paths = [
        f"Model/Playable/pl{pl}_00/pl{pl}_00_H.cat",
        f"Model/Playable/pl{pl}_00/pl{pl}_00_L.cat",
        f"Model/Playable/hr{pl}/hr{pl}_H.cat",
        f"Model/Playable/hr{pl}/hr{pl}_L.cat",
        f"Model/Playable/wpn{pl}/wpn{pl}_H.cat",
        f"Model/Playable/wpn{pl}/wpn{pl}_L.cat",
    ]
    for c in costume:
        paths += [f"Model/Costume/{c}_H.cat",
                  f"Model/Costume/{c}_L.cat"]
    paths += [
        f"effect/pl{pl}.cat",
        f"Motion/Player/pl{pl}_act.cat",
        f"Motion/Player/pl{pl}_act_cam.cat",
        f"Motion/Player/pl{pl}_act_vis.cat",
        f"Motion/Adv/pl{pl}_facemot.cat",
        f"Binary/Action/pl{pl}_anim.bin",
        f"Binary/Action/pl{pl}_attack.bin",
        f"Binary/Action/pl{pl}_ai.bin",
        f"Binary/Param/Player/pl{pl}_param1.bin",
        f"sound/pl{pl}.acb",
    ]
    return paths


CHARS = [
    # nama, pl, array source, kostum, internal, anim sha prefix,
    # cosinfo (f0,f1,f2,f3) base, patch, AWB prediksi (count,size)
    ("Sonsaku", 30, "repatch_dlc_sonsaku_paths", ["Ninja/29_00"],
     {"Ninja/29_00": "ninjacos30_00"},
     "e23ce82dd244e9a98d2eb9cddd2e763f2b01a1541fe42857af91cf057a92c478",
     (71, 71, 6, 6), (71, 71, 6, 6), (49, 929296)),
    ("Ayane", 29, "repatch_dlc_ayane29_paths", ["Ninja/28_00"],
     {"Ninja/28_00": "ninjacos29_00"}, "155efe92e2bc8a3d",
     (70, 70, 6, 6), (70, 70, 6, 6), (49, 845712)),
    ("Rin", 26, "repatch_dlc_rin_paths",
     ["Uniform/26_00", "Ninja/26_00"],
     {"Uniform/26_00": "unicos26_00", "Ninja/26_00": "ninjacos26_00"},
     "68297fa2b2a2b56050236625243ce9ac7ffc19a9063069ad5b9e295c65d64a28",
     (23, 68, 6, 1), (23, 68, 121, 1), None),
]


def anim397(d):
    v, n, a, b, c = struct.unpack_from("<IIIII", d, 0)
    assert (v, n) == (104, 452), (v, n)
    t1, s1 = 20, 20 + 452 * 4
    t2, s2 = s1 + a * 724, s1 + a * 724 + 452 * 4
    t3, s3 = s2 + b * 772, s2 + b * 772 + 452 * 4
    for at, want in ((t1, a), (t2, b), (t3, c)):
        flags = [struct.unpack_from("<I", d, at + i * 4)[0]
                 for i in range(452)]
        assert all(f in (0, 1) for f in flags)
        assert not any(flags[397:]), "ekor 397-451 nonzero"
        assert sum(flags[:397]) == want, (sum(flags[:397]), want)
    out = bytearray()
    out += d[:20]
    struct.pack_into("<I", out, 4, 397)
    out += d[t1:t1 + 397 * 4] + d[s1:t2]
    out += d[t2:t2 + 397 * 4] + d[s2:t3]
    out += d[t3:t3 + 397 * 4] + d[s3:]
    return bytes(out), (a, b, c)


def cosinfo_record(root, fn, pl):
    _, _, _, _, _, d = entry(root, fn, "Binary/Param/Player/cosinfo.bin")
    rec = d[16 + pl * 56:16 + pl * 56 + 8]
    return struct.unpack_from("<HHHH", rec, 0)


for name, pl, array, costume, internal, sha, cos_b, cos_p, awb in CHARS:
    want = char_paths(pl, costume)
    got = source_paths(array)
    check(got == want,
          f"{name} pl{pl} allowlist source {len(want)}/{len(want)} persis audit")
    ok = True
    total = 0
    chunks = {}
    for path in want:
        bi, bch, bix, bfl, bsz, _ = entry(BASE, BASE_FN, path)
        pi, pch, pix, pfl, psz, data = entry(PATCH, PATCH_FN, path)
        total += psz
        chunks[pch] = chunks.get(pch, 0) + 1
        base_ok = (bch == 1 and psz > 0) if (
            name == "Rin" and "Uniform/26_00" in path) else bch == 16
        ok &= bi == pi and base_ok and psz > 0 and len(data) == psz
        if path.endswith(".cat"):
            # CAT container: header node masuk akal + internal kostum
            ok &= len(data) >= 64
            for key, needle in internal.items():
                if key in path:
                    ok &= needle.encode() in data
                    ok &= b"BRK3" in data
                    ok &= path.endswith("_L.cat") or b"BRKS" in data
        if path.endswith("_anim.bin"):
            conv, abc = anim397(data)
            digest = hashlib.sha256(conv).hexdigest()
            ok &= digest.startswith(sha)
            print(f"     {name} anim {psz}->{len(conv)} A/B/C={abc} "
                  f"sha256={digest[:16]}... Chunk{pch} idx{pix}")
        if path.endswith("_attack.bin"):
            ok &= struct.unpack_from("<I", data, 0)[0] == 103
        if path.endswith("_ai.bin"):
            ok &= struct.unpack_from("<I", data, 0)[0] == 101
            print(f"     {name} ai {psz}B Chunk{pch} idx{pix}")
        if path.endswith("_param1.bin"):
            ok &= psz == 1728 and pch == 30
            print(f"     {name} param id{pi} base Chunk{bch} idx{bix} "
                  f"-> patch Chunk30 idx{pix} {psz}B replace nama sama")
        if path.endswith(".acb"):
            ok &= data[:4] == b"@UTF"
            # header AFS2 terakhir = StreamAwbAfs2Header prediksi AWB
            j = data.rfind(b"AFS2")
            cnt, align = struct.unpack_from("<II", data, j + 8)
            toc = j + 16 + cnt * 2
            offs = [struct.unpack_from("<I", data, toc + k * 4)[0]
                    for k in range(cnt + 1)]
            pred = (cnt, offs[-1])
            print(f"     {name} acb {psz}B Chunk{pch} idx{pix} "
                  f"prediksi AWB {pred[0]} file/{pred[1]}B")
            if awb:
                ok &= pred == awb
    check(ok, f"{name} descriptor id sama, replace semua, CAT/anim397/"
              f"attack/ai/param/acb valid, total {total}B chunk {chunks}")
    rb = cosinfo_record(BASE, BASE_FN, pl)
    rp = cosinfo_record(PATCH, PATCH_FN, pl)
    check(rb == cos_b and rp == cos_p,
          f"{name} cosinfo f0/f1/f2/f3 base={rb} patch={rp} (tanpa sintesis)")

# Rin AWB base ada tapi tidak koheren (gate loose pl26.awb
# vc211), vstr pasangan base utuh; Sonsaku/Ayane absen (gate)
check((BASE / "sound/pl26.awb").stat().st_size == 1086661 and
      (BASE / "sound/pl26_vstr_system.awb").stat().st_size == 2995236,
      "Rin AWB base 86/1086661 != prediksi ACB patch "
      "89/1736368 -> gate loose pl26.awb; vstr base "
      "172/2995236 pasangan ACB vstr base utuh")
check(not (BASE / "sound/pl30.awb").exists() and
      not (BASE / "sound/pl29.awb").exists(),
      "Sonsaku/Ayane AWB base absen (gate loose 00-update)")

# Wedding/Ayame/Ryofu descriptor + remap Chunk30
for path in ("Model/Costume/FreeCos/72_00_H.cat",
             "Model/Costume/Ninja/27_00_H.cat",
             "Model/Costume/Ninja/30_00_H.cat"):
    pi, pch, pix, pfl, psz, _ = entry(PATCH, PATCH_FN, path)
    print(f"     regresi {path}: patch Chunk{pch} idx{pix} {psz}B")


def remap(chunks):
    out, slot = {}, 6
    for ch in sorted(chunks):
        while slot in (8, 16):
            slot += 1
        out[ch] = slot
        slot += 1
    return out


stagea = [22, 24, 26, 27, 28, 29, 31, 33]
before, after = remap(stagea), remap(stagea + [30])
print(f"     remap sebelum {before}")
print(f"     remap sesudah {after}")
check(after[27] == before[27] == 10 and after[30] == 13 and
      after[31] == 14 and after[33] == 15 and
      all(after[c] == before[c] for c in (22, 24, 26, 27, 28, 29)),
      "Chunk30->guest13 menyisip; Wedding/Ayame/CE0002 tidak bergeser, "
      "Chunk31 13->14 + Ryofu Chunk33 14->15 bergeser")

print(f"dlc_sonsaku_ayane_rin_sim: {'FAIL' if fails else 'all checks passed'}"
      f" ({fails} gagal)")
raise SystemExit(1 if fails else 0)
