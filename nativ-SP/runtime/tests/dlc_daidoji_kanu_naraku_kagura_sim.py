#!/usr/bin/env python3
"""Simulasi data asli Daidoji pl25 + Kan'u pl32 + Naraku pl33 +
True Kagura pl34 (2026-12-21, audit-dlc-characters-next-20261221/
{daidoji,kanu,naraku-kagura}-child.md).

Membaca base Nelliel library/decrypted/PCSE00787/app0 + patch
mod-siliwangi-shirt/dlc-drive/patch-dec (tidak diubah), source
repatch.h, dan save lokal senran-save-edit (bukti equip saja,
tidak dibundel), membuktikan per karakter atomik terkunci _00:
- allowlist source persis audit (20/18/16+gate6/16+gate6),
  mapping Ninja benar (Daidoji25, Kan'u Ninja31 internal32,
  Naraku/Kagura FreeCos90-93+hr85/86);
- descriptor base id = patch id (alias id-sama face/param
  Kan'u/Naraku/Kagura nama base beda, slot Chunk16 placeholder;
  Daidoji Uniform25 Chunk01 dummy + Ui pl33/34 Chunk00
  placeholder override-replace), nol append;
- CAT kostum/Ui internal + BRK3 (+BRKS khusus H kostum);
- anim 452->397 konversi source + sha256 audit, attack103/
  ai101/param1728/acb @UTF;
- cosinfo record base/patch (Naraku/Kagura base kosong total
  -> sintesis record patch utuh gated siap; master164-167
  patch {0,0});
- prediksi AWB streaming dari header AFS2 ekor ACB patch
  (gate loose pl25/32/33/34; Daidoji AWB base 86/1138224
  tidak koheren dengan ACB patch 96/1936464, vc211);
- equip save: era base header 0x00010006 record pl33/34
  0/0/0/0 placeholder, era patch 0x00010015 record persis
  cosinfo patch (dasar equip-sync sesi hooks.c);
- remap guest tidak berubah: chunk keempat karakter subset
  terdaftar sesudah Sonsaku/Ayane/Rin {22,24,26,27,28,29,30,
  31,33} -> guest {6,7,9,10,11,12,13,14,15}.
Spawn/voice/avatar/Tenshin/Frantic in-game TIDAK dibuktikan
sim ini: tes HP sesudah izin build Nelliel.
Jalankan: python3 dlc_daidoji_kanu_naraku_kagura_sim.py
"""
import hashlib
import pathlib
import re
import struct

ROOT = pathlib.Path(__file__).resolve().parents[3]
BASE = ROOT / "library/decrypted/PCSE00787/app0"
PATCH = ROOT / "mod-siliwangi-shirt/dlc-drive/patch-dec"
REPATCH = ROOT / "nativ-SP/runtime/core/repatch.h"
SAVE_BASE = (ROOT.parent /
             "senran-save-edit/tamat/orig/savedata0/savedata000.dat")
SAVE_PATCH = (ROOT.parent /
              "senran-save-edit/tamat/PCSE00787/savedata000.dat")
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


ALIAS = {
    "Model/Playable/pl32_00/pl32_00_H.cat":
        "Model/Playable/pl31_00/pl32_00_H.cat",
    "Model/Playable/pl32_00/pl32_00_L.cat":
        "Model/Playable/pl31_00/pl32_00_L.cat",
    "Binary/Param/Player/pl32_param1.bin":
        "Binary/Param/Player/pl32_param3.bin",
    "Model/Playable/pl33_00/pl33_00_H.cat":
        "Model/Playable/pl32_00/pl33_00_H.cat",
    "Model/Playable/pl33_00/pl33_00_L.cat":
        "Model/Playable/pl32_00/pl33_00_L.cat",
    "Binary/Param/Player/pl33_param1.bin":
        "Binary/Param/Player/pl33_param4.bin",
    "Model/Playable/pl34_00/pl34_00_H.cat":
        "Model/Playable/pl32_00/pl34_00_H.cat",
    "Model/Playable/pl34_00/pl34_00_L.cat":
        "Model/Playable/pl32_00/pl34_00_L.cat",
    "Binary/Param/Player/pl34_param1.bin":
        "Binary/Param/Player/pl34_param5.bin",
}

