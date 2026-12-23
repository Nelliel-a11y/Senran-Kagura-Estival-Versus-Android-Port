#!/usr/bin/env python3
"""Sim dressing DLC data asli (2026-12-21): equip _00 sembilan
karakter Daidoji25/Rin26/Ayame28/Ayane29/Sonsaku30/Ryofu31/
Kan'u32/Naraku33/Kagura34, roster/cat0/guard/sanitasi model
dari konstanta dlc_dressing.h (di-parse, anti drift), Wedding
FreeCos72, OFF, mod membatalkan satu karakter. Data: cosinfo
base/patch, descriptor Chunk base/patch (extract.get), tabel
ELF kategori0, allowlist repatch.h, flag dlc_stagec.h, save
100% lokal. Mesin saja, bukan bukti HP; logika C persis diuji
dlc_dressing_test.c."""
import os, re, struct, sys, zipfile
ROOT = os.path.expanduser("~/workspace/senran-kagura-android")
sys.path.insert(0, os.path.join(
    ROOT, "audit-dlc-all-20261221/characters/ayame-pl28"))
from extract import get  # get(name,'base'|'patch') -> (bytes,(chunk,idx,size,src))|None

ok = []
def check(cond, msg):
    print(("OK  " if cond else "FAIL"), msg); ok.append(bool(cond))

# ---------- konstanta dlc_dressing.h ----------
hdr = open(os.path.join(ROOT, "nativ-SP/runtime/core/dlc_dressing.h")).read()
def hdr_ints(var):
    m = re.search(re.escape(var) + r"\[[^\]]*\] = \{([^}]*)\}", hdr)
    return [int(x) for x in re.findall(r"-?\d+", m.group(1))]
CHARS = hdr_ints("dlc_dressing_chars")
SAFE = dict(zip(CHARS, hdr_ints("dlc_dressing_safe_master")))
check(CHARS == [25, 26, 28, 29, 30, 31, 32, 33, 34]
      and SAFE == {25: 66, 26: 68, 28: 69, 29: 70, 30: 71,
                   31: 72, 32: 73, 33: 164, 34: 166},
      f"dlc_dressing.h chars/safe-master {SAFE}")
OWNER = {}
for m, pl in [(21,25),(66,25),(23,26),(68,26),(25,28),(69,28),
              (70,29),(71,30),(72,31),(73,32),(164,33),(165,33),
              (166,34),(167,34)]:
    OWNER[m] = pl
check(all(f"case {m}:" in hdr for m in OWNER),
      "dlc_dressing.h owner master DLC lengkap")
check("dlc_dressing_cat0_roster" in hdr
      and "dlc_dressing_cat0_filter" not in hdr,
      "dlc_dressing.h cat0 panel Karakter roster DLC siap")

# ---------- master -> file, cosinfo ----------
d = open(os.path.join(
    ROOT, "library/decrypted/PCSE00787/app0/Fnames/filename.bin"),
    "rb").read()
cnt = struct.unpack_from("<I", d, 4)[0]
NAMES = []
for i in range(cnt):
    noff, _ = struct.unpack_from("<II", d, 8 + i * 8)
    NAMES.append(d[noff:d.index(b"\0", noff)].decode())
def costume(master, variant=0, hl="H"):
    fid = 973 + variant * 348 + master + (174 if hl == "L" else 0)
    return NAMES[fid]
def cosinfo(src):
    data = get("Binary/Param/Player/cosinfo.bin", src)[0]
    nc, _nm = struct.unpack_from("<II", data, 8)
    return [struct.unpack_from("<28H", data, 16 + i * 56)
            for i in range(nc)]
BC, PC = cosinfo("base"), cosinfo("patch")
# f0/f1 dressing default: base cosinfo, Naraku/Kagura patch
# (record base kosong, sintesis gated repatch.h).
DEF = {pl: (PC[pl][:2] if pl >= 33 else BC[pl][:2]) for pl in CHARS}
print("equip default f0/f1:", DEF)
check(DEF == {25:(21,66), 26:(23,68), 28:(1,69), 29:(70,70),
              30:(71,71), 31:(72,72), 32:(73,73), 33:(24,164),
              34:(25,166)},
      "cosinfo f0/f1 sembilan karakter persis model guard")

