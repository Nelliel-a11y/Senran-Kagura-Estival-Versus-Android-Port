#!/usr/bin/env python3
"""Guard: setiap HOOKS di packs/PCSE00787/pack.toml wajib benar-benar
dipanggil generated recomp (game*.c). Akar crash equip DLC vc204:
0x811a0f4a:senran_dlc_chunk_present ada di pack.toml + hooks.c, tapi
game_part8.c fn_811a0f4a hasil generate lama tidak memanggilnya ->
byte present Chunk12.bin tidak pernah disetel -> loop init melewati
Chunk06+ .bin -> descriptor kostum DLC kosong -> call-to-0
lr 0x810efaed saat equip. Sim lama mengasumsikan hook jalan.

Jalankan: python3 hooks_generated_check.py [recomp_dir]
Default recomp_dir: <repo>/library/decrypted/PCSE00787/recomp
Exit 1 bila ada hook terdaftar yang tidak dipanggil generated code.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
PACK = ROOT / "nativ-SP/packs/PCSE00787/pack.toml"
recomp = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else \
    ROOT / "library/decrypted/PCSE00787/recomp"

toml = PACK.read_text()
m = re.search(r'HOOKS\s*=\s*"([^"]+)"', toml)
if not m:
    print("FAIL HOOKS tidak ditemukan di pack.toml")
    sys.exit(1)
hooks = []
for tok in m.group(1).split():
    addr, name = tok.split(":", 1)
    hooks.append((addr, name))

called = {}
pat = re.compile(r"recomp_hook_([a-z0-9_]+)\(c\)")
files = sorted(recomp.glob("game*.c"))
for p in files:
    with p.open(errors="ignore") as f:
        for line in f:
            if "recomp_hook_" in line and "extern" not in line:
                for name in pat.findall(line):
                    called[name] = called.get(name, 0) + 1
if not files:
    print(f"FAIL generated game*.c tidak ada di {recomp}")
    sys.exit(1)

fails = 0
for addr, name in hooks:
    calls = called.get(name, 0)
    ok = calls > 0
    print(("ok   " if ok else "FAIL ") +
          f"{addr}:{name} dipanggil generated x{calls}")
    fails += 0 if ok else 1

# Urutan present Wedding (guest 2026-12-21 probe-wedding2.log):
# hook present yang menunggu peta remap
# (repatch_dlc_guest_chunk_patch) menyetel byte SESUDAH loop
# Chunk*.bin state1 selesai -> descriptor Chunk12 tidak
# terbentuk -> equip FreeCos72 crash. Hook wajib: gate toggle
# DLC saja, setel semua slot guest 6-21 kecuali 8/16, tanpa
# membaca peta remap.
hooks_c = (ROOT / "nativ-SP/packs/PCSE00787/hooks.c").read_text()
body = re.search(
    r"int recomp_hook_senran_dlc_chunk_present\(Cpu \*c\) \{"
    r"(.*?)\n\}", hooks_c, re.S)
order_checks = [
    (body is not None,
     "present: badan hook ditemukan di hooks.c"),
    (body is not None
     and "repatch_dlc_toggle_enabled" in body.group(1),
     "present: gate toggle DLC (OFF = nol byte disentuh)"),
    (body is not None
     and "repatch_dlc_guest_chunk_patch" not in body.group(1),
     "present: TIDAK menunggu peta remap "
     "(akar urutan Wedding: peta terbit sesudah loop bin)"),
    (body is not None
     and "guest = 6; guest <= 21" in body.group(1)
     and "guest == 8 || guest == 16" in body.group(1)
     and "0x813ac69eu + 2u" in body.group(1),
     "present: setel slot guest 6-21 kecuali 8/16 di tabel "
     "0x813ac69e sebelum loop state1"),
]
# Update/patch belum terpasang (vc227 polosan, arahan
# Nelliel 2026-12-22): toggle tersimpan ON saja tidak boleh
# menghidupkan present/stagec/roster/EVD. Gate bersama di
# repatch.h wajib mewajibkan data update terpasang
# (filename.bin + pasangan Chunk22-33.bin/.tpk), supaya
# guest tidak membaca chunk patch saat boot/Free Battle.
repatch_h = (ROOT / "nativ-SP/runtime/core/repatch.h").read_text()
gate = re.search(
    r"static inline int repatch_dlc_stagea_enabled"
    r"\(const char \*fs_root\) \{(.*?)\n\}", repatch_h, re.S)
order_checks += [
    (gate is not None
     and "repatch_dlc_toggle_raw" in gate.group(1)
     and "repatch_update_data_installed" in gate.group(1),
     "gate DLC: toggle ON + update terpasang "
     "(absen = base-only, present tidak disetel)"),
    ("Chunk%02d.bin" in repatch_h
     and "Chunk%02d.tpk" in repatch_h
     and "chunk = 22; chunk <= 33" in repatch_h,
     "gate DLC: terpasang = filename + pasangan "
     "Chunk22-33.bin/.tpk nonzero"),
]
# Stagec kostum wajib menunggu registrasi filename gabungan
# (toggle saja + patch rusak = kostum tampil tanpa descriptor).
stagec = re.search(
    r"int recomp_hook_senran_dlc_stagec\(Cpu \*c\) \{"
    r"(.*?)\n\}", hooks_c, re.S)
order_checks += [
    (stagec is not None
     and "repatch_dlc_registration_ok" in stagec.group(1),
     "stagec: flag kostum menunggu registrasi filename "
     "gabungan sukses (gagal tertutup)"),
    (stagec is not None
     and stagec.group(1).index("repatch_dlc_registration_ok")
     < stagec.group(1).index("SENRAN_DLC_STAGEC_N"),
     "stagec: gate registrasi sebelum loop flag kostum"),
]
# Generated: hook present dipanggil sebelum ENTER fn asli
# (entry state-machine, sebelum state1 loop Chunk bin).
gen8 = (recomp / "game_part8.c").read_text(errors="ignore")
fn = re.search(r"void fn_811a0f4a\(Cpu \*c\) \{(.*?)ENTER",
               gen8, re.S)
order_checks.append(
    (fn is not None
     and "recomp_hook_senran_dlc_chunk_present(c)" in fn.group(1),
     "generated fn_811a0f4a: hook present sebelum ENTER "
     "(sebelum loop Chunk*.bin state1)"))
# Roster dressing DLC + filter kategori0 + guard equip +
# sanitasi save (2026-12-21): hook baru wajib dipanggil
# generated sebelum ENTER, sanitasi di hook stagec yang ada
# sebelum return OFF, logika murni di dlc_dressing.h.
gen7 = (recomp / "game_part7.c").read_text(errors="ignore")
gen2 = (recomp / "game_part2.c").read_text(errors="ignore")
for gen, fnaddr, hook in (
        (gen7, "fn_8116a508", "senran_dlc_roster"),
        (gen7, "fn_81196a14", "senran_dlc_dressing_cat0"),
        (gen2, "fn_8107b274", "senran_dlc_equip_guard")):
    m = re.search(r"void %s\(Cpu \*c\) \{(.*?)ENTER" % fnaddr,
                  gen, re.S)
    order_checks.append(
        (m is not None
         and ("recomp_hook_%s(c)" % hook) in m.group(1),
         "generated %s: hook %s sebelum ENTER" % (fnaddr, hook)))
# Dressing/panel asli (decode 2026-12-22): fn_811bce96 =
# mission select, bukan dressing. Jalur dressing
# fn_81197f76/98332/986a6 + panel fn_8116b04c wajib hook
# log aktivasi + refresh flag sebelum ENTER.
for fnaddr, hook in (
        ("fn_81197f76", "senran_dlc_dressing_input"),
        ("fn_81198332", "senran_dlc_dressing_input"),
        ("fn_811986a6", "senran_dlc_dressing_input"),
        ("fn_8116b04c", "senran_dlc_panel_nav")):
    m = re.search(r"void %s\(Cpu \*c\) \{(.*?)ENTER" % fnaddr,
                  gen7, re.S)
    order_checks.append(
        (m is not None
         and ("recomp_hook_%s(c)" % hook) in m.group(1),
         "generated %s: hook %s sebelum ENTER" % (fnaddr, hook)))
order_checks.append(
    ("dlc-dressing-input: call=%ld kat=%d count=%d" in hooks_c
     and "dlc-panel-nav: call=%ld mode=%d item=%d cursor=%d"
     in hooks_c,
     "hooks.c: log aktivasi dressing-input + panel-nav "
     "(bedakan scroll list/L/R/panel satu siklus tes)"))
# Grid misi (ninmu, bukan dressing) vc212: roster count32 tetapi scroll
# berhenti Ayame28 karena navigasi grid fn_811bce96 bound34
# melewati karakter flag unlock-nya 0 (flag29-34 belum
# ter-refresh sesudah stagec). Hook refresh wajib dipanggil
# generated sebelum ENTER + roster hook refresh sebelum
# builder membaca flag25/26/27.
gen8_grid = re.search(r"void fn_811bce96\(Cpu \*c\) \{(.*?)ENTER",
                      gen8, re.S)
roster = re.search(
    r"int recomp_hook_senran_dlc_roster\(Cpu \*c\) \{"
    r"(.*?)\n\}", hooks_c, re.S)
order_checks += [
    (gen8_grid is not None
     and "recomp_hook_senran_dlc_grid_flags(c)"
     in gen8_grid.group(1),
     "generated fn_811bce96: hook grid-flags sebelum ENTER "
     "(refresh flag sebelum navigasi skip flag0)"),
    ("recomp_hook_senran_dlc_grid_flags" in hooks_c
     and "dlc_dressing_unlock_flags" in hooks_c
     and "senran_dlc_refresh_unlock_flags" in hooks_c,
     "hooks.c: grid-flags refresh flag unlock dari ready-mask "
     "via dlc_dressing_unlock_flags"),
    (roster is not None
     and "senran_dlc_refresh_unlock_flags" in roster.group(1)
     and roster.group(1).index("senran_dlc_refresh_unlock_flags")
     < roster.group(1).index("fn_8116a508(c)"),
     "roster hook: refresh flag sebelum builder guest "
     "membaca flag25/26/27"),
    # vc213: flag sudah benar dari stagec -> refresh nol
    # perubahan -> nol baris log. Log aktivasi 64 panggilan
    # pertama wajib ada supaya hook engage/tidak engage
    # terbukti dari log HP berikutnya.
    ("dlc_dressing_grid_log_wanted" in hooks_c
     and "grid-nav call=%ld dir=%d cursor=%d char=%d" in hooks_c
     and "builder obj=%#x count=%d added=%d removed=%d"
     in hooks_c,
     "hooks.c: log aktivasi pasti grid-nav 64 pertama + "
     "roster builder tiap panggilan (vc213 nol baris)"),
]
order_checks += [
    (stagec is not None
     and "senran_dlc_save_sanitize" in stagec.group(1)
     and stagec.group(1).index("senran_dlc_save_sanitize")
     < stagec.group(1).index("OFF: flag kostum"),
     "stagec: sanitasi karakter DLC sebelum return OFF "
     "(flag25/26 clear + selected/partner/current aman)"),
    ("dlc_dressing_roster" in hooks_c
     and "dlc_dressing_cat0_roster" in hooks_c
     and "dlc_dressing_equip_guard" in hooks_c
     and "senran_dlc_ready_mask" in hooks_c,
     "hooks.c: roster/cat0/equip-guard memakai logika murni "
     "dlc_dressing.h + mask siap per karakter"),
]
# Panel Karakter kategori0 vc214: filter lama membuang
# 29-34 sesudah builder+refresh UI (count30->24, scroll
# berhenti Ayame, ghost nama basi). Fix wajib: refresh
# flag sebelum builder kategori0, roster mempertahankan
# DLC siap, refresh UI guest diulang bila list berubah.
cat0 = re.search(
    r"int recomp_hook_senran_dlc_dressing_cat0\(Cpu \*c\) \{"
    r"(.*?)\n\}", hooks_c, re.S)
order_checks += [
    (cat0 is not None
     and "senran_dlc_refresh_unlock_flags" in cat0.group(1)
     and cat0.group(1).index("senran_dlc_refresh_unlock_flags")
     < cat0.group(1).index("fn_81196a14(c)"),
     "cat0 hook: refresh flag sebelum builder panel Karakter "
     "meng-enumerasi DLC siap"),
    (cat0 is not None
     and "dlc_dressing_cat0_roster" in cat0.group(1)
     and "dlc_dressing_cat0_filter" not in hooks_c
     and "fn_81196ef2(c)" in cat0.group(1)
     and "fn_81198c1e(c)" in cat0.group(1)
     and "fn_8119743c(c)" in cat0.group(1),
     "cat0 hook: roster DLC siap (bukan filter 29-34) + "
     "refresh baris/cursor/nama bila list berubah"),
    ("dlc-cat0: panel Karakter count %d->%d" in hooks_c,
     "hooks.c: log aktivasi panel Karakter count/last/"
     "offset/cursor tiap builder kategori0"),
]
# Daleman bawah DLC vc214: builder battle/dressing
# menghitung ulang Swim dari copy equip sesudah part
# loader; restore vc214 mengembalikan overflow. Hook
# builder dressing wajib dipanggil generated sebelum
# ENTER, guard wajib RA-aware + pending restore.
gen4 = (recomp / "game_part4.c").read_text(errors="ignore")
m = re.search(r"void fn_810eca58\(Cpu \*c\) \{(.*?)ENTER",
              gen4, re.S)
order_checks += [
    (m is not None
     and "recomp_hook_senran_dlc_part_builder(c)" in m.group(1),
     "generated fn_810eca58: hook builder dressing sebelum "
     "ENTER (restore copy equip sesudah builder)"),
    ("dlc_dressing_builder_ra(c->r[14])" in hooks_c
     and "senran_dlc_builder_pending" in hooks_c
     and "builder == 2" in hooks_c,
     "hooks.c: guard part loader RA-aware builder "
     "battle/dressing + pending restore copy obj"),
    ("recomp_hook_senran_dlc_part_builder" in hooks_c
     and "fn_810eca58(c)" in hooks_c
     and "dlc-part-builder:" in hooks_c,
     "hooks.c: hook builder dressing wrap fn asli + "
     "restore f0-f3 asli + log aktivasi"),
]
# Sentinel equip 868 log vc214: guard wajib jalan di part
# loader + transien restore (bukan tulis permanen record).
order_checks += [
    ("dlc_dressing_sentinel_guard(" in hooks_c
     and "DLC_DRESSING_GUARD_SENTINEL" in hooks_c
     and "sentinel868-default-transien" in hooks_c,
     "hooks.c: sentinel868 guard part loader + log aktivasi"),
    # Pra/Pasca Ayame/Naraku/Kagura: gate fn_8107bede
    # satu-set guest, hook return0 hanya ketiganya siap.
    ("dlc_dressing_bede_override(" in hooks_c
     and "dlc-bede:" in hooks_c
     and "0x8107bede:senran_dlc_bede" in toml,
     "hooks.c+pack: bede override Pra/Pasca + log aktivasi"),
]
# IHOOKS (2026-12-22): sama seperti HOOKS, setiap insn-hook di pack.toml
# wajib benar-benar dipanggil generated code + dideklarasikan game.h.
# Akar guest cap 60 di Native 90/120: numerator pace 60.0f di
# 0x812260a4 tidak pernah ditulis ulang karena ihook-nya belum ada;
# generated lama juga tidak akan memanggil ihook baru tanpa patch
# manual (pola alpha-guard) / regen -- check ini yang membuktikannya.
mi = re.search(r'IHOOKS\s*=\s*"([^"]+)"', toml)
ihooks = []
if mi:
    for tok in mi.group(1).split():
        addr, name = tok.split(":", 1)
        ihooks.append((addr, name))
icalled = {}
ipat = re.compile(r"recomp_ihook_([a-z0-9_]+)\(c,")
for pth in files:
    with pth.open(errors="ignore") as f:
        for line in f:
            if "recomp_ihook_" in line and "extern" not in line:
                for name in ipat.findall(line):
                    icalled[name] = icalled.get(name, 0) + 1
game_h = (recomp / "game.h").read_text(errors="ignore")
order_checks.append((bool(ihooks), "IHOOKS ditemukan di pack.toml"))
for addr, name in ihooks:
    calls = icalled.get(name, 0)
    order_checks.append(
        (calls > 0,
         f"ihook {addr}:{name} dipanggil generated x{calls}"))
    order_checks.append(
        (f"extern void recomp_ihook_{name}(Cpu *c, int reg);" in game_h,
         f"ihook {name}: deklarasi extern di game.h"))
# Pace target: call site wajib persis sesudah movt pembangun 60.0f
# (L_812260a4) dan sebelum vmov s16,r0 (L_812260a8) di game_part10.c,
# dan definisi hooks.c wajib guard reg==0 + konstanta persis + >60.
gen10 = (recomp / "game_part10.c").read_text(errors="ignore")
pace_site = re.search(
    r"L_812260a4:.*?recomp_ihook_senran_pace_target\(c, 0\);"
    r".*?L_812260a8:", gen10, re.S)
order_checks += [
    ("0x812260a4:senran_pace_target" in toml,
     "pack: IHOOKS memuat 0x812260a4:senran_pace_target"),
    (pace_site is not None,
     "generated game_part10.c: pace-target dipanggil sesudah "
     "movt 0x812260a4, sebelum vmov s16 0x812260a8"),
    ("void recomp_ihook_senran_pace_target(Cpu *c, int reg)" in hooks_c
     and "reg != 0 || c->r[0] != 0x42700000u" in hooks_c
     and "rate <= 60" in hooks_c
     and "pace-target: numerator" in hooks_c,
     "hooks.c: pace-target guard reg0+60.0f persis, <=60 nol sentuh, "
     "log aktivasi"),
    ("RECOMP_FRAME_RATES=30,45,60,90,120" in toml,
     "pack: RECOMP_FRAME_RATES memuat 90,120 lagi"),
    # Yoruichi Frantic engine: hook fn_810caea2 wajib terdaftar,
    # dipanggil generated game_part3.c, state sesaat + log handles.
    ("0x810caea2:senran_yoruichi_frantic" in toml,
     "pack: HOOKS memuat 0x810caea2:senran_yoruichi_frantic"),
    ("recomp_hook_senran_yoruichi_frantic(c)) return;"
     in (recomp / "game_part3.c").read_text(errors="ignore"),
     "generated game_part3.c: yoruichi-frantic dipanggil di fn_810caea2"),
    ("yoruichi_frantic_engine_decide(" in hooks_c
     and "yoruichi-frantic engine:" in hooks_c
     and "YORUICHI_FRANTIC_SPOOF_STATE" in hooks_c,
     "hooks.c: keputusan+state sesaat+log handles Frantic Yoruichi"),
    # Tambalan UI/white vc215-vc224 dihapus total (arahan
    # Nelliel 2026-12-22): delay scene11, watchdog white/latch/
    # quad, cleanup pane manual + restore global B, blokir draw
    # fa96/fa4a, scene+aux/intermediate clear, counter common-UI
    # tidak boleh kembali. Pengganti dest guest fn_8117efa2
    # action5 + state7 transisi tutup + SetData state8 sebelum
    # leave guest menulis next=11 sendiri (header/gerbang
    # 2026-12-23; leave langsung state6 melewati state7).
    ("senran_dojo_draw" not in toml
     and "recomp_hook_senran_dojo_draw"
     not in (recomp / "game_part7.c").read_text(errors="ignore")
     and "senran_dojo_draw" not in hooks_c
     and "senran_common_ui_counter" not in toml
     and "recomp_hook_senran_common_ui_counter"
     not in (recomp / "game_part10.c").read_text(errors="ignore")
     and "senran_common_ui_counter" not in hooks_c,
     "pack+generated+hooks: draw-block fa96/fa4a + counter dihapus"),
    ("fb_scene_clear" not in hooks_c
     and "fb_white_watch" not in hooks_c
     and "fb_battle_request" not in hooks_c
     and "fb_dojo_pane_cleanup" not in hooks_c
     and "fb_ui_global_b_restore" not in hooks_c,
     "hooks.c: delay/watchdog/cleanup-manual/B-restore/scene-clear dihapus"),
    ("fn_8117efa2(c);" in hooks_c
     and "FB_DOJO_ACTION_BATTLE" in hooks_c
     and "fb_dojo_transition_arm(generation)" in hooks_c
     and "fb_dojo_transition_take(generation)" in hooks_c
     and "senran_fb_dojo_setdata(c, self, generation," in hooks_c
     and "fn_8117eda0(c);" not in hooks_c
     and "WR32(0x8142612cu, FB_SESSION_SCENE_BATTLE);"
         not in hooks_c,
     "hooks.c: dest efa2+state7+SetData state8, nol leave/next host"),
    # Animasi akhir mode6 + guard pohon UI + counter common-UI.
    ("FB_END_MODE6_SET_FLAG" in hooks_c
     and "FB_END_MODE6_CLEAR_FREEZE" in hooks_c
     and "FB_END_MODE6_POSE_COMPLETE" in hooks_c
     and "freebattle animasi-akhir:" in hooks_c
     and "pose-selesai-sub8-tahan180" in hooks_c
     and "fallback-macet600" in hooks_c
     and "WR32(parent + FB_BATTLE_PARENT_STATE_OFF, 4u);" in hooks_c
     and "FB_EXIT_PENDING_FBEND_MODE6" not in hooks_c,
     "hooks.c: animasi akhir flag80000+cutin+pose sub8, pstate4 saja tanpa next12/pending host"),
    # Diag log-saja animasi menang/Break: field penahan cut-in
    # tipe10 + byte138/flag80000 + gauge Break, nol tulis guest.
    ("senran_fb_mode6_diag_log" in hooks_c
     and "diag-mode6: gen=%d stage=%s" in hooks_c
     and "byte138=%u byte8f4c=%u" in hooks_c
     and "gauge168=" in hooks_c
     and "masuk-substate" in hooks_c
     and "trigger-pstate4" in hooks_c,
     "hooks.c: diag log-saja mode6/Break field cut-in+gauge"),
    ("0x81205850:senran_ui_tree_guard" in toml
     and "recomp_hook_senran_ui_tree_guard(c)) return;"
     in (recomp / "game_part10.c").read_text(errors="ignore")
     and "ui-slot-guard:" in hooks_c
     and "fb_ui_slot_idx_ok(idx, slot_count)" in hooks_c
     and "fb_ui_slot_dispatch_arg(type, i, flag3c)" in hooks_c
     and "WR32(slot, 0)" not in hooks_c,
     "pack+generated+hooks: guard slot UI hybrid vc227"),
    # White vc222/vc226: subobjek battle INLINE parent+0x28.
    # Double-deref lama membuat capture fb-end mustahil lolos.
    ("fb_battle_parent_capture_ok(parent, parent_vtable" in hooks_c
     and "fb_battle_sub_addr(parent)" in hooks_c
     and "RD32(RD32(c->r[0] + 0x28u))" not in hooks_c
     and "const uint32_t sub = RD32(parent + 0x28u)" not in hooks_c
     and "capture DITOLAK" in hooks_c,
     "hooks.c: fb-end capture/tick sub inline parent+0x28 + diag tolak"),
    # Pending-exit: redirect/pause arm, bukan END dini.
    # Parent4 macet diag-saja (audit-mesin-freebattle-20261223):
    # force next12 lama kelas bug vc225 (parent hidup scene12,
    # cleanup telat next15), jadi FBEND4 tidak boleh di-arm lagi
    # dan trigger sekali per signature state, bukan per generasi.
    ("fb_exit_pending_arm(FB_EXIT_PENDING_REDIRECT)" in hooks_c
     and "fb_exit_pending_arm(FB_EXIT_PENDING_FBEND4)" not in hooks_c
     and "FB_END_FORCE_NEXT12" not in hooks_c
     and "FB_END_PARENT4_WAIT" in hooks_c
     and "TIDAK force next12/pending (gate cleanup guest menahan)"
         in hooks_c
     and "triggered_pstate == pstate" in hooks_c
     and "fb_exit_pending_arm(FB_EXIT_PENDING_PAUSE)" in hooks_c
     and "senran_fb_pending_exit_tick(\"watchdog begin-frame\")"
         in hooks_c
     and "exit complete generation=%d" in hooks_c,
     "hooks.c: pending-exit redirect/pause + parent4 diag-saja + trigger signature"),
    # Intercept exit sinkron + entri pane Nirkabel guest
    # (UI berantakan vc231): hook scene manager wajib
    # terdaftar+generated, watchdog thread draw nol tulis
    # next, byte wireless-return 8f4c=1 persis dest guest
    # action4 supaya init Dojo mode3 pane3, complete
    # landed utama dojo-update sebelum init guest.
    ("0x8101661e:senran_scene_manager" in toml
     and "recomp_hook_senran_scene_manager(c)) return;"
     in (recomp / "game_part0.c").read_text(errors="ignore")
     and 'senran_fb_exit_intercept(\n\t\t"scene-manager fn_8101661e entry")'
     in hooks_c
     and 'senran_fb_exit_intercept("watchdog begin-frame")'
     not in hooks_c
     and "WR8(FB_GUEST_WIRELESS_RETURN_ADDR, 1);" in hooks_c
     and "entri pane3 Nirkabel guest" in hooks_c
     and "entri Dojo sesudah exit" in hooks_c
     and 'senran_fb_complete_pending_exit("dojo-update",'
     in hooks_c,
     "pack+generated+hooks: intercept scene-manager saja + wireless-return pane3 + complete dojo-update"),
    # Integrasi paralel 2026-12-23: registry Yoruichi
    # entry6520 (path loader selalu fx00) + anti-kedip
    # half-layer Reduced + token build kedua fix +
    # byte8f4c dibersihkan retry batalkan exit. Checker
    # lama hanya mengunci sisi UI, sisi efek bisa hilang
    # diam-diam saat merge berikutnya.
    ("yoruichi_orange_registry_is_pl31(entry, path)" in hooks_c
     and "pl31-entry=%d pl31-path=%s" in hooks_c
     and "byte8f4c 1->0 retry batalkan exit" in hooks_c
     and "#define YORUICHI_ORANGE_PL31_ENTRY 6520" in
     (ROOT / "nativ-SP/runtime/core/yoruichi_orange_filter.h").read_text()
     and "half_fx_tag_ok" in
     (ROOT / "nativ-SP/runtime/gfx/half_layer.h").read_text()
     and "half_fx_thin_fallback" in
     (ROOT / "nativ-SP/runtime/gfx/half_layer.h").read_text()
     and "fx-blocked-untagged" in
     (ROOT / "nativ-SP/runtime/gfx/gfx_gpu.c").read_text()
     and "exit-pane3-wireless-return8f4c" in
     (ROOT / "nativ-SP/runtime/core/main.c").read_text()
     and "filter-registry-entry6520-path-fx00" in
     (ROOT / "nativ-SP/runtime/core/main.c").read_text()
     and "fx-blocked-untag-light-segment-whole-nothin" in
     (ROOT / "nativ-SP/runtime/core/main.c").read_text(),
     "integrasi: registry entry6520 + half untag/light + token build + retry byte8f4c"),
    # Guard registry UI basi vc222/vc226.
    ("0x8120a0b2:senran_ui_registry_obj0" in toml
     and "0x8120a0c8:senran_ui_registry_objc" in toml
     and "0x8120a0d8:senran_ui_registry_obj10" in toml,
     "pack: HOOKS memuat guard registry UI b2/c8/d8"),
    ("recomp_hook_senran_ui_registry_obj0(c)) return;"
     in (recomp / "game_part10.c").read_text(errors="ignore")
     and "recomp_hook_senran_ui_registry_objc(c)) return;"
     in (recomp / "game_part10.c").read_text(errors="ignore")
     and "recomp_hook_senran_ui_registry_obj10(c)) return;"
     in (recomp / "game_part10.c").read_text(errors="ignore"),
     "generated game_part10.c: guard registry dipanggil getter"),
    ("fb_ui_registry_obj_ok(obj, vtable, slot8, slotc)" in hooks_c
     and "ui-registry-guard:" in hooks_c,
     "hooks.c: guard registry validasi vtable/slot + log entri basi"),
    # Effect-loader-grow: caller+loader+3 unload terdaftar dan
    # dipanggil generated game_part1.c; tiga situs inline 0x1594
    # dialihkan helper offset heap; kill-switch + log aktivasi.
    (all(x in toml for x in (
        "0x810373aa:senran_effect_caller",
        "0x81035e40:senran_effect_loader",
        "0x81035c0a:senran_effect_unload_one",
        "0x81035c8e:senran_effect_unload_all",
        "0x81035d28:senran_effect_destroy")),
     "pack: HOOKS memuat effect caller/loader/unload/destroy"),
    (all(x in (recomp / "game_part1.c").read_text(errors="ignore")
         for x in (
        "recomp_hook_senran_effect_caller(c)) return;",
        "recomp_hook_senran_effect_loader(c)) return;",
        "recomp_hook_senran_effect_unload_one(c)) return;",
        "recomp_hook_senran_effect_unload_all(c)) return;",
        "recomp_hook_senran_effect_destroy(c)) return;",
        "senran_effect_model_array_offset(RD32(c->r[13] + 2612))",
        "senran_effect_model_array_offset(c->r[1])",
        "senran_effect_model_array_offset(c->r[0])"))
     and "= 0x1594u" not in (recomp / "game_part1.c").read_text(errors="ignore"),
     "generated game_part1.c: effect hooks + 3 situs offset heap"),
    ("effect_loader_action_for_count(count)" in hooks_c
     and "RECOMP_EFFECT_LOADER_GROW" in hooks_c
     and "effect-loader-grow loader:" in hooks_c
     and "effect-loader-grow unload:" in hooks_c
     and "const uint32_t r6 = 0;" in hooks_c
     and "manager ? 1u : 0u" not in hooks_c
     and "registry_has_cue" in hooks_c
     and "repatch_yoruichi_gate_clear"
         in (ROOT / "nativ-SP/runtime/core/repatch.h").read_text()
     and "repatch_yoruichi_gate_clear"
         in (ROOT / "nativ-SP/runtime/ui/overlay.cpp").read_text(),
     "hooks.c: grow r6=0 + filter registry-cue + gate-clear toggle OFF"),
]

for ok, msg in order_checks:
    print(("ok   " if ok else "FAIL ") + msg)
    fails += 0 if ok else 1

print("hooks_generated_check:",
      "all checks passed" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