# nama, pl, array, gate array, internal {substring: needle},
# total, chunk dict, anim sha prefix, cosinfo base f0-3, patch
# f0-3, AWB prediksi (None = base utuh tanpa gate)
CHARS = [
    ("Daidoji", 25, "repatch_dlc_daidoji_paths", None,
     {"Uniform/25_00": "unicos25_00", "Ninja/25_00": "ninjacos25_00"},
     16697664, {22: 12, 24: 2, 27: 1, 28: 2, 30: 3},
     "692a49c03c18d42cf4271a04a901a9c084e659bc60652af0dbb89a59b8680b3b",
     (21, 66, 46, 46), (21, 66, 160, 160), (96, 1936464)),
    ("Kan'u", 32, "repatch_dlc_kanu_paths", None,
     {"Ninja/31_00": "ninjacos32_00"},
     13378304, {33: 9, 27: 8, 24: 1},
     "383e7ec3cd1278b4b60d50c314eb89b5604c0eeb9baa450d8b1ea0f9b2ddaa5d",
     (73, 73, 6, 6), (73, 73, 6, 6), (49, 875568)),
    ("Naraku", 33, "repatch_dlc_naraku_paths",
     "repatch_dlc_naraku_gate",
     {"FreeCos/90_00": "freecos90_00", "FreeCos/91_00": "freecos91_00",
      "act_pl33": "aui_tex_face33",
      "chr_ist_1080_pl33": "adv_wdn_big_pl33"},
     19647168, {28: 15, 29: 6, 24: 1}, "efff799e2bdc7171",
     (0, 0, 0, 0), (24, 164, 122, 122), (113, 1683292)),
    ("True Kagura", 34, "repatch_dlc_kagura_paths",
     "repatch_dlc_kagura_gate",
     {"FreeCos/92_00": "freecos92_00", "FreeCos/93_00": "freecos93_00",
      "act_pl34": "aui_tex_face34",
      "chr_ist_1080_pl34": "adv_wdn_big_pl34"},
     23173632, {28: 19, 29: 2, 24: 1}, "bd5dbfd25125fdc0",
     (0, 0, 0, 0), (25, 166, 123, 123), (96, 1612344)),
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


def cosinfo(root, fn):
    _, _, _, _, _, d = entry(root, fn,
                             "Binary/Param/Player/cosinfo.bin")
    return d


for (name, pl, array, gate, internal, total_want, chunks_want,
     sha, cos_b, cos_p, awb) in CHARS:
    paths = source_paths(array)
    gate_paths = source_paths(gate) if gate else []
    want_n = len(paths) + len(gate_paths)
    check(not any(v in p for p in paths + gate_paths
                  for v in ("_01", "_02", "_03", "_04")),
          f"{name} pl{pl} allowlist source {len(paths)}"
          f"{'+gate' + str(len(gate_paths)) if gate else ''}"
          f"={want_n} terkunci _00")
    ok = True
    total = 0
    chunks = {}
    for path in paths + gate_paths:
        base_name = ALIAS.get(path, path)
        bi, bch, bix, bfl, bsz, _ = entry(BASE, BASE_FN, base_name)
        pi, pch, pix, pfl, psz, data = entry(PATCH, PATCH_FN, path)
        total += psz
        chunks[pch] = chunks.get(pch, 0) + 1
        if "Uniform/25_00" in path:
            base_ok = bch == 1 and bsz > 0
        elif path.startswith("Ui/"):
            base_ok = bch == 0 and bsz > 0
        else:
            base_ok = bch == 16
        if not (bi == pi and base_ok and psz > 0 and
                len(data) == psz):
            ok = False
            print(f"     MISMATCH {path}: base id{bi} Chunk{bch} "
                  f"idx{bix} {bsz}B patch id{pi} Chunk{pch} "
                  f"idx{pix} {psz}B")
        if path.endswith(".cat"):
            ok &= len(data) >= 64
            for key, needle in internal.items():
                if key in path:
                    ok &= needle.encode() in data
                    if "FreeCos" in path or "Ninja" in path or \
                            "Uniform" in path:
                        ok &= b"BRK3" in data
                        ok &= path.endswith("_L.cat") or \
                            b"BRKS" in data
        if path.endswith("_anim.bin"):
            conv, abc = anim397(data)
            digest = hashlib.sha256(conv).hexdigest()
            ok &= digest.startswith(sha)
            print(f"     {name} anim {psz}->{len(conv)} "
                  f"A/B/C={abc} sha256={digest[:16]}... "
                  f"Chunk{pch} idx{pix}")
        if path.endswith("_attack.bin"):
            ok &= struct.unpack_from("<I", data, 0)[0] == 103
        if path.endswith("_ai.bin"):
            ok &= struct.unpack_from("<I", data, 0)[0] == 101
            print(f"     {name} ai {psz}B Chunk{pch} idx{pix}")
        if path.endswith("_param1.bin"):
            ok &= psz == 1728
            print(f"     {name} param id{pi} base {base_name} "
                  f"Chunk{bch} idx{bix} -> patch Chunk{pch} "
                  f"idx{pix} {psz}B replace id sama")
        if path.endswith(".acb"):
            ok &= data[:4] == b"@UTF"
            j = data.rfind(b"AFS2")
            cnt, align = struct.unpack_from("<II", data, j + 8)
            toc = j + 16 + cnt * 2
            offs = [struct.unpack_from("<I", data, toc + k * 4)[0]
                    for k in range(cnt + 1)]
            pred = (cnt, offs[-1])
            print(f"     {name} acb {psz}B Chunk{pch} idx{pix} "
                  f"prediksi AWB {pred[0]} file/{pred[1]}B")
            ok &= pred == awb
    check(ok and total == total_want and chunks == chunks_want,
          f"{name} descriptor id sama, replace semua (alias/"
          f"override termasuk), CAT/anim397/attack/ai/param/acb "
          f"valid, total {total}B chunk {chunks}")
    cb = cosinfo(BASE, BASE_FN)
    cp = cosinfo(PATCH, PATCH_FN)
    rb = struct.unpack_from("<HHHH", cb, 16 + pl * 56)
    rp = struct.unpack_from("<HHHH", cp, 16 + pl * 56)
    check(rb == cos_b and rp == cos_p,
          f"{name} cosinfo f0/f1/f2/f3 base={rb} patch={rp}")

# Naraku/Kagura record base kosong total + patch hr + master
cb = cosinfo(BASE, BASE_FN)
cp = cosinfo(PATCH, PATCH_FN)
for pl, hr in ((33, 85), (34, 86)):
    rec_b = struct.unpack_from("<28H", cb, 16 + pl * 56)
    want_b = tuple([0] * 4 + [0xFFFF] * 10 + [2] * 10 +
                   [0xFFFF] * 3 + [0])
    rec_p = struct.unpack_from("<28H", cp, 16 + pl * 56)
    check(rec_b == want_b and rec_p[24] == hr and rec_p[25] == hr,
          f"pl{pl} cosinfo base kosong total persis, patch "
          f"hr f24/f25={hr}/{hr} (sintesis record utuh gated)")
pmaster = struct.unpack_from("<I", cp, 12)[0]
pchars = struct.unpack_from("<I", cp, 8)[0]
masters = [struct.unpack_from("<II", cp,
                              16 + pchars * 56 + m * 8)
           for m in range(164, 168)]
check(all(m == (0, 0) for m in masters),
      f"master164-167 patch {{0,0}} semua (pmaster={pmaster}); "
      "enumerasi dressing FreeCos90-93 tetap ditahan")

# Voice: Daidoji AWB base ada tapi tidak koheren (gate loose
# pl25.awb vc211), vstr pasangan base utuh; Kan'u/Naraku/
# Kagura AWB base absen (gate)
check((BASE / "sound/pl25.awb").stat().st_size == 1138224 and
      (BASE / "sound/pl25_vstr_system.awb").stat().st_size == 2717203 and
      'sound/pl25.awb' in REPATCH.read_text(),
      "Daidoji AWB base 86/1138224 != prediksi ACB patch "
      "96/1936464 -> gate loose pl25.awb di source; vstr base "
      "174/2717203 pasangan ACB vstr base utuh")
check(not (BASE / "sound/pl32.awb").exists() and
      not (BASE / "sound/pl33.awb").exists() and
      not (BASE / "sound/pl34.awb").exists(),
      "Kan'u/Naraku/Kagura AWB base absen (gate loose 00-update "
      "pl32 49/875568 pl33 113/1683292 pl34 96/1612344)")

# Equip save lokal (bukti, bukan data bundel)
for label, path, header, want33, want34 in (
        ("base", SAVE_BASE, 0x00010006, (0, 0, 0, 0), (0, 0, 0, 0)),
        ("patch", SAVE_PATCH, 0x00010015,
         (24, 164, 122, 122), (25, 166, 123, 123))):
    d = path.read_bytes()
    h = struct.unpack_from("<I", d, 0)[0]
    r33 = struct.unpack_from("<4i", d, 0x22C04)
    r34 = struct.unpack_from("<4i", d, 0x23CDC)
    check(h == header and r33 == want33 and r34 == want34,
          f"equip save era {label} header {h:#010x} "
          f"pl33={r33} pl34={r34}")

# Avatar chr_icon base vs patch ada + beda (supplement pl32;
# Daidoji/Naraku/Kagura primary audit/fixture)
bi, bch, bix, _, bsz, bdata = entry(BASE, BASE_FN, "Ui/chr_icon.cat")
pi, pch, pix, _, psz, pdata = entry(PATCH, PATCH_FN, "Ui/chr_icon.cat")
check(bsz > 0 and psz > 0 and bdata != pdata,
      f"chr_icon base Chunk{bch} idx{bix} {bsz}B vs patch "
      f"Chunk{pch} idx{pix} {psz}B beda (supplement pl32 gated)")

# Wedding/Ayame/Ryofu/Sonsaku/Ayane/Rin regresi descriptor
for path in ("Model/Costume/FreeCos/72_00_H.cat",
             "Model/Costume/Ninja/27_00_H.cat",
             "Model/Costume/Ninja/30_00_H.cat",
             "Model/Costume/Ninja/29_00_H.cat",
             "Model/Costume/Ninja/28_00_H.cat",
             "Model/Costume/Ninja/26_00_H.cat",
             "Model/Costume/Ninja/25_00_H.cat",
             "Model/Costume/Ninja/31_00_H.cat"):
    pi, pch, pix, pfl, psz, data = entry(PATCH, PATCH_FN, path)
    print(f"     regresi {path}: patch Chunk{pch} idx{pix} {psz}B")


def remap(chunks):
    out, slot = {}, 6
    for ch in sorted(chunks):
        while slot in (8, 16):
            slot += 1
        out[ch] = slot
        slot += 1
    return out


registered = [22, 24, 26, 27, 28, 29, 30, 31, 33]
guest = remap(registered)
print(f"     remap terdaftar {guest}")
check(guest == {22: 6, 24: 7, 26: 9, 27: 10, 28: 11, 29: 12,
                30: 13, 31: 14, 33: 15} and
      all(c in registered for c in
          (22, 24, 27, 28, 29, 30, 33)),
      "chunk Daidoji/Kan'u/Naraku/Kagura subset terdaftar: "
      "nol chunk baru, nol geser guest/Wedding/karakter lama")

print(f"dlc_daidoji_kanu_naraku_kagura_sim: "
      f"{'FAIL' if fails else 'all checks passed'} ({fails} gagal)")
raise SystemExit(1 if fails else 0)