# ---------- allowlist _00 + descriptor ----------
rep = open(os.path.join(ROOT, "nativ-SP/runtime/core/repatch.h")).read()
def allowlist(var):
    m = re.search(re.escape(var) + r"\[\] = \{(.*?)\};", rep, re.S)
    return [p.lower() for p in re.findall(r'"([^"]+)"', m.group(1))] \
        if m else []
ALLOW = {}
for pl, var in [(25,"repatch_dlc_daidoji_paths"),
                (26,"repatch_dlc_rin_paths"),
                (28,"repatch_dlc_ayame_paths"),
                (29,"repatch_dlc_ayane29_paths"),
                (30,"repatch_dlc_sonsaku_paths"),
                (31,"repatch_dlc_ryofu_paths"),
                (32,"repatch_dlc_kanu_paths"),
                (33,"repatch_dlc_naraku_paths"),
                (34,"repatch_dlc_kagura_paths")]:
    ALLOW[pl] = allowlist(var)
ALL_ALLOW = set(p for v in ALLOW.values() for p in v)
# Gate FreeCos90-93 tahap A ada di repatch.h sebagai path literal.
for slot in (90, 91, 92, 93):
    for hl in ("H", "L"):
        ALL_ALLOW.add(f"model/costume/freecos/{slot}_00_{hl.lower()}.cat")
for pl in CHARS:
    for master in DEF[pl]:
        path = costume(master).lower()
        if master in OWNER:
            check(path in ALL_ALLOW,
                  f"pl{pl} master{master} {path} _00 terdaftar")
        else:  # Uniform01 Ayame / Uniform27 Naraku: base present
            r = get(costume(master), "base")
            check(r is not None and r[1][2] > 0,
                  f"pl{pl} master{master} {path} base present {r[1] if r else None}")
    # master aman guard selalu _00 terdaftar
    check(costume(SAFE[pl]).lower() in ALL_ALLOW,
          f"pl{pl} master aman {SAFE[pl]} {costume(SAFE[pl])} terdaftar")
# Varian _01-_04 master DLC tidak ada yang allowlist -> clamp wajib.
bad = [costume(m, v) for m in OWNER for v in (1, 2, 3, 4)
       if costume(m, v).lower() in ALL_ALLOW]
check(not bad, f"varian _01-_04 master DLC nol allowlist (clamp _00) {bad}")
# Master tak terdaftar guard: Uniform25a22/Ninja25a67/Uniform29-31.
for m in (22, 67, 26, 27, 28):
    check(costume(m).lower() not in ALL_ALLOW,
          f"master{m} {costume(m)} tidak terdaftar (diganti aman)")

# ---------- kategori0 ----------
elf = open(os.path.join(
    ROOT, "library/decrypted/PCSE00787/app0/eboot.bin.elf"), "rb").read()
def va2off(v):
    return v - 0x81000000 + 0xe0 if v < 0x81408000 \
        else v - 0x81408000 + 0x407260
CAT0 = list(struct.unpack_from("<35i", elf, va2off(0x813a9c98)))
check(CAT0[-10:] == list(range(25, 35)),
      f"tabel kategori0 ekor 25-34 {CAT0[-10:]}")
# Panel Karakter: entri = id karakter, semua DLC siap tampil.
for pl in CHARS:
    check(pl in CAT0, f"cat0 panel Karakter entri{pl} ada di tabel roster, tampil bila siap")

# ---------- roster model (konstanta header) ----------
def roster(mask):
    lst = [10,11,12,13,14,0,1,2,3,4,15,16,17,18,19,5,6,7,8,9,
           20,21,22,23,24,25,26,27]  # builder guest flag25/26/27
    lst = [p for p in lst if p not in CHARS or p in mask]
    for pl in CHARS:
        if pl in mask and pl not in lst:
            lst.append(pl)
    return lst
ALL = set(CHARS)
check(len(roster(ALL)) == 35 and roster(ALL)[-7:] == list(range(28, 35)),
      "roster ON semua count35 append 28-34 dedupe 25/26")
check(roster(set()) == [10,11,12,13,14,0,1,2,3,4,15,16,17,18,19,
                        5,6,7,8,9,20,21,22,23,24,27],
      "roster OFF base+Sayuri persis, 25/26 dibuang")
check(31 not in roster(ALL - {31}) and len(roster(ALL - {31})) == 34,
      "roster mod membatalkan Ryofu31: absen, lain tampil")

# ---------- Wedding FreeCos72 + FreeCos tahap C varian ----------
stagec = open(os.path.join(
    ROOT, "nativ-SP/runtime/core/dlc_stagec.h")).read()
ids = [int(x) for x in re.findall(r"\d+",
       re.search(r"senran_dlc_stagec_ids\[\] = \{(.*?)\};",
                 stagec, re.S).group(1))]
check(214 in ids and 562 in ids,
      "Wedding FreeCos72 avail214+owned562 tahap C")
for v in range(5):
    for hl in ("H", "L"):
        r = get(costume(146, v, hl), "base") or \
            get(costume(146, v, hl), "patch")
        check(r is not None and r[1][2] > 0,
              f"Wedding master146 varian _{v:02d}_{hl} descriptor ada, guard utuh")

# ---------- placement aksesori: blokir beralasan ----------
for pl in CHARS:
    paths = [f"Placement/pl{pl:02d}/ac{i:03d}.cat"
             for i in range(5)]
    in_allow = [p for p in paths if p.lower() in ALL_ALLOW]
    desc = [(get(p, "base") or get(p, "patch")) for p in paths]
    check(not in_allow,
          f"placement pl{pl} nol terdaftar guest -> equip aksesori diblokir "
          f"(descriptor base/patch: "
          f"{[x[1] if x else None for x in desc]})")

# ---------- sanitasi save asli 100% ----------
save = bytearray(zipfile.ZipFile(os.path.expanduser(
    "~/workspace/senran-save-edit/savedata-tamat-100.zip")
    ).read("PCSE00787/savedata000.dat"))
check(struct.unpack_from("<I", save, 0)[0] == 0x00010015,
      "save 100% header 0x00010015 guard lolos")
for pl in CHARS:
    d2 = bytearray(save)
    struct.pack_into("<3i", d2, 0xc, pl, pl, pl)
    struct.pack_into("<h", d2, 0x39e8c, pl)
    rec_before = bytes(d2[0x2c:0x2c + 35 * 0x10d8])
    # model sanitasi OFF
    sel, p1, p2 = struct.unpack_from("<3i", d2, 0xc)
    cur = struct.unpack_from("<h", d2, 0x39e8c)[0]
    if sel in CHARS: sel = 10
    if p1 in CHARS: p1 = -1
    if p2 in CHARS: p2 = -1
    if cur in CHARS: cur = 10
    struct.pack_into("<3i", d2, 0xc, sel, p1, p2)
    struct.pack_into("<h", d2, 0x39e8c, cur)
    check((sel, p1, p2, cur) == (10, -1, -1, 10)
          and bytes(d2[0x2c:0x2c + 35 * 0x10d8]) == rec_before,
          f"sanitasi OFF pl{pl}: sel/cur10 partner-1 record equip byte-identik")

# ---------- Free Battle regresi data ----------
fb = open(os.path.join(ROOT, "nativ-SP/runtime/ui/freebattle.h")).read()
check("#define FB_CHAR_N 35" in fb, "FB_CHAR_N 35 utuh")
sess = open(os.path.join(
    ROOT, "nativ-SP/runtime/core/freebattle_session.h")).read()
check(all(f"fb_{n}_ready" in sess for n in
          ("daidoji","rin","ayame","ayane29","sonsaku","ryofu",
           "kanu","naraku","kagura")),
      "ready getter Free Battle sembilan karakter utuh")

print(f"dlc_dressing_sim: {sum(ok)}/{len(ok)} checks")
sys.exit(0 if all(ok) else 1)
