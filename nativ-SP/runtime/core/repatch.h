/*
 * A game's data mods, as the Vita plugin rePatch lays them (REPATCH-01): loose files over the game's app0:, read in
 * their place. On the console rePatch takes ux0:rePatch/<title>/<path> for app0:<path> when that file is there; a
 * translation patch replaces the game's data archives that way, without touching its program. Here the player's mods
 * lie in the library as decrypted/<title>/repatch/<mod>/ (each a copy of the folder that goes to ux0:rePatch/<title>/),
 * and every run's <RECOMP_FS>/repatch links there (pipeline/vitarecomp.py link_mods), so a mod is switched on or off
 * without a build: a mod is off while decrypted/<title>/repatch/<mod>.off is there (the launcher's Mods page).
 *
 * Order: a mod's file > the update's > the game's. Senran v117: the update data layer is
 * fs/repatch/00-update (PkgImporter), so it sorts LAST here whatever its name would do --
 * a user mod always wins over 00-update, and 00-update wins over app0. Several user mods
 * on: the first by name (bytewise) that has the file wins; the launcher's MODS page names
 * them NNN-<slug> (010-, 020-, ...) so priority up/down is that name order.
 * A mod never changes the game's code: Nativ's game is recompiled from the eboot.bin its pack recognises by SHA-256,
 * so eboot.bin, sce_module/ and any .self/.suprx/.elf in a mod are refused, said (the first 16 times) (the files a pipeline add
 * of a mod leaves out too). Only files are replaced or added; a folder's listing stays the game's. A mod is read only:
 * nothing is written into it (io.c's read-only check covers <RECOMP_FS>/repatch as it does app0).
 * RECOMP_REPATCH=0 runs the game without any mod.
 *
 * Senran v118, per-entry Chunk overlay: most of Senran's data is not loose app0 files but entries inside
 * app0:tpk/ChunkXX.tpk, indexed by app0:Fnames/filename.bin (internal path -> chunk + index) and
 * app0:tpk/ChunkXX.bin (index -> size + offset in the .tpk). A mod file at an internal path (e.g.
 * Model/Playable/pl01_00/pl01_00_H.cat, padded to the original entry's exact size) therefore overlays just
 * that entry's byte range when the game reads the .tpk (io.c sceIoRead/Pread, fios.c fallback reads; the
 * real libfios2 ends in sceIo too). Same priority order as whole files (user mods in name order, .off
 * skipped, 00-update last). Senran v119: a different-size entry (larger or smaller) is no longer
 * refused -- it lives at a virtual-append offset past the .tpk's real end, the ChunkXX.bin table the
 * game reads is patched to point at it, .tpk reads there are filled from the mod file past host EOF,
 * and stat/lseek-END/FIOS size report the virtual size; same-size entries keep the in-place path.
 * The whole-file overlay above is unchanged and
 * still resolves filename.bin / ChunkXX.bin / ChunkXX.tpk themselves; a per-entry overlay applies over a
 * whole-file .tpk only from the same or a higher-priority mod, never from a lower one. The index is
 * parsed once, lazily at the first Chunk .tpk open. RECOMP_REPATCH=0 disables this too.
 *
 * Senran v120, context-aware overlay (dressing room): a mod.json may carry
 * "context_overlay":{"dressing_room":{"<internal path>":"original", ...}} (validated at import by
 * ModStore.java, re-validated here). While the dressing-room context is active, a winning entry whose
 * own mod has such a rule is served the ORIGINAL entry bytes (orig_off/orig_size, zero-padded to the
 * mod entry's size) instead of the mod bytes; offset/size the game sees never change, so the cached
 * ChunkXX.bin table stays valid in both contexts (turning the overlay off would point the game past
 * EOF for virtual entries). Senran v121 (phone log importer120 2026-12-18 12:50 WIB): ENTER fired and
 * Uniform_L was served original, but dressing then loaded the unruled Ninja_L mod entry and crashed
 * (call to 0, lr 0x810f1265, the same dressing crash as v119) -- dressing instantiates the whole
 * costume batch (Uniform+Ninja+weapon L/H), not just the worn outfit. So a mod that declares any
 * dressing_room rule now serves original for ALL its Model/Costume/ and weapon (wpn) entries in
 * dressing, ruled or not; face/hair/UI entries without a rule still always serve the mod (head stays
 * the mod character, body+weapon are the game's own). Gameplay after EXIT serves the mod again,
 * transform outfit included.
 * Context is detected from entry reads inside the .tpk (file opens give no scene signal): reads
 * overlapping Ui/dress_room.cat, Ui/dress_uispt.bin, Placement/bg/dress_bg*, Motion/Room/
 * Dress_Motion.cat or Binary/Room/Dress_MotSpt.bin enter it; Ui/beach_menu|mission_select|chr_select|
 * shop_menu|data_room|net_lobby|title.cat or Model/Field/ leave it. Names are resolved through the
 * effective filename.bin + ChunkXX.bin at build time, never hard-coded offsets. No rules (or
 * RECOMP_CONTEXT_OVERLAY=0) = no watchlist and zero per-read cost, exactly v119. Transitions and the
 * first original serve per entry are logged with a shared sequence counter so the phone log proves
 * signal-before-costume ordering instead of it being assumed.
 *
 * Senran v122, live MODS on/off + Miyabi body options (android-importer/MODS_BODY_V122.md):
 * the entry map is built for EVERY installed mod, on or off. The highest-priority candidate of an
 * entry defines its slot (virtual offset + size, bin table patched once); at read time the
 * highest-priority candidate whose mod is currently on (no <mod>.off, checked per read, so the
 * in-game Game > MODS toggle -- which writes/removes that same .off marker the launcher uses --
 * applies at the next mission load / file re-read) is served, padded to the slot; no candidate on
 * = original bytes padded to the slot. Offsets/sizes the game sees never change, so a cached bin
 * table stays valid across toggles. A candidate file larger than the slot is skipped (never
 * truncated). Whole-file overlay likewise checks .off per open. A mod imported mid-run is not in
 * the map until the next Play. Body options: a ruled mod's Model/Costume/Uniform|FreeCos entries
 * are its NORMAL outfit and Model/Costume/Ninja its TRANSFORM outfit; settings miyabi_body_normal
 * (default 0 = Ikaruga/original) and miyabi_body_transform (default 1 = Miyabi/mod) pick original
 * vs mod bytes per class in gameplay, live from settings_int (the in-game menu saves them).
 * Weapon/face/hair stay mod in gameplay; dressing still serves original costume+weapon (v121)
 * whatever the body choice. RECOMP_CONTEXT_OVERLAY=0 disables context + body (v119 behaviour).
 * Serve decisions are logged when they change per entry, so the phone log proves activation.
 *
 * Senran v138 (Nelliel 2026-12-18 22:34 WIB: transform/Frantic clothes must be a
 * MOD, not a built-in APK patch -- "update apknya supaya gak jadi patch bawaan"):
 * the whole state_patch/Frantic runtime added in v125-v136 (compose precedence,
 * BRKS-plain shader-id patch, BRK3/all-states clothes retag, break-state closure,
 * donor capture/transplant, synthetic costume slots, enlarged Ninja slots) is
 * DELETED from this file, not merely gated off as in the v137 rollback. The APK
 * serves mod bytes exactly as a plain overlay (whole-file + per-entry Chunk,
 * priority/.off live toggle, dressing original, Miyabi body options, Free Battle
 * dynamic slots) and never rewrites a served CAT. A transform/Frantic clothes
 * change therefore has to arrive as ordinary overlay CATs in a mod zip.
 * Old mods that declare "state_patch" in mod.json are still ignored entirely
 * (whole-file and per-entry, even while ON): their CATs were baked assuming the
 * deleted runtime (compose/retag/transplant) and were proven buggy in menu and
 * battle on Nelliel's phone (v135/v136), so serving them as plain overlay would
 * reintroduce that breakage silently. The new plain-overlay mod must not declare
 * state_patch. Everything else from v137 stays.
 *
 * Senran Free Battle in-game (panel Game > FREE BATTLE, juga terbuka saat masuk
 * Nirkabel Lokal/Wireless Local di Dojo): overlay 005-freebattle (v120, ditulis
 * launcher atau panel in-game freebattle.h) sekarang DYNAMIC. Mod 005 disintesis
 * di scan bila foldernya belum ada (gate: Fnames/filename.bin ada, jadi game
 * non-Chunk tidak berubah), dan slot dinamis dipasang sejak start untuk
 * Binary/Mission/arcade.bin + semua Placement/pl00..pl24/ac000.cat (ukuran slot
 * = entri asli, patch Free Battle memang same-size; bila mod lain untuk entri
 * yang sama lebih besar, slot tumbuh ke ukuran terbesar grup itu). Serve
 * men-stat file per read: file belum ada / .off ada = kandidat dilewati
 * (fallback/original), file ada = dibaca segar (open per serve, bukan fd cache)
 * jadi ganti karakter/musuh/stage dari panel berlaku pada load misi berikutnya
 * tanpa restart, termasuk karakter yang placement-nya belum pernah ada.
 * Perubahan file (ino/mtime) di-log "freebattle serve:". Ui/net_lobby.cat
 * di-watch terpisah (satu range, debounce 5 dtk): read-nya menaikkan
 * repatch_net_lobby_seq() yang di-poll overlay.cpp untuk membuka panel.
 * RECOMP_FREEBATTLE=0 mematikan sintesis+watch (perilaku v126 persis untuk
 * 005 yang sudah ada sebagai folder nyata: tetap mod biasa, tapi file-nya
 * tetap dibaca segar karena dynamic ditandai dari path-nya).
 *
 * Senran v168 rollback basis v157 (log v167: dressing force-close, voice
 * hilang, Free Battle call-to-0): hanya tiga carry-over di file ini.
 * (1) Anti-truncate: slot tidak pernah lebih kecil dari entri asli --
 * slot = max(original, kandidat teratas, kandidat terbesar grup
 * Free Battle/patch); mod lebih kecil (wpn12 Gintoki OFF: asli
 * 396992/329408) serve in-place zero-padded, original utuh saat OFF.
 * (2) Patch-as-overlay core v165 tanpa registrasi DLC: 00-update tidak
 * pernah serve Fnames/filename.bin atau tpk/Chunk*.bin/.tpk whole-file
 * (indeks base tetap efektif); entri patch yang punya slot base jadi
 * kandidat 00-update di atas slot itu (src_off ke Chunk patch), entri
 * patch-only dihitung/log unavailable, ukuran 0 ditolak, indeks patch
 * rusak dilewati dan base jalan terus.
 * (3) SEMUA sound/ files dari 00-update dikecualikan (whole-file, per-entry,
 * kandidat patch): ACF/ACB/AWB/sysvoice base tetap koheren (patch ACF
 * + ACB/AWB/sysvoice memutus kategori volume/voice). Mod pengguna
 * sound/ files tetap menang seperti biasa.
 *
 * Senran v182 delta mod kecil (Nelliel 2026-12-20: kaos SUGOI DEKAI
 * harusnya 1 mod kecil, bukan 3 pack 169+351+358 MB; Break Off mod
 * kecil terpisah): mod.json boleh mendeklarasikan
 *   "runtime_patch":{"kind":"uzaki_shirt","payload":"runtime_patch/uzaki_textures.bin"}
 *   "runtime_patch":{"kind":"break_off"}
 * (divalidasi ModStore.java saat impor, divalidasi ulang di sini;
 * deklarasi rusak = deklarasi diabaikan + log, file polos mod tetap
 * disajikan; mod lama tanpa runtime_patch tidak berubah; mod lama
 * state_patch tetap diabaikan utuh termasuk bila ikut mendeklarasikan
 * runtime_patch). Ini BUKAN kebangkitan runtime Frantic v125-v136:
 * hanya dua transformasi CAT sempit ini, tanpa compose/state/donor
 * capture umum. Urutan serve per slot kostum
 * Model/Costume/{Uniform,FreeCos,Ninja}/NN[a]_0[0-4]_[HL].cat yang
 * entri base-nya present (1004 slot): (1) kandidat pemenang dipilih
 * seperti biasa (prioritas + .off live + dressing/body original);
 * (2) kaos adalah kandidat di posisi prioritasnya sendiri -- hanya
 * bila tidak ada mod ON di atasnya yang memenangkan path itu (jadi
 * di bawah Miyabi+sweater keduanya tetap menang utuh; transform-bura
 * di bawah kaos kalah, tetap matikan saat kaos ON) dan bukan serve
 * original dressing/body, CAT asli disintesis jadi kaos: geometri
 * donor FreeCos31_03 NTRL BAKU/HIN clothes00 dari data game pengguna
 * sendiri (jeans skirt00 tidak diambil), tekstur repaint dari payload
 * kecil mod, slot bura/host persis resep pack lama (994 CAT;
 * Uniform/FreeCos/Ninja 01_00 + Uniform07_00 sengaja dikecualikan,
 * Uniform20_00_H/L tanpa bura/host = sintesis gagal, original
 * disajikan + log); (3) Break Off adalah post-process sesudah
 * pemenang/kaos: tag BRK0/BRK1/BRK2 dibuat sama dengan NTRL (pakaian
 * pemenang tampil utuh saat break), BRK3 Frantic + BRKS transformasi
 * tidak disentuh, berlaku di atas sweater/kaos karakter lain.
 * v192 (Nelliel: Miyabi sudah ada bawaan break-off-nya): slot kostum
 * karakter 01 Uniform/FreeCos/Ninja 01[a]_0[0-4]_[HL].cat SELALU
 * dilewati Break Off sepenuhnya (tanpa kandidat sintetik/slack/retag,
 * berapa pun prioritas mod Break Off) supaya bawaan Miyabi/Ikaruga
 * tidak ditimpa; karakter lain tidak berubah. Log scan mencetak
 * counter break-skip-01. Slot
 * runtime diberi slack (kaos H +512 KiB / L +192 KiB, break-off saja
 * +4 KiB di atas max(original,kandidat terbesar)) sejak mod delta
 * terpasang ON atau OFF supaya toggle live aman; hasil transformasi
 * yang melebihi slot / gagal parse / donor-payload tidak valid =
 * byte pemenang/original disajikan + log, tidak pernah crash dan
 * tidak pernah terpotong. OFF keduanya = byte original/pemenang
 * persis (padding nol slot seperti mekanisme v119/v122). Kostum
 * patch/DLC tanpa slot base, Swim, dan set Bura tidak termasuk.
 * Hasil transformasi di-cache satu slot terakhir (baca parsial
 * berurutan tidak mensintesis ulang).
 *
 * DLC kostum patch tahap A (sesudah v188, audit
 * audit-dlc-patch-20261220): toggle dlc_patch_costume default OFF
 * (= v188 persis: patch-only tidak diregistrasi, filename/Chunk
 * patch tidak pernah whole-file), env RECOMP_DLC_PATCH_COSTUME
 * menang, kill switch file repatch/dlc-patch-costume.off (dan
 * 00-update.off) mematikan walau toggle ON. Toggle ON saja
 * tidak cukup: data update wajib benar-benar terpasang
 * (repatch_update_data_installed: filename.bin + pasangan
 * Chunk22-33.bin/.tpk); update absen/kosong = persis
 * base-only, present Chunk06-21 tidak disetel dan guest
 * tidak membaca chunk patch saat boot/Free Battle (vc227).
 * ON + update terpasang hanya
 * meregistrasi entri patch-only allowlist audit: FreeCos +
 * Swim/Bura + Model/Acc/canbadge + hr85-94 (358 entri di chunk
 * patch HP 22/24/26-33), CAT parse valid + pasangan H/L lengkap
 * (canbadge tunggal), yang gagal di-skip + log. Registrasi =
 * filename.bin gabungan (base + entri tahap A saja, flag/index
 * patch dipertahankan, chunk patch di-remap slot guest 6-21
 * v197) ditulis ke cache
 * repatch/.dlc-stagea-filename.bin dan diserve menggantikan
 * filename base; ChunkXX.bin/.tpk patch hanya whole-file untuk
 * chunk yang punya entri terdaftar. Sound/action/Ui/Binary/
 * Placement/effect/Obj/Field patch tetap base (pengecualian
 * v168-v171 utuh). Tahap B (v191, toggle sama): cosinfo master
 * ditambah dari patch hanya slot FreeCos terdaftar (master lain
 * di-nol-kan), accoffset record patch ditambah, nama JP.cat
 * section2 id tahap A diisi dari patch (terjemahan ID utuh), dan
 * EVD alias sempit grup CFR/CUW/XHR/ABO/AEX berlisensi CA/CD/CH
 * (repatch_dlc_evd_alias, apputil DrmOpen) supaya dressing
 * meng-enumerasi FreeCos70-79/90-98 + Swim/Bura + canbadge +
 * hr85-94 bernama. OFF = v190 persis. Karakter ekstra
 * Ayame/Ryofu/Sonsaku/Ayane/Rin/Daidoji/Kan'u/Naraku/True
 * Kagura atomik terkunci _00 (di bawah); tag-team DITUNDA
 * eksplisit. Toggle berubah berlaku pada baca filename
 * berikutnya / restart (guest meng-cache filename di RAM).
 *
 * v194: (1) slot overlay = max(original, SEMUA kandidat grup)
 * + slack delta tetap (kaos H512/L192 KiB, Break Off +4 KiB;
 * keduanya dijumlah) -- kandidat bawah yang lebih besar (mis.
 * Miyabi ON di bawah kaos OFF kecil) tidak lagi ke-skip diam;
 * file>slot (dinamis tumbuh/file berubah sesudah build) di-log
 * sekali per entry. (2) runtime_patch: deklarasi pertama yang
 * ON per kind yang dipilih (posisi/prioritas kaos = posisi mod
 * ON itu), semua OFF = deklarasi pertama (slot/slack tetap
 * untuk toggle live); slot01 tetap exclude Break Off. Kostum
 * DLC patch-only FreeCos terdaftar tahap A ikut retag Break
 * Off (kandidat sintetik di chunk patch, bin patch di-overlay
 * virtual-append; kaos tidak). (3) Botak: Model/Playable/ +
 * Model/Acc/ patch asset-base (base hair/face/acc utuh, mod
 * pengguna tetap menang); pengecualian sempit hanya entri
 * tahap A hr85-94/canbadge patch-only saat toggle DLC ON.
 * 00-update OFF = kandidat patch tidak dikumpulkan sama sekali
 * (OFF identik tanpa 00-update, termasuk ukuran slot); ON
 * memicu rescan live reload. (4) DLC tahap C di pack hooks:
 * flag unlock runtime-only sesudah fn_8107de10, toggle sama,
 * OFF persis v193 (lihat packs/PCSE00787/hooks.c).
 *
 * Log identifikasi mod: scan mencetak versi mod.json + hash
 * fnv1a64 isi mod (cap 32 MiB, 00-update/005 dilewati), serve
 * mencetak part/path/winner/hash, dan dressing mencetak
 * dressing-part sekali per entri per ENTER + tiap keputusan
 * berubah (watchlist dressing selalu dibangun untuk log;
 * serve-original tetap hanya ruled mod).
 */
#ifndef REPATCH_H
#define REPATCH_H
#include "freebattle_session.h" /* v153 session-only 005 serve */
#include "fulllog.h"   /* fulllog: file/entry yang benar-benar diserve (dedupe per path+sumber) */
#include "yoruichi_orange_filter.h" /* gate transplant 206 cue oren pl31 */
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define REPATCH_MAX 32

/* Free Battle wireless-lobby signal, shared across the TUs including this
 * header (io.c + fios.c each have their own static entry map) and read by
 * overlay.cpp: weak so the two definitions merge into one counter. */
__attribute__((weak)) int repatch_net_lobby_seq_shared;
__attribute__((weak)) int64_t repatch_net_lobby_last_ms_shared;
__attribute__((weak)) int repatch_net_lobby_seq(void) {
	return __atomic_load_n(&repatch_net_lobby_seq_shared, __ATOMIC_ACQUIRE);
}
/* v148: masuk Nirkabel kena sceNetCheckDialog sebelum net_lobby.cat
 * terbaca (log v147: net check x2, lobby read 0, panel tidak terbuka).
 * Dialog init memberi sinyal yang sama ke overlay: panel CPU terbuka,
 * pemeriksaan jaringan dilewati untuk mode 1vs1 sendiri. */
__attribute__((weak)) void repatch_wireless_cpu_signal(void) {
	fb_adhoc_connected_clear("panel Nirkabel dibuka manual"); /* vc234 */
	const int seq = __atomic_add_fetch(&repatch_net_lobby_seq_shared, 1, __ATOMIC_ACQ_REL);
	fprintf(stderr, "freebattle mode: wireless menu selected, net check dialog intercepted seq=%d, CPU panel signalled (v148, adhoc check skipped)\n", seq);
}

/* Gate khusus mod Yoruichi (2026-12-22, source+simulasi, belum build):
 * jalur Frantic APK/engine KHUSUS mod ini = gate ini + hook
 * fn_810caea2 (update efek Frantic asli) di pack hooks: state
 * pemain pl31 disetel 3 hanya selama satu panggilan fungsi asli
 * itu lalu dipulihkan persis, engine sendiri spawn 12 emitter
 * com_inochi00-05. Trigger cue di file mod saja tidak muncul di
 * HP (Ryofu tidak pernah state 3/4). Gate menyala hanya bila
 * effect/pl31.cat, effect/com.cat, atau
 * Binary/Action/pl31_anim.bin benar-benar dimenangkan
 * (ter-serve) mod ON yang namanya mengandung "yoruichi"
 * (case-insensitive). Mod OFF / mod lain / Ryofu biasa tidak
 * pernah menyalakannya. Latch per proses: toggle OFF tengah
 * sesi tetap menghentikan serve file berikutnya seperti biasa,
 * gate bersih pada Main/restart berikutnya. Flag weak-shared
 * antar TU (io.c/fios.c) dan dibaca pack hooks. */
__attribute__((weak)) int repatch_yoruichi_frantic_gate_shared;
__attribute__((weak)) int repatch_yoruichi_frantic_gate_on(void) {
	return __atomic_load_n(&repatch_yoruichi_frantic_gate_shared,
	                       __ATOMIC_ACQUIRE);
}
/* Gate oren terpisah (Nelliel 2026-12-22 "filter efek Ryofu saja
 * semua efek oren"): hanya menyala bila effect/pl31.cat transplant
 * besar v0.15 (>=6.000.000 B, berisi semua 206 cue com oren)
 * benar-benar dimenangkan mod Yoruichi ON. Gate Frantic di atas
 * tidak cukup: v0.14 pl31.cat 762.816 B tidak berisi 206 cue itu,
 * redirect eksplisit ke registry pl31 akan gagal spawn tanpa
 * fallback. V0.14 tetap Frantic + com.cat oren lama, filter mati. */
__attribute__((weak)) int repatch_yoruichi_orange_gate_shared;
__attribute__((weak)) int repatch_yoruichi_orange_gate_on(void) {
	return __atomic_load_n(&repatch_yoruichi_orange_gate_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int repatch_yoruichi_name_match(const char *name) {
	if (!name) return 0;
	static const char needle[] = "yoruichi";
	const size_t nl = sizeof needle - 1;
	for (const char *p = name; *p; p++) {
		size_t k = 0;
		while (k < nl && p[k] &&
		       (p[k] >= 'A' && p[k] <= 'Z' ? p[k] + 32 : p[k]) ==
		           needle[k]) k++;
		if (k == nl) return 1;
	}
	return 0;
}
static inline int repatch_yoruichi_path_match(const char *rel) {
	if (!rel) return 0;
	while (*rel == '/') rel++;
	if (rel[0] == '.' && rel[1] == '/') rel += 2;
	return !strcasecmp(rel, "effect/pl31.cat") ||
	       !strcasecmp(rel, "effect/com.cat") ||
	       !strcasecmp(rel, "Binary/Action/pl31_anim.bin");
}
static inline int repatch_yoruichi_gate_decide(const char *mod_name,
                                               const char *rel, int on) {
	return on && repatch_yoruichi_name_match(mod_name) &&
	       repatch_yoruichi_path_match(rel);
}
static inline int repatch_yoruichi_orange_gate_decide(
		const char *mod_name, const char *rel, int on,
		uint64_t served_bytes) {
	if (!on || !repatch_yoruichi_name_match(mod_name) || !rel)
		return 0;
	while (*rel == '/') rel++;
	if (rel[0] == '.' && rel[1] == '/') rel += 2;
	return !strcasecmp(rel, "effect/pl31.cat") &&
	       served_bytes >= YORUICHI_ORANGE_PL31_MIN_BYTES;
}
/* Panggil hanya pada serve yang benar-benar menang, dengan ukuran
 * file pemenang. Log sekali saat latch 0->1; pemenang lain/OFF
 * tidak menyalakan dan tidak log. */
static inline void repatch_yoruichi_gate_note(const char *mod_name,
                                              const char *rel, int on,
                                              uint64_t served_bytes) {
	if (repatch_yoruichi_gate_decide(mod_name, rel, on) &&
	    !__atomic_exchange_n(&repatch_yoruichi_frantic_gate_shared, 1,
	                         __ATOMIC_ACQ_REL))
		fprintf(stderr, "yoruichi-frantic gate ON mod=\"%s\" path=%s "
		        "(khusus mod Yoruichi; Frantic engine fn_810caea2 "
		        "state sesaat pemain pl31)\n",
		        mod_name, rel);
	if (repatch_yoruichi_orange_gate_decide(mod_name, rel, on,
	                                        served_bytes) &&
	    !__atomic_exchange_n(&repatch_yoruichi_orange_gate_shared, 1,
	                         __ATOMIC_ACQ_REL))
		fprintf(stderr, "yoruichi-orange gate ON mod=\"%s\" path=%s "
		        "size=%llu (transplant 206 cue com oren di pl31; "
		        "filter spawn fn_8103636e khusus pemain Ryofu, "
		        "karakter lain com original)\n",
		        mod_name, rel, (unsigned long long)served_bytes);
}
/* Toggle mod Yoruichi OFF di dalam game berlaku load misi
 * berikutnya TANPA restart proses (overlay mods_set_on), jadi
 * latch gate per proses wajib dibersihkan di toggle itu; kalau
 * tidak, Frantic engine tetap menyala untuk Ryofu stock dan
 * gate oren basi (filter spawn kini juga menolak redirect bila
 * cue absen di registry pl31 stock). Serve pemenang berikutnya
 * menyalakan lagi lewat gate_note bila mod Yoruichi lain masih
 * ON/menang. Weak supaya overlay bisa memanggil antar-TU. */
__attribute__((weak)) void repatch_yoruichi_gate_clear(
		const char *why) {
	const int frantic = __atomic_exchange_n(
		&repatch_yoruichi_frantic_gate_shared, 0,
		__ATOMIC_ACQ_REL);
	const int orange = __atomic_exchange_n(
		&repatch_yoruichi_orange_gate_shared, 0,
		__ATOMIC_ACQ_REL);
	if (frantic || orange)
		fprintf(stderr, "yoruichi gate OFF frantic=%d orange=%d "
		        "(%s; mod OFF original, serve berikutnya "
		        "menyalakan lagi bila mod Yoruichi menang)\n",
		        frantic, orange, why ? why : "toggle OFF");
}

/* Gate daleman Yoruichi per konteks karakter (2026-12-23,
 * screenshot dressing Model: dummy Bura/Swim _06 dicabut dari
 * mod -> kancut putih asli muncul di atas baju hitam Yoruichi;
 * dummy dipertahankan -> Ayane/Sonsaku/Kan'u/base style6 ikut
 * kehilangan daleman karena slot _06 bersama). Fix APK:
 * dummy mod DIPERTAHANKAN di paket Yoruichi, tetapi serve
 * Bura/Swim *_06 hanya menang untuk konteks pl31 Ryofu dengan
 * toggle yoruichi_body=Yoruichi; konteks karakter lain (dan
 * toggle Ryofu, dan konteks belum diketahui) serve original.
 * Konteks = karakter part loader fn_8107b274 terakhir (hook
 * equip guard, r2=pl, jalan di builder dressing fn_810eca58
 * maupun battle fn_810ebda6 sebelum descriptor Swim/Bura
 * dihitung/dibaca) + builder dressing fn_810eca58 (r1=pl).
 * Serve chunk tidak punya konteks karakter sendiri, jadi
 * konteks global atomik ini jembatannya -- pola sama flag
 * dressing_room di bawah. Risiko yang wajib dibuktikan log
 * HP: descriptor CAT guest per file-id bisa meng-cache byte
 * konteks sebelumnya (ganti karakter dressing Ryofu<->Ayane
 * dua arah + battle sesudah dressing); preseden context
 * dressing/body-toggle menunjukkan part set dibangun ulang
 * dan CAT dibaca lagi, tetapi itu bukan bukti untuk slot
 * _06. Log serve gate di bawah menyebut konteks tiap
 * keputusan (dedupe per path+keputusan) supaya log HP
 * membedakan cache vs gate tidak engage. Paket tanpa dummy
 * (tanpa-dummy 2026-12-23) tidak punya kandidat _06: gate
 * inert, kancut tetap muncul -- paket yang dipakai wajib
 * Yoruichi jari ACT lama yang masih membawa dummy. */
__attribute__((weak)) int repatch_daleman_context_pl_shared = -1;
__attribute__((weak)) void repatch_daleman_context_set(int pl) {
	if (pl < 0 || pl > 34) return;
	__atomic_store_n(&repatch_daleman_context_pl_shared, pl,
	                 __ATOMIC_RELEASE);
}
static inline int repatch_daleman_context_pl(void) {
	return __atomic_load_n(&repatch_daleman_context_pl_shared,
	                       __ATOMIC_ACQUIRE);
}
/* Path daleman slot bersama badan06: Bura tipe0-4 + Swim
 * tipe0-5, H/L. Di luar itu (badan lain, kostum, efek)
 * gate tidak pernah menyentuh. */
static inline int repatch_yoruichi_daleman_path(const char *rel) {
	if (!rel) return 0;
	while (*rel == '/') rel++;
	if (rel[0] == '.' && rel[1] == '/') rel += 2;
	const int swim = !strncasecmp(rel, "Model/Costume/Swim/", 19);
	const int bura = !strncasecmp(rel, "Model/Costume/Bura/", 19);
	if (!swim && !bura) return 0;
	const char *f = rel + 19;   /* "TT_06_H.cat" */
	if (f[0] != '0' || f[1] < '0' ||
	    f[1] > '0' + (swim ? 5 : 4)) return 0;
	return f[2] == '_' &&
	       f[3] == '0' && f[4] == '6' && f[5] == '_' &&
	       (f[6] == 'H' || f[6] == 'L') &&
	       !strcasecmp(f + 7, ".cat");
}
/* Keputusan serve daleman _06 pemenang mod Yoruichi:
 * 1 = dummy mod menang (hanya pl31 + body Yoruichi),
 * 0 = original (karakter lain/toggle Ryofu/konteks kosong),
 * -1 = bukan urusan gate (path lain / pemenang bukan mod
 * Yoruichi: perilaku serve lama persis). */
static inline int repatch_yoruichi_daleman_decide(
		const char *mod_name, const char *rel,
		int context_pl, int yoruichi_body) {
	if (!repatch_yoruichi_name_match(mod_name) ||
	    !repatch_yoruichi_daleman_path(rel))
		return -1;
	return context_pl == 31 && yoruichi_body ? 1 : 0;
}

/* settings table (settings.c; repatch_test stubs these) */
int settings_int(const char *key, int def);
unsigned settings_gen(void);
typedef void (*repatch_fold_fn)(char *buf, size_t root_len);
static void repatch_chunk_ensure(const char *fs_root, repatch_fold_fn fold);

/* Update/patch benar-benar terpasang? Folder 00-update saja
 * tidak cukup: impor setengah jalan/kosong tidak boleh
 * dianggap patch. Syarat minimum data yang dipakai tahap A:
 * Fnames/filename.bin terbaca (>= header 8B) + minimal satu
 * pasangan tpk/Chunk22-33.bin/.tpk nonzero. Tanpa itu guest
 * tidak boleh diberi tahu chunk patch ada (present
 * Chunk06-21 hook fn_811a0f4a): log vc227 polosan toggle
 * tersimpan ON + update ABSENT tetap menyetel present,
 * guest membuka 14 Chunk06-21.bin yang tidak ada saat boot
 * dan jalur DLC/Free Battle mengasumsikan data patch.
 * Arahan Nelliel 2026-12-22: belum ada update/patch
 * terpasang = jangan dibaca saat Free Battle; gate ini
 * menutupnya sejak boot (present/stagec/roster/EVD alias
 * semua lewat repatch_dlc_stagea_enabled di bawah), jadi
 * perilaku persis base-only walau toggle tersimpan ON.
 * Toggle OFF tidak membayar stat ini sama sekali; update
 * terpasang berhenti di pasangan chunk pertama. */
static inline int repatch_update_data_installed(const char *fs_root) {
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/00-update", fs_root);
	if (stat(p, &st) || !S_ISDIR(st.st_mode)) return 0;
	snprintf(p, sizeof p,
	         "%s/repatch/00-update/Fnames/filename.bin", fs_root);
	if (stat(p, &st) || !S_ISREG(st.st_mode) || st.st_size < 8)
		return 0;
	/* Header filename wajib masuk akal (count u32 di +4,
	 * 8+count*8 <= ukuran, sama validasi patch_candidates):
	 * filename 8B sampah + satu pasangan chunk bukan update
	 * terpasang, guest tidak boleh probing present karenanya. */
	{ FILE *f = fopen(p, "rb");
	  if (!f) return 0;
	  uint8_t hdr[8];
	  const size_t got = fread(hdr, 1, sizeof hdr, f);
	  fclose(f);
	  if (got != sizeof hdr) return 0;
	  const uint32_t count = (uint32_t)hdr[4] |
	      ((uint32_t)hdr[5] << 8) | ((uint32_t)hdr[6] << 16) |
	      ((uint32_t)hdr[7] << 24);
	  if (!count || count > 100000u /* REPATCH_CHUNK_MAX_INDEX */ ||
	      8 + (uint64_t)count * 8 > (uint64_t)st.st_size)
	      return 0; }
	for (int chunk = 22; chunk <= 33; chunk++) {
		snprintf(p, sizeof p,
		         "%s/repatch/00-update/tpk/Chunk%02d.bin",
		         fs_root, chunk);
		if (stat(p, &st) || !S_ISREG(st.st_mode) ||
		    st.st_size <= 0)
			continue;
		snprintf(p, sizeof p,
		         "%s/repatch/00-update/tpk/Chunk%02d.tpk",
		         fs_root, chunk);
		if (!stat(p, &st) && S_ISREG(st.st_mode) &&
		    st.st_size > 0)
			return 1;
	}
	return 0;
}

/* DLC tahap A toggle mentah: default OFF = v188 persis. Env
 * menang atas setting; kill switch .off menang atas
 * keduanya. Ini saja TIDAK cukup untuk menyentuh guest:
 * repatch_dlc_stagea_enabled di bawah juga mewajibkan data
 * update terpasang. */
static inline int repatch_dlc_toggle_raw(const char *fs_root) {
	const char *e = getenv("RECOMP_DLC_PATCH_COSTUME");
	int on = e ? strcmp(e, "0") != 0
	           : settings_int("dlc_patch_costume", 0) != 0;
	if (!on) return 0;
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/dlc-patch-costume.off", fs_root);
	if (!stat(p, &st)) return 0;   /* kill switch */
	snprintf(p, sizeof p, "%s/repatch/00-update.off", fs_root);
	if (!stat(p, &st)) return 0;   /* update layer off = tidak ada data patch */
	return 1;
}

static inline int repatch_dlc_stagea_enabled(const char *fs_root) {
	return repatch_dlc_toggle_raw(fs_root) &&
	       repatch_update_data_installed(fs_root);
}

/* v194 tahap C: toggle yang sama untuk pack hooks (weak, pola
 * repatch_dlc_evd_alias di apputil.c). OFF = hook tidak menyentuh
 * flag guest sama sekali. */
__attribute__((weak)) int repatch_dlc_toggle_enabled(const char *fs_root) {
	return repatch_dlc_stagea_enabled(fs_root);
}
/* Registrasi filename gabungan sukses (weak-shared antar TU).
 * Flag unlock stagec WAJIB menunggu ini: toggle ON saja
 * dengan patch absen/rusak membuka kostum yang descriptor
 * chunk-nya tidak ada -> equip crash. Urutan guest terbukti
 * registrasi (awal boot) jauh sebelum fn_8107de10 stagec.
 * Reset di chunk reset + awal finalize, terbit hanya sesudah
 * filename gabungan berhasil ditulis. */
__attribute__((weak)) int repatch_dlc_merged_ok_shared;
__attribute__((weak)) int repatch_dlc_registration_ok(
		const char *fs_root) {
	return repatch_dlc_stagea_enabled(fs_root) &&
	       __atomic_load_n(&repatch_dlc_merged_ok_shared,
	                       __ATOMIC_ACQUIRE);
}

/* v197 akar crash pilih kostum DLC (log HP v196 14:36):
 * eboot base v1.00 hanya punya tabel path Chunk00-21
 * (fn_8105424c: id>45 -> NULL; .tpk chunk c = id 24+c) dan
 * tabel present chunk-bin hardcoded Chunk00-05 saja
 * (0x813ac69e, loop init fn_811a0f4a id 2..23). Tahap A
 * mengekspos chunk patch 22-33 apa adanya di filename
 * gabungan -> guest open(NULL) -> CAT tidak pernah load ->
 * descriptor null -> call-to-0 lr 0x810efaed. Fix: chunk
 * patch terdaftar di-remap ke slot guest bebas 6-21
 * (lewati 8: path .tpk guest typo "Chunk08tpk"; lewati 16:
 * placeholder slot ditahan) di filename gabungan,
 * repatch_apply melayani Chunk<guest>.bin/.tpk dari
 * 00-update/tpk/Chunk<patch>.*, dan hook pack menyetel
 * byte present slot guest itu sebelum loop init membaca
 * tabelnya. Index/flag patch dipertahankan; kandidat
 * overlay/Break Off tetap chunk patch (host path hasil
 * serve memang Chunk<patch>.tpk). Peta guest->patch+1
 * (0=kosong) weak-shared antar TU io/fios + hook. */
__attribute__((weak)) int repatch_dlc_guest_map_shared[22];
__attribute__((weak)) int repatch_dlc_guest_chunk_patch(
		const char *fs_root, int guest_chunk) {
	if (guest_chunk < 6 || guest_chunk > 21) return -1;
	if (!repatch_dlc_stagea_enabled(fs_root)) return -1;
	const int v = __atomic_load_n(
		&repatch_dlc_guest_map_shared[guest_chunk],
		__ATOMIC_ACQUIRE);
	return v > 0 ? v - 1 : -1;
}

/* Ayame pl28 (2026-12-21): 1 hanya bila registrasi atomik 20/20
 * + sintesis anim397 + kandidat overlay + filename gabungan
 * sukses. Dibaca roster Free Battle (fb_session_char_ok +
 * panel fb_char_ok). Reset di chunk reset/build + awal finalize
 * (OFF/gagal = 0, roster tanpa 28 persis base). */
__attribute__((weak)) int repatch_dlc_ayame_ready_shared;
__attribute__((weak)) int repatch_dlc_ryofu_ready_shared;
/* Sonsaku pl30 / Ayane pl29 / Rin pl26 (2026-12-21): pola siap
 * sama, atomik per karakter (18/18, 18/18, 20/20 terkunci _00).
 * Ayane diberi akhiran 29 di semua nama supaya tidak tertukar
 * Ayame pl28. Reset bersama flag lama di bawah. */
__attribute__((weak)) int repatch_dlc_sonsaku_ready_shared;
__attribute__((weak)) int repatch_dlc_ayane29_ready_shared;
__attribute__((weak)) int repatch_dlc_rin_ready_shared;
/* Daidoji pl25 / Kan'u pl32 / Naraku pl33 / True Kagura pl34
 * (2026-12-21): pola siap sama; Naraku/Kagura 24/24 logis
 * (Naraku 18 entri + gate6, Kagura 16 entri + gate8
 * termasuk Uniform28 normal; koreksi 2026-12-22). */
__attribute__((weak)) int repatch_dlc_daidoji_ready_shared;
__attribute__((weak)) int repatch_dlc_kanu_ready_shared;
__attribute__((weak)) int repatch_dlc_naraku_ready_shared;
__attribute__((weak)) int repatch_dlc_kagura_ready_shared;
static inline void repatch_dlc_ayame_reset_ready(void) {
	__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ayane29_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_rin_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 0,
	                 __ATOMIC_RELEASE);
}
/* CE0002 (2026-12-21): id guest sp002/sp003 hasil append
 * filename gabungan (+1; 0 = belum/gagal terdaftar). Id patch
 * 7782/7783 TIDAK dipakai hook. Hanya dipublikasikan sesudah
 * filename gabungan berhasil ditulis + 4/4 file CE0002 valid. */
__attribute__((weak)) int repatch_dlc_ce0002_ids_shared[2];
static inline void repatch_dlc_ce0002_reset_ids(void) {
	__atomic_store_n(&repatch_dlc_ce0002_ids_shared[0], 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ce0002_ids_shared[1], 0,
	                 __ATOMIC_RELEASE);
}
__attribute__((weak)) int repatch_dlc_ce0002_placement_id(
		const char *fs_root, int global_mission) {
	if (global_mission != 250 && global_mission != 251) return -1;
	if (!repatch_dlc_stagea_enabled(fs_root)) return -1;
	const int v = __atomic_load_n(
		&repatch_dlc_ce0002_ids_shared[global_mission - 250],
		__ATOMIC_ACQUIRE);
	return v > 0 ? v - 1 : -1;
}

/* DLC tahap B EVD alias sempit (v191): dressing meng-enumerasi
 * kostum DLC hanya bila id EVD kategorinya "installed" (v167:
 * alias semua 19 grup x64 + registrasi semua = dressing crash;
 * v170 cosinfo patch tanpa EVD = kostum DLC tidak tampil).
 * Alias ini HANYA grup tahap A: EVDCFR/EVDCUW (FreeCos/Swim-Bura,
 * lisensi CD; CFR juga SAKURA = FreeCos94-98), EVDXHR
 * (hr85-94, lisensi CH), EVDABO/EVDAEX (canbadge aksesori
 * badan/ekstra, lisensi CA); grup lain
 * (CST/CNJ/XCH/FLD/FLG/AHE/AFA/AAR/ALE/RHE/RFA/RBO/RAR/RLE)
 * tetap not installed persis v190. Indeks 0-63 semua (pemetaan
 * EVD->item tidak diketahui dari eboot base: fn_8107de10
 * hanya 4 entri lisensi; dibatasi grup+lisensi+toggle).
 * Lisensi kategori harus bentuk persis CA/CD/CH + digit
 * (2026-12-21): CDA/CDNW/CHEX/CCD tidak lagi ikut meng-arm
 * grup induknya, subset lisensi tidak membuka kategori
 * yang lisensinya tidak ada.
 * Gate: toggle dlc_patch_costume ON (kill switch .off termasuk)
 * + folder lisensi kategori itu ada di addcont0 (tidak .off-).
 * OFF = 0 persis v190. Dipanggil apputil.c DrmOpen (weak). */
__attribute__((weak)) int repatch_dlc_evd_alias(const char *fs_root,
                                                const char *id) {
	if (!fs_root || !id || strlen(id) != 16 ||
	    strncasecmp(id, "EVD", 3)) return 0;
	/* lic: 0=CA 1=CD 2=CH 3=SAKURA (CFR saja, alternatif CD) */
	static const struct { const char *grp; int lic, alt; } groups[] = {
		{"CFR", 1, 3}, {"CUW", 1, -1}, {"XHR", 2, -1},
		{"ABO", 0, -1}, {"AEX", 0, -1},
	};
	static const char *lic_names[] = {"CA", "CD", "CH", "SAKURA"};
	int lic = -1, alt = -1;
	for (size_t i = 0; i < sizeof groups / sizeof *groups; i++)
		if (!strncasecmp(id + 3, groups[i].grp, 3)) {
			lic = groups[i].lic; alt = groups[i].alt;
		}
	if (lic < 0) return 0;
	for (int i = 6; i < 12; i++) if (id[i] != '0') return 0;
	for (int i = 12; i < 16; i++) if (id[i] < '0' || id[i] > '9') return 0;
	const int idx = (id[12] - '0') * 1000 + (id[13] - '0') * 100 +
	                (id[14] - '0') * 10 + (id[15] - '0');
	if (idx >= 64) return 0;
	if (!repatch_dlc_stagea_enabled(fs_root)) return 0;
	/* lisensi kategori: scan addcont0, cache 5 dtk per fs root */
	static char cached_fs[1024];
	static int cached_lic[4];   /* CA, CD, CH, SAKURA */
	static double cached_at;
	const double now = (double)time(0);
	if (strcmp(cached_fs, fs_root) || now - cached_at >= 5) {
		cached_lic[0] = cached_lic[1] = cached_lic[2] = cached_lic[3] = 0;
		char d[1200];
		snprintf(d, sizeof d, "%s/addcont0", fs_root);
		DIR *dir = opendir(d);
		if (dir) {
			struct dirent *de;
			while ((de = readdir(dir))) {
				if (de->d_name[0] == '.') continue;
				char p[1400]; struct stat st;
				if (snprintf(p, sizeof p, "%s/%s", d, de->d_name) >=
				    (int)sizeof p) continue;
				if (stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
				/* bentuk persis: 2 huruf kategori + digit
				 * (CDA/CDNW/CHEX/CCD bukan kategori induk) */
				if (de->d_name[2] >= '0' && de->d_name[2] <= '9') {
					if (!strncasecmp(de->d_name, "CA", 2)) cached_lic[0]++;
					else if (!strncasecmp(de->d_name, "CD", 2)) cached_lic[1]++;
					else if (!strncasecmp(de->d_name, "CH", 2)) cached_lic[2]++;
				} else if (!strncasecmp(de->d_name, "SAKURA", 6))
					cached_lic[3]++;
			}
			closedir(dir);
		}
		snprintf(cached_fs, sizeof cached_fs, "%s", fs_root);
		cached_at = now;
	}
	int have = cached_lic[lic];
	if (!have && alt >= 0) { lic = alt; have = cached_lic[lic]; }
	if (!have) return 0;
	static int said_grp[5];
	for (size_t i = 0; i < sizeof groups / sizeof *groups; i++)
		if (!strncasecmp(id + 3, groups[i].grp, 3) &&
		    !__atomic_exchange_n(&said_grp[i], 1, __ATOMIC_RELAXED))
			fprintf(stderr, "repatch dlc-stageb: EVD alias grup %s armed (toggle ON + lisensi %s x%d; grup tahap A saja, indeks 0-63)\n",
			        groups[i].grp, lic_names[lic], have);
	return 1;
}

/* a mod's name as a folder: 1..64 characters, no separator, not "." / "..", no ".off" ending (its switch's name) */
static inline int repatch_name_ok(const char *n) {
	const size_t l = strlen(n);
	if (!l || l > 64 || !strcmp(n, ".") || !strcmp(n, "..") || n[0] == '.') return 0;
	if (strpbrk(n, "/\\:")) return 0;
	return !(l >= 4 && !strcasecmp(n + l - 4, ".off"));
}

/* a path in app0 (relative, '/' separated) a mod may not replace: the game's program and its modules */
static inline int repatch_blocked(const char *rel) {
	while (*rel == '/') rel++;
	if (!strncasecmp(rel, "sce_module/", 11) || !strcasecmp(rel, "sce_module")) return 1;
	const char *base = strrchr(rel, '/'); base = base ? base + 1 : rel;
	if (!strncasecmp(base, "eboot.bin", 9)) return 1;   /* (eboot.bin, eboot.bin.elf) */
	const char *dot = strrchr(base, '.');
	return dot && (!strcasecmp(dot, ".self") || !strcasecmp(dot, ".suprx") || !strcasecmp(dot, ".elf") || !strcasecmp(dot, ".sprx"));
}

typedef struct { int n; char name[REPATCH_MAX][72]; int on[REPATCH_MAX]; } RepatchSet;   /* v122: on = state at scan; live state is the .off marker, checked per read */
static int repatch_cmp(const void *a, const void *b) {
	const char *x = (const char *)a, *y = (const char *)b;
	const int xu = !strcmp(x, "00-update"), yu = !strcmp(y, "00-update");
	if (xu != yu) return xu ? 1 : -1;   /* v117: update data layer last, user mods win over it */
	return strcmp(x, y);
}

/* v122: every installed mod in <fs_root>/repatch, on or off, by name (00-update last).
 * Off mods are mapped too so the in-game toggle can switch them on mid-run safely. */
static inline void repatch_scan(const char *fs_root, RepatchSet *s) {
	s->n = 0;
	const char *e = getenv("RECOMP_REPATCH");
	if (e && !strcmp(e, "0")) return;
	char d[1024]; snprintf(d, sizeof d, "%s/repatch", fs_root);
	DIR *dir = opendir(d);   /* no repatch dir yet: the Free Battle synthesis below may still apply */
	struct dirent *de;
	while (dir && (de = readdir(dir)) && s->n < REPATCH_MAX) {
		if (!repatch_name_ok(de->d_name)) continue;
		char p[1200]; struct stat st;   /* (a name is at most 64 characters: repatch_name_ok) */
		snprintf(p, sizeof p, "%.1024s/%.64s", d, de->d_name);
		if (stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
		snprintf(p, sizeof p, "%.1024s/%.64s.off", d, de->d_name);
		s->on[s->n] = stat(p, &st) != 0;
		snprintf(s->name[s->n++], sizeof s->name[0], "%.64s", de->d_name);
	}
	if (dir) closedir(dir);
	/* Free Battle in-game: synthesize 005-freebattle when its folder does not
	 * exist yet, so the dynamic slots (chunk build) are mapped from the start
	 * and the panel can create the overlay mid-run. Gated on the Chunk index
	 * existing (Senran-like data; other games unchanged) and RECOMP_FREEBATTLE.
	 * Serve stats the file per read, so a synthesized-but-absent overlay
	 * serves original/fallback exactly as no mod would. */
	{
		const char *fb = getenv("RECOMP_FREEBATTLE");
		int have_fb = 0;
		for (int i = 0; i < s->n; i++) if (!strcmp(s->name[i], "005-freebattle")) have_fb = 1;
		if (!have_fb && !(fb && !strcmp(fb, "0")) && s->n < REPATCH_MAX) {
			char p[1200]; struct stat st;
			snprintf(p, sizeof p, "%s/app0/Fnames/filename.bin", fs_root);
			int indexed = !stat(p, &st) && S_ISREG(st.st_mode);
			if (!indexed) {
				snprintf(p, sizeof p, "%s/repatch/00-update/Fnames/filename.bin", fs_root);
				indexed = !stat(p, &st) && S_ISREG(st.st_mode);
			}
			if (indexed) {
				snprintf(p, sizeof p, "%s/repatch/005-freebattle.off", fs_root);
				s->on[s->n] = stat(p, &st) != 0;
				snprintf(s->name[s->n++], sizeof s->name[0], "005-freebattle");
			}
		}
	}
	for (int i = 1; i < s->n; i++) {   /* insertion sort: name and its on flag move together */
		char tn[72]; memcpy(tn, s->name[i], sizeof tn); const int ton = s->on[i]; int j = i - 1;
		while (j >= 0 && repatch_cmp(s->name[j], tn) > 0) { memcpy(s->name[j + 1], s->name[j], sizeof tn); s->on[j + 1] = s->on[j]; j--; }
		memcpy(s->name[j + 1], tn, sizeof tn); s->on[j + 1] = ton;
	}
	/* Update parsial/setengah impor (folder ada, filename+
	 * pasangan Chunk22-33 tidak lengkap/sah) tidak dibaca
	 * sama sekali: layer mati persis tanpa update, bukan
	 * hanya jalur DLC. Melengkapi folder mengubah fingerprint
	 * -> rescan di luar sesi Free Battle menghidupkannya lagi;
	 * .off pengguna tetap menang di atasnya. */
	for (int i = 0; i < s->n; i++)
		if (s->on[i] && !strcmp(s->name[i], "00-update") &&
		    !repatch_update_data_installed(fs_root)) {
			s->on[i] = 0;
			fprintf(stderr, "repatch: 00-update belum lengkap (tanpa filename sah + pasangan Chunk22-33) -> layer update tidak dibaca, persis tanpa update\n");
		}
}

/* the mods, scanned once per run (repatch_reload: again, for tests) */
static RepatchSet repatch_set; static int repatch_have; static pthread_mutex_t repatch_lock = PTHREAD_MUTEX_INITIALIZER;
static void repatch_chunk_reset(void);   /* v118, below: the per-entry Chunk overlay's cache */
static inline void repatch_reload(void) { repatch_chunk_reset(); pthread_mutex_lock(&repatch_lock); repatch_have = 0; pthread_mutex_unlock(&repatch_lock); }
static int repatch_mod_last[REPATCH_MAX];   /* v122: last live on/off seen per mod index (-1 = unseen), for flip logs */
/* Identifikasi mod di log scan: versi mod.json + hash isi
 * (fnv1a64 atas path relatif terurut + ukuran + isi, cap isi
 * 32 MiB/mod). Tanpa ini log tidak bisa membuktikan zip mana
 * yang terpasang (sweater v0.7 byte-identik v0.5, Miyabi versi
 * berapa). 00-update (GB) dan 005-freebattle (dinamis) dilewati
 * eksplisit, bukan di-hash sebagian diam-diam. */
static uint64_t repatch_fnv1a64(const void *data, size_t len, uint64_t h) {
	const uint8_t *p = data;
	for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 1099511628211ULL; }
	return h;
}
typedef struct { char **rel; int n, cap; long long bytes; } RepatchScanList;
static void repatch_scan_walk(const char *fs_root, const char *mod,
                              const char *rel, int depth, RepatchScanList *l) {
	if (depth > 12 || l->n >= 8192) return;
	char d[1200];
	const int wn = rel[0] ? snprintf(d, sizeof d, "%s/repatch/%s/%s", fs_root, mod, rel)
	                      : snprintf(d, sizeof d, "%s/repatch/%s", fs_root, mod);
	if (wn < 0 || (size_t)wn >= sizeof d) return;
	DIR *dir = opendir(d); if (!dir) return;
	struct dirent *de;
	while ((de = readdir(dir))) {
		if (de->d_name[0] == '.') continue;
		char child[512];
		const int cn = rel[0] ? snprintf(child, sizeof child, "%s/%s", rel, de->d_name)
		                      : snprintf(child, sizeof child, "%s", de->d_name);
		if (cn < 0 || (size_t)cn >= sizeof child) continue;
		char p[1200]; struct stat st;
		if (snprintf(p, sizeof p, "%s/repatch/%s/%s", fs_root, mod, child) >= (int)sizeof p) continue;
		if (lstat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) { repatch_scan_walk(fs_root, mod, child, depth + 1, l); continue; }
		if (!S_ISREG(st.st_mode)) continue;
		if (l->n == l->cap) {
			const int cap = l->cap ? l->cap * 2 : 64;
			char **r = realloc(l->rel, (size_t)cap * sizeof *r);
			if (!r) break;
			l->rel = r; l->cap = cap;
		}
		l->rel[l->n] = strdup(child);
		if (!l->rel[l->n]) continue;
		l->n++; l->bytes += (long long)st.st_size;
	}
	closedir(dir);
}
static int repatch_scan_cmp(const void *a, const void *b) {
	return strcmp(*(char *const *)a, *(char *const *)b);
}
static void repatch_mod_scan_log(const char *fs_root, const char *name, int on) {
	if (!strcmp(name, "00-update") || !strcmp(name, "005-freebattle")) {
		fprintf(stderr, "repatch mod-scan: \"%s\" %s version=- hash=skipped-%s files=- bytes=- hashed=- truncated=-\n",
		        name, on ? "on" : "off",
		        !strcmp(name, "00-update") ? "update-layer" : "dynamic");
		return;
	}
	char version[64] = "-";
	{
		char p[1200]; snprintf(p, sizeof p, "%s/repatch/%s/mod.json", fs_root, name);
		FILE *f = fopen(p, "rb");
		if (f) {
			static char buf[65536];
			const size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
			const char *q = strstr(buf, "\"version\"");
			if (q && (q = strchr(q + 9, ':')) && (q = strchr(q, '"'))) {
				q++;
				size_t k = 0;
				while (q[k] && q[k] != '"' && k + 1 < sizeof version) { version[k] = q[k]; k++; }
				version[k] = 0;
				if (!k) snprintf(version, sizeof version, "-");
			}
		}
	}
	RepatchScanList l = {0};
	repatch_scan_walk(fs_root, name, "", 0, &l);
	if (l.n > 1) qsort(l.rel, (size_t)l.n, sizeof *l.rel, repatch_scan_cmp);
	uint64_t h = 1469598103934665603ULL;
	long long hashed = 0; int truncated = 0;
	const long long cap = 32ll << 20;
	for (int i = 0; i < l.n; i++) {
		char p[1200]; struct stat st;
		snprintf(p, sizeof p, "%s/repatch/%s/%s", fs_root, name, l.rel[i]);
		if (stat(p, &st)) continue;
		h = repatch_fnv1a64(l.rel[i], strlen(l.rel[i]) + 1, h);
		const uint64_t sz = (uint64_t)st.st_size;
		h = repatch_fnv1a64(&sz, sizeof sz, h);
		FILE *f = fopen(p, "rb"); if (!f) continue;
		uint8_t buf[65536]; size_t got;
		while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
			if (hashed + (long long)got > cap) {
				const size_t take = (size_t)(cap - hashed);
				if (take) { h = repatch_fnv1a64(buf, take, h); hashed += (long long)take; }
				truncated = 1; break;
			}
			h = repatch_fnv1a64(buf, got, h); hashed += (long long)got;
		}
		fclose(f);
		if (truncated) break;
	}
	fprintf(stderr, "repatch mod-scan: \"%s\" %s version=%s hash=fnv1a64:%016llx files=%d bytes=%lld hashed=%lld truncated=%d\n",
	        name, on ? "on" : "off", version, (unsigned long long)h,
	        l.n, l.bytes, hashed, truncated);
	for (int i = 0; i < l.n; i++) free(l.rel[i]);
	free(l.rel);
}
static inline const RepatchSet *repatch_mods(const char *fs_root) {
	pthread_mutex_lock(&repatch_lock);
	if (!repatch_have) {
		repatch_scan(fs_root, &repatch_set); repatch_have = 1;
		for (int i = 0; i < REPATCH_MAX; i++) repatch_mod_last[i] = -1;
		for (int i = 0; i < repatch_set.n; i++) {
			fprintf(stderr, "repatch: mod %d/%d \"%s\" %s (priority order, its files over app0:%s; v122 live toggle via .off)\n", i + 1, repatch_set.n, repatch_set.name[i], repatch_set.on[i] ? "on" : "off", !strcmp(repatch_set.name[i], "00-update") ? ", update data layer, user mods win over it" : "");
			repatch_mod_scan_log(fs_root, repatch_set.name[i], repatch_set.on[i]);
		}
	}
	pthread_mutex_unlock(&repatch_lock);
	return &repatch_set;
}
/* v142 live reload (Nelliel 2026-12-19: harus close game dulu baru
 * keganti modnya; mod daleman sudah di-off tapi masih nempel): the mod
 * set + Chunk entry map were scanned ONCE per process. .off toggles
 * were honoured per read, but a priority renumber (folder renames), a
 * mod imported mid-run, or a toggle whose entry the guest had cached
 * only took effect after closing the game -- and the stale folder
 * names in the map silently stopped matching. Now the repatch folder
 * itself is fingerprinted (mtime+size, checked throttled 500 ms on
 * overlay reads): any create/delete/rename inside it (toggle .off,
 * priority renumber, import, delete) rescans the mod set and rebuilds
 * the Chunk entry map in the same session, no restart. Serve-decision
 * logs reset with the rebuild, so the log proves the new serve in the
 * same session. Priority order is unchanged (name order, 00-update
 * last): sweater > transform v0.5 > packs > Miyabi stays as ranked.
 * Entries the guest itself cached in RAM still change only when the
 * game re-reads them (next mission load), which the serve log shows. */
static int64_t repatch_dir_mtime_s, repatch_dir_mtime_ns, repatch_dir_size;
static uint64_t repatch_dir_name_hash;
static int repatch_dir_fp_have;
/* DLC tahap A state (dibangun di chunk build, dibaca repatch_apply) */
enum { REPATCH_DLC_NONE = 0, REPATCH_DLC_FREECOS, REPATCH_DLC_SWIMBURA,
       REPATCH_DLC_CANBADGE, REPATCH_DLC_HR, REPATCH_DLC_AYAME,
       REPATCH_DLC_CE0002, REPATCH_DLC_RYOFU, REPATCH_DLC_SONSAKU,
       REPATCH_DLC_AYANE, REPATCH_DLC_RIN, REPATCH_DLC_DAIDOJI,
       REPATCH_DLC_KANU, REPATCH_DLC_NARAKU, REPATCH_DLC_KAGURA,
       REPATCH_DLC_NCAT };
typedef struct {
	char *name; int chunk, index, cat, keep, replace;
	/* nama entri base yang nilainya diganti bila beda dari
	 * nama patch (alias slot filename id sama; literal statis,
	 * tidak di-free), 0 = nama sama */
	const char *replace_name;
	uint64_t size, src_off; uint32_t flag;
} RepatchDlcEntry;
static RepatchDlcEntry *repatch_dlc_entries;
static int repatch_dlc_n, repatch_dlc_built_on, repatch_dlc_merged_ok;
static int repatch_dlc_chunk_registered[256];
static char repatch_dlc_merged_path[1200];
static int repatch_chunk_have;   /* fwd: definisi di bawah bersama entry map */
static _Thread_local int repatch_in_overlay;   /* reload must not run under the overlay lock */
static void repatch_check_dir_changed(const char *fs_root) {
	if (repatch_in_overlay) return;
	static int64_t last_check_ms;
	struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	const int64_t now_ms = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
	int64_t prev = __atomic_load_n(&last_check_ms, __ATOMIC_RELAXED);
	if (now_ms - prev < 500) return;
	if (!__atomic_compare_exchange_n(&last_check_ms, &prev, now_ms, 0,
	                                 __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
	/* DLC tahap A toggle berubah sesudah build: rebuild entry map
	 * + registrasi pada read berikutnya (filename yang sudah
	 * di-cache guest tetap sampai dibaca ulang/restart). Tengah
	 * sesi Free Battle ditunda seperti perubahan mod lain. */
	if (__atomic_load_n(&repatch_chunk_have, __ATOMIC_ACQUIRE) &&
	    repatch_dlc_stagea_enabled(fs_root) != repatch_dlc_built_on &&
	    !fb_session_active()) {
		fprintf(stderr, "repatch dlc-stagea: toggle berubah %d->%d -> rescan + rebuild (berlaku baca filename berikutnya/restart)\n",
		        repatch_dlc_built_on, repatch_dlc_stagea_enabled(fs_root));
		repatch_reload();
		return;
	}
	char d[1024]; snprintf(d, sizeof d, "%s/repatch", fs_root);
	struct stat st;
	if (stat(d, &st) || !S_ISDIR(st.st_mode)) return;
	/* v175: folder repatch/ teratas TIDAK masuk fingerprint:
	 * buat/hapus 005-freebattle[.off] mengubah mtime-nya dan
	 * akan tetap memicu rescan tengah scene11. Hanya entri
	 * non-Free-Battle + hash nama (rename prioritas terdeteksi). */
	int64_t ms = 0, mn = 0, sz = 0; uint64_t name_hash = 1469598103934665603ULL;
	/* v145 (Nelliel: harus close dulu baru keganti; log importer144
	 * nol baris mod folder changed walau Terapkan 8x): menulis file di
	 * DALAM folder mod (005-freebattle/arcade.bin+placement saat
	 * Terapkan, impor mod) tidak mengubah mtime folder repatch teratas,
	 * jadi fingerprint lama tidak pernah terpicu. Fingerprint kini
	 * menjumlah mtime+size tiap entri teratas (folder mod + .off). */
	{
		DIR *dir = opendir(d);
		if (dir) {
			struct dirent *e;
			while ((e = readdir(dir)) != NULL) {
				if (e->d_name[0] == '.') continue;
				/* v175: tulisan Free Battle sendiri (005 + stale
				 * *-freebattle + .off-nya) bukan perubahan mod
				 * pengguna. Slot dinamis sudah terpetakan sejak
				 * start, isi dibaca segar per serve, .off dicek
				 * per read. Menghitungnya membuat fingerprint
				 * berubah saat panel/Mulai menulis, lalu rescan
				 * + rebuild entry map baru terdeteksi di tengah
				 * load scene11 (log v174 gen1/gen2) -- persis
				 * jalur force-close saat Free Battle diubah
				 * in-game, sedangkan mod lain aman. Mod lain
				 * tetap memicu live reload seperti v145. */
				{
					const size_t nl = strlen(e->d_name);
					if (!strcmp(e->d_name, "005-freebattle") ||
					    !strcmp(e->d_name, "005-freebattle.off") ||
					    (nl >= 11 && !strcmp(e->d_name + nl - 11, "-freebattle")) ||
					    (nl >= 15 && !strcmp(e->d_name + nl - 15, "-freebattle.off")))
						continue;
				}
				char p[1200]; struct stat es;
				snprintf(p, sizeof p, "%s/%s", d, e->d_name);
				if (stat(p, &es)) continue;
				ms += (int64_t)es.st_mtim.tv_sec;
				mn += (int64_t)es.st_mtim.tv_nsec;
				sz += (int64_t)es.st_size;
				for (const unsigned char *q = (const unsigned char *)e->d_name; *q; q++) {
					name_hash ^= *q; name_hash *= 1099511628211ULL;
				}
			}
			closedir(dir);
		}
	}
	if (!repatch_dir_fp_have) {
		repatch_dir_mtime_s = ms; repatch_dir_mtime_ns = mn;
		repatch_dir_size = sz; repatch_dir_name_hash = name_hash;
		repatch_dir_fp_have = 1; return;
	}
	if (ms == repatch_dir_mtime_s && mn == repatch_dir_mtime_ns && sz == repatch_dir_size && name_hash == repatch_dir_name_hash)
		return;
	if (!repatch_have) {   /* first scan has not happened yet: it will see the new state */
		repatch_dir_mtime_s = ms; repatch_dir_mtime_ns = mn; repatch_dir_size = sz;
		repatch_dir_name_hash = name_hash;
		return;
	}
	if (fb_session_active()) {
		/* v175: toggle/import mod eksternal tengah battle tidak
		 * rebuild entry map tengah load scene11. Fingerprint
		 * tersimpan sengaja tidak diperbarui, jadi rebuild jalan
		 * pada read pertama sesudah sesi berakhir. */
		static int pending_gen;
		const int gen = fb_session_generation();
		if (pending_gen != gen) {
			pending_gen = gen;
			fprintf(stderr, "repatch: mod folder changed during Free Battle generation=%d -> rebuild ditunda sampai sesi berakhir (v175)\n", gen);
		}
		return;
	}
	repatch_dir_mtime_s = ms; repatch_dir_mtime_ns = mn; repatch_dir_size = sz;
	repatch_dir_name_hash = name_hash;
	fprintf(stderr, "repatch: mod folder changed (toggle/priority/import) -> rescan + rebuild Chunk entry map in same session, no restart (v145 live reload, subfolder fingerprint)\n");
	repatch_reload();
}
/* v122: a mod's LIVE state -- its <name>.off marker right now (the launcher and the in-game
 * Game > MODS toggle both write/remove exactly that file). Checked per open/entry read, so a
 * toggle applies at the next mission load; flips are logged once as activation proof. */
static inline int repatch_mod_enabled(const char *fs_root, int mod, const char *name) {
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/%s.off", fs_root, name);
	const int on = stat(p, &st) != 0;
	if (mod >= 0 && mod < REPATCH_MAX) {
		int was = __atomic_exchange_n(&repatch_mod_last[mod], on, __ATOMIC_RELAXED);
		if (was >= 0 && was != on)
			fprintf(stderr, "repatch: mod \"%s\" now %s (live toggle observed; applies to entries/files read from now on)\n", name, on ? "ON" : "OFF");
	}
	return on;
}

/* v138: a mod declaring "state_patch" in mod.json is an old Frantic clothes mod
 * built for the deleted built-in runtime; it is ignored entirely (see header).
 * Cheap substring check on the manifest only, called when that mod actually has
 * the file being resolved. A plain overlay mod never declares it. */
static inline int repatch_mod_is_state_patch(const char *fs_root, const char *name) {
	char p[1200]; snprintf(p, sizeof p, "%s/repatch/%s/mod.json", fs_root, name);
	FILE *f = fopen(p, "rb"); if (!f) return 0;
	static char buf[65536]; const size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f);
	buf[n] = 0;
	return strstr(buf, "\"state_patch\"") != 0;
}
/* buf: a host path io.c / fios.c made of a guest path. In <fs_root>/app0/<rel> and a mod on has <rel> as a file:
 * buf becomes the mod's file. fold: the case-insensitive name match (io.c's host_path_fold; 0 for none). Returns 1
 * when redirected, 0 when not, -1 when a mod's file was refused (buf unchanged: the game's own file). */
/* v168 patch-as-overlay: indeks patch tidak pernah whole-file (DLC tahap A: pengecualian sempit di repatch_apply) */
static int repatch_is_index_rel(const char *rel) {
	if (!strcasecmp(rel, "Fnames/filename.bin")) return 1;
	if (strncasecmp(rel, "tpk/Chunk", 9)) return 0;
	const char *r = rel + 9;
	if (r[0] < '0' || r[0] > '9' || r[1] < '0' || r[1] > '9') return 0;
	return !strcasecmp(r + 2, ".bin") || !strcasecmp(r + 2, ".tpk");
}
/* v168: semua sound/ files lapisan update dikecualikan, base koheren */
static int repatch_is_sound_rel(const char *rel) {
	return !strncasecmp(rel, "sound/", 6) && rel[6] != 0;
}
/* Voice Ayame/Ryofu/Sonsaku/Ayane/Kan'u/Naraku/Kagura (log HP
 * vc206 2026-12-21) + Daidoji/Rin (laporan HP vc211: suara
 * dialog sebagian hilang): ACB patch pl28/pl31/pl30/pl29/pl32/
 * pl33/pl34/pl25/pl26 sudah terdaftar sempit lewat allowlist
 * chunk (pasangan aslinya), tetapi AWB streaming loose-nya
 * (sound/pl28.awb, pl31.awb, pl30.awb, pl29.awb, pl32.awb,
 * pl33.awb, pl34.awb, pl25.awb, pl26.awb) ada di 00-update HP
 * dan ditolak sound-base. Untuk tujuh pertama base tidak punya
 * file itu sama sekali -> open not-found, cue streaming senyap.
 * Daidoji/Rin lebih halus: base PUNYA pl25.awb/pl26.awb
 * (86 file/1138224B dan 86/1086661B) sehingga open sukses,
 * tetapi ACB patch-nya memprediksi AWB 96/1936464B dan
 * 89/1736368B (ukuran persis file patch lokal terenkripsi):
 * id streaming 86-95 (Daidoji) dan 86-88 (Rin) tidak ada di
 * AWB base dan isi id 0-85 era lama, jadi sebagian cue dialog
 * streaming senyap/salah sedangkan cue embedded HCA bunyi.
 * Pengecualian PERSIS sembilan nama ini saja, hanya bila toggle
 * DLC ON + registrasi karakter itu siap (flag ready, ACB patch
 * memang ter-serve) + isi file berheader AFS2 (lapisan terenkripsi/
 * rusak tetap ditolak). Ini melengkapi pasangan ACB/AWB patch yang
 * sama, bukan mencampur set sound: ACF tetap base, sound lain
 * tetap sound-base, vstr TIDAK ikut (pl28 vstr base ACB+AWB utuh;
 * pl31/pl30/pl29 vstr ACB patch belum terdaftar, AWB-nya saja
 * tidak koheren). Vstr Daidoji/Rin tetap pasangan base utuh:
 * ACB vstr base Chunk00 memprediksi persis AWB base-nya
 * (pl25 174/2717203B, pl26 172/2995236B) dan cue sys pl25
 * base=patch; ACB/AWB vstr patch TIDAK didaftarkan (satu
 * variabel, pola Ayame). OFF/belum siap pl25/pl26.awb jatuh
 * ke AWB base persis seperti sebelumnya.
 * OFF/belum siap = sound-base persis seperti sebelumnya. AWB bukan
 * entri filename.bin (loose saja), jadi jalur kandidat per-entry
 * tidak disentuh. Mod pengguna di atas 00-update tetap menang.
 * Validasi struktur AFS2 (bukan magic saja): header stream ACB
 * patch lokal (StreamAwbAfs2Header, byte-identik header AWB loose
 * pada pasangan base pl00/pl27) memprediksi pl28.awb 89 file/
 * 1868752B, pl31.awb 49/1008112B, pl30.awb 49/929296B,
 * pl29.awb 49/845712B, pl32.awb 49/875568B, pl33.awb
 * 113/1683292B, pl34.awb 96/1612344B, pl25.awb 96/1936464B,
 * dan pl26.awb 89/1736368B; gate menerima AFS2
 * ver1/off4/id2, count>0, align pangkat-2, TOC id+offset utuh di
 * dalam file, offset monoton dan offset terakhir <= ukuran file
 * (lapisan terenkripsi/terpotong/salah nama gagal tertutup ke
 * senyap seperti sebelumnya). Count/ukuran dilog supaya pasangan
 * ACB/AWB HP bisa dicocokkan dengan prediksi lokal di log. */
static int repatch_dlc_voice_awb_ok(const char *rel, const char *path,
                                    long long file_size,
                                    unsigned *files_out) {
	int ready;
	if (!strcasecmp(rel, "sound/pl28.awb"))
		ready = __atomic_load_n(&repatch_dlc_ayame_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl31.awb"))
		ready = __atomic_load_n(&repatch_dlc_ryofu_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl30.awb"))
		ready = __atomic_load_n(&repatch_dlc_sonsaku_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl29.awb"))
		ready = __atomic_load_n(&repatch_dlc_ayane29_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl32.awb"))
		ready = __atomic_load_n(&repatch_dlc_kanu_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl33.awb"))
		ready = __atomic_load_n(&repatch_dlc_naraku_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl34.awb"))
		ready = __atomic_load_n(&repatch_dlc_kagura_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl25.awb"))
		ready = __atomic_load_n(&repatch_dlc_daidoji_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else if (!strcasecmp(rel, "sound/pl26.awb"))
		ready = __atomic_load_n(&repatch_dlc_rin_ready_shared,
		                        __ATOMIC_ACQUIRE);
	else
		return 0;
	if (!ready || file_size < 16) return 0;
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	unsigned char hdr[16];
	int ok = fread(hdr, 1, sizeof hdr, f) == sizeof hdr &&
	         !memcmp(hdr, "AFS2", 4) && hdr[4] == 1 &&
	         hdr[5] == 4 && hdr[6] == 2;
	const unsigned count = ok ? (unsigned)hdr[8] |
		((unsigned)hdr[9] << 8) | ((unsigned)hdr[10] << 16) |
		((unsigned)hdr[11] << 24) : 0;
	const unsigned align = ok ? (unsigned)hdr[12] |
		((unsigned)hdr[13] << 8) | ((unsigned)hdr[14] << 16) |
		((unsigned)hdr[15] << 24) : 0;
	/* TOC: count id u16 + (count+1) offset u32 sesudah header 16B */
	const long long toc_end = 16 + (long long)count * 6 + 4;
	ok = ok && count > 0 && count <= 100000 &&
	     align >= 4 && align <= 65536 && !(align & (align - 1)) &&
	     toc_end <= file_size;
	unsigned prev = 0;
	for (unsigned i = 0; ok && i <= count; i++) {
		unsigned char b[4];
		ok = fseek(f, 16 + (long)count * 2 + (long)i * 4,
		           SEEK_SET) == 0 &&
		     fread(b, 1, 4, f) == 4;
		if (!ok) break;
		const unsigned off = (unsigned)b[0] |
			((unsigned)b[1] << 8) | ((unsigned)b[2] << 16) |
			((unsigned)b[3] << 24);
		ok = off >= prev && (long long)off <= file_size &&
		     (i == 0 ? (long long)off >= toc_end : 1);
		prev = off;
	}
	fclose(f);
	if (ok && files_out) *files_out = count;
	return ok;
}
/* v169 (log HP 2026-12-20 09:07 patch ON crash + Settings Inggris,
 * 09:11 patch OFF rute sama aman): eboot yang jalan base v1.00, jadi
 * set data patch v1.21 yang format/koherensinya milik eboot patch
 * tidak boleh menimpa base. Binary/Action anim.bin patch berheader
 * 452 action sedangkan parser base meng-hardcode 397 -> tabel script
 * terbaca bergeser -> call to 0 lr811a7439 sebelum musuh spawn.
 * Ui/ + Binary/Text/ + AdvText/tutorial + font + movie subtitle
 * adalah set patch Bahasa Indonesia di base; overlay patch
 * mengembalikannya ke Inggris dan menggeser layout Settings.
 * arcade.bin base-only supaya tabel misi Free Battle tidak campur
 * era (overlay 005-freebattle pengguna tetap menang). Hanya
 * 00-update yang dikecualikan; mod pengguna tetap menang semua.
 *
 * v170 (log HP 2026-12-20 09:30 v169 patch ON Free Battle Katsuragi
 * vs Ikaruga bg23 stuck loading ~52 dtk, cast-init/level 0; v168
 * patch OFF rute sama aman): pengecualian v169 belum cukup. Serve
 * patch terakhir sebelum stall adalah tabel Binary/Param cosinfo
 * (kostum 145->173) + accoffset (aksesori 200->300) sesudah
 * effect/com_tu, lalu Ui/act_pl34_tex dari mod pengguna, tanpa
 * model/cast pemain. Tabel patch lain yang ikut ter-serve di load
 * battle: Binary/Mission/special (misi 18->14, data membesar),
 * Binary/effect/alwayseffect, Placement/perfpoint (19->20 titik)
 * + Placement/bg/bg001_01 (1792->2304). Di data lokal base vs
 * patch: SEMUA Binary/ dan Placement/ adalah tabel/script/param
 * yang ditafsir eboot (count/ID/offset/spawn: Param, Mission,
 * Adv, physics, Touch, shader, shop, Room) dengan count era patch
 * (wave_table 3->45 leaf, ItemTable 4->5, Obj/param membesar,
 * Placement/net sampai 5x), sedangkan Model/Motion/effect adalah
 * aset CAT (model/kostum/motion/effect) yang tetap overlay di slot
 * base. Jadi seluruh Binary/ + Placement/ dari 00-update
 * dikecualikan (table-base), termasuk pasangan script-nya
 * Motion/Room + Motion/Adv (Dress_MotSpt/Adv_MotSpt base menunjuk
 * indeks motion era base; Motion/Player battle tetap overlay).
 * Aset patch + mod pengguna (termasuk 005-freebattle
 * Binary/Mission/arcade + Placement arena) tetap menang. */
static const char *repatch_update_excluded_kind(const char *rel) {
	while (*rel == '/') rel++;
	if (repatch_is_sound_rel(rel)) return "sound-base";
	if (!strncasecmp(rel, "Binary/Action/", 14) && rel[14]) return "action-base";
	if (!strncasecmp(rel, "Ui/", 3) && rel[3]) return "id-ui-base";
	if (!strncasecmp(rel, "Binary/Text/", 12) && rel[12]) return "id-ui-base";
	if (!strcasecmp(rel, "Binary/Adv/AdvText.cat")) return "id-ui-base";
	if (!strncasecmp(rel, "Binary/tutorial/", 16) && rel[16]) return "id-ui-base";
	if (!strncasecmp(rel, "system/font/", 12) && rel[12]) return "id-ui-base";
	if (!strcasecmp(rel, "Movie/Prologue_01.usm") ||
	    !strcasecmp(rel, "Movie/Prologue_02.usm") ||
	    !strcasecmp(rel, "Movie/Ending.usm")) return "id-ui-base";
	if (!strcasecmp(rel, "Binary/Mission/arcade.bin")) return "arcade-base";
	if (!strncasecmp(rel, "Binary/", 7) && rel[7]) return "table-base";
	if (!strncasecmp(rel, "Placement/", 10) && rel[10]) return "table-base";
	if (!strncasecmp(rel, "Motion/Room/", 12) && rel[12]) return "table-base";
	if (!strncasecmp(rel, "Motion/Adv/", 11) && rel[11]) return "table-base";
	/* v171 asset-base: patch Model/Obj (28 entri berubah, hampir
	 * semua leaf/model bertambah: obj00 50->54 +obj99, obj24
	 * 18->22 +obj112), Model/Field (bg18 18->20 leaf) dan
	 * effect/ (vs 4->7 leaf, com_tu isi berubah, adv 14->15)
	 * adalah aset era patch; part/model tambahannya dibuat
	 * eboot base v1.00 dari descriptor/tabel base yang tidak
	 * mengenalnya (v170 musuh Ikaruga+Miyabi+patch ON stuck/
	 * crash part-create sebelum model/motion, patch OFF aman).
	 * Aset stage/obj/effect patch ditahan base; playable/
	 * kostum/aksesori/Motion Player patch tetap overlay dan
	 * mod pengguna tetap menang. */
	/* v194 botak: Model/Playable (pl/hr face/body/hair) +
	 * Model/Acc patch era v1.21 di atas slot base v1.00 membuat
	 * dressing botak (hr01 patch ter-serve, rambut hilang walau
	 * mod Miyabi ON; patch OFF aman). Keduanya asset-base:
	 * base utuh, mod pengguna tetap menang. Pengecualian sempit
	 * HANYA di repatch_patch_candidates: entri tahap A
	 * hr85-94/canbadge patch-only saat toggle DLC ON tetap
	 * dikumpulkan untuk registrasi (bukan kandidat overlay atas
	 * slot base). Loose/whole-file 00-update Playable/Acc tetap
	 * ditolak di sini. */
	if (!strncasecmp(rel, "Model/Playable/", 15) && rel[15]) return "asset-base";
	if (!strncasecmp(rel, "Model/Acc/", 10) && rel[10]) return "asset-base";
	if (!strncasecmp(rel, "Model/Obj/", 10) && rel[10]) return "asset-base";
	if (!strncasecmp(rel, "Model/Field/", 12) && rel[12]) return "asset-base";
	if (!strncasecmp(rel, "effect/", 7) && rel[7]) return "asset-base";
	return 0;
}
static int repatch_fb_snapshot_matches(const char *fs_root);
/* fulllog source label: 00-update patch entries (src_off in a patch Chunk) are DLC,
 * loose 00-update files the update layer; anything else its mod's name. */
static inline const char *repatch_fl_source(const char *mod_name, int dlc, char *buf, size_t n) {
	if (!mod_name) return "original";
	if (!strcmp(mod_name, "00-update")) return dlc ? "dlc:00-update" : "update:00-update";
	snprintf(buf, n, "mod:%s", mod_name);
	return buf;
}
static inline int repatch_apply(char *buf, size_t n, const char *fs_root, repatch_fold_fn fold) {
	const size_t rl = strlen(fs_root);
	if (strncmp(buf, fs_root, rl) || strncmp(buf + rl, "/app0/", 6)) return 0;
	const char *rel = buf + rl + 6; while (*rel == '/') rel++;
	if (!*rel) return 0;
	repatch_check_dir_changed(fs_root);   /* v142 live reload */
	/* DLC tahap A ON: filename/Chunk patch yang diminta guest
	 * memicu build+registrasi dulu (guest membaca filename
	 * sebelum Chunk mana pun). OFF: tidak ada build dini,
	 * persis v188. Di dalam build/serve (in_overlay) jangan
	 * rekursi: indeks base yang dibaca. */
	const int dlc_on = !repatch_in_overlay &&
	                   repatch_dlc_stagea_enabled(fs_root);
	if (dlc_on && repatch_is_index_rel(rel))
		repatch_chunk_ensure(fs_root, fold);
	const RepatchSet *s = repatch_mods(fs_root);
	if (!s->n) return 0;
	const int blocked = repatch_blocked(rel);
	int update_ok = -1;   /* lazy: stat hanya bila 00-update dicapai */
	for (int i = 0; i < s->n; i++) {
		/* Serve whole-file membaca .off live, jadi gate
		 * update-lengkap dicek di sini juga (scan saja
		 * tidak cukup): parsial tidak diserve loose/remap. */
		if (!strcmp(s->name[i], "00-update")) {
			if (update_ok < 0)
				update_ok =
				    repatch_update_data_installed(fs_root);
			if (!update_ok) continue;
		}
		char p[1200]; struct stat st;
		const int w = snprintf(p, sizeof p, "%s/repatch/%s/%s", fs_root, s->name[i], rel);
		if (w < 0 || (size_t)w >= sizeof p) continue;
		if (fold) fold(p, strlen(fs_root) + 9 + strlen(s->name[i]));
		/* v197: guest meminta Chunk<slot-guest>.bin/.tpk hasil
		 * remap tahap A; file sumbernya Chunk<patch>.* di
		 * 00-update (nama sama tidak ada di sana, jadi cek
		 * sebelum stat nama-sama di bawah). Mod pengguna di
		 * atas 00-update sudah menang lebih dulu di loop ini. */
		if (dlc_on && repatch_dlc_merged_ok &&
		    !strcmp(s->name[i], "00-update") &&
		    !strncasecmp(rel, "tpk/Chunk", 9) &&
		    rel[9] >= '0' && rel[9] <= '9' &&
		    rel[10] >= '0' && rel[10] <= '9' &&
		    (!strcasecmp(rel + 11, ".bin") ||
		     !strcasecmp(rel + 11, ".tpk"))) {
			const int guest = (rel[9] - '0') * 10 + (rel[10] - '0');
			const int patch = guest < 22
				? __atomic_load_n(
					&repatch_dlc_guest_map_shared[guest],
					__ATOMIC_ACQUIRE) - 1
				: -1;
			if (patch >= 0) {
				char q[1200];
				const int qw = snprintf(q, sizeof q,
					"%s/repatch/00-update/tpk/Chunk%02d%s",
					fs_root, patch, rel + 11);
				if (qw > 0 && (size_t)qw < sizeof q &&
				    (size_t)qw < n &&
				    !stat(q, &st) && S_ISREG(st.st_mode) &&
				    repatch_mod_enabled(fs_root, i, s->name[i])) {
					static int said_dlc_remap;
					if (__atomic_fetch_add(&said_dlc_remap, 1,
							__ATOMIC_RELAXED) < 32)
						fprintf(stderr, "repatch dlc-remap: %s whole-file dari 00-update/tpk/Chunk%02d%s (slot guest %d <- chunk patch %d, tabel path base <=21)\n",
						        rel, patch, rel + 11, guest, patch);
					{ char extra[1400], qq[1000];
						  snprintf(extra, sizeof extra, "host=\"%s\" guest_chunk=%d patch_chunk=%d size=%lld",
						           fulllog_hostq(q, qq, sizeof qq), guest, patch, (long long)st.st_size);
						  fulllog_serve("whole-file-resolve", rel, "dlc:00-update", (uint64_t)st.st_size, 0, extra); }
						memcpy(buf, q, (size_t)qw + 1);
					return 1;
				}
			}
		}
		if (fold) fold(p, strlen(fs_root) + 9 + strlen(s->name[i]));
		if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
		if (repatch_mod_is_state_patch(fs_root, s->name[i])) {   /* v138: old state_patch mod ignored */
			static int said138; if (__atomic_fetch_add(&said138, 1, __ATOMIC_RELAXED) < 16)
				fprintf(stderr, "repatch v138: state_patch mod \"%s\" ignored (no built-in transform/Frantic patch in APK; use a plain overlay mod), other bytes served\n", s->name[i]);
			{ char src[128]; fulllog_serve("whole-file-skip", rel, repatch_fl_source(s->name[i], 0, src, sizeof src),
			                               (uint64_t)st.st_size, 0, "why=state_patch-ignored"); }
			continue;
		}
		if (!repatch_mod_enabled(fs_root, i, s->name[i])) continue;   /* v122: live off = skipped, next mod wins */
		if (!strcmp(s->name[i], "005-freebattle") && !repatch_fb_snapshot_matches(fs_root)) continue; /* v175 snapshot Mulai saja; manual/mismatch original */
		if (!strcmp(s->name[i], "00-update") && repatch_is_index_rel(rel)) {
			/* DLC tahap A ON + registrasi berhasil: filename
			 * gabungan (base + allowlist saja) menggantikan
			 * filename base; Chunk patch hanya untuk chunk
			 * berentri terdaftar. Mod pengguna di atas sudah
			 * menang lebih dulu di loop ini. Kill switch /
			 * toggle OFF membuat dlc_on=0: base persis v188. */
			if (dlc_on && repatch_dlc_merged_ok) {
				if (!strcasecmp(rel, "Fnames/filename.bin") &&
				    strlen(repatch_dlc_merged_path) < n) {
					{ char extra[1400], qq[1000];
						  snprintf(extra, sizeof extra, "host=\"%s\" why=dlc-merged-filename",
						           fulllog_hostq(repatch_dlc_merged_path, qq, sizeof qq));
						  fulllog_serve("whole-file-resolve", rel, "dlc:00-update", 0, 0, extra); }
						memcpy(buf, repatch_dlc_merged_path,
					       strlen(repatch_dlc_merged_path) + 1);
					static int said_dlc_fn;
					if (__atomic_fetch_add(&said_dlc_fn, 1, __ATOMIC_RELAXED) < 4)
						fprintf(stderr, "repatch dlc-stagea: filename.bin gabungan diserve (%s; base + allowlist FreeCos/Swim/Bura/canbadge/hr85-94/Ayame/Ryofu/Sonsaku/Ayane/Rin/CE0002 saja)\n",
						        repatch_dlc_merged_path);
					return 1;
				}
				const char *cr = rel + 9;   /* tpk/ChunkNN.(bin|tpk) */
				if (!strncasecmp(rel, "tpk/Chunk", 9) &&
				    cr[0] >= '0' && cr[0] <= '9' &&
				    cr[1] >= '0' && cr[1] <= '9') {
					const int chunk = (cr[0] - '0') * 10 + (cr[1] - '0');
					if (repatch_dlc_chunk_registered[chunk] &&
					    (size_t)w < n) {
						static int said_dlc_chunk;
						if (__atomic_fetch_add(&said_dlc_chunk, 1, __ATOMIC_RELAXED) < 16)
							fprintf(stderr, "repatch dlc-stagea: %s whole-file dari 00-update (chunk terdaftar tahap A saja)\n", rel);
						{ char extra[1400], qq[1000];
						  snprintf(extra, sizeof extra, "host=\"%s\" why=dlc-registered-chunk size=%lld",
						           fulllog_hostq(p, qq, sizeof qq), (long long)st.st_size);
						  fulllog_serve("whole-file-resolve", rel, "dlc:00-update", (uint64_t)st.st_size, 0, extra); }
						memcpy(buf, p, (size_t)w + 1);
						return 1;
					}
				}
			}
			static int said_idx; if (__atomic_fetch_add(&said_idx, 1, __ATOMIC_RELAXED) < 16)
				fprintf(stderr, "repatch patch-as-overlay: 00-update %s not served whole-file (base filename.bin/Chunk stay effective, patch entries overlay base slots)\n", rel);
			continue;
		}
		if (!strcmp(s->name[i], "00-update")) {
			const char *kind = repatch_update_excluded_kind(rel);
			if (kind) {
				/* voice pl28/pl31/pl30/pl29: AWB loose pasangan ACB
				 * patch terdaftar, gate toggle+ready+AFS2
				 * di repatch_dlc_voice_awb_ok */
				unsigned voice_files = 0;
				if (!strcmp(kind, "sound-base") && dlc_on &&
				    (size_t)w < n &&
				    repatch_dlc_voice_awb_ok(rel, p,
				            (long long)st.st_size,
				            &voice_files)) {
					static int said_voice;
					if (__atomic_fetch_add(&said_voice, 1,
					                       __ATOMIC_RELAXED) < 8)
						fprintf(stderr, "repatch dlc-voice: 00-update %s diserve loose (pasangan ACB patch terdaftar, toggle DLC ON + karakter siap + AFS2 valid %u file %lldB, prediksi lokal pl28 89/1868752 pl31 49/1008112 pl30 49/929296 pl29 49/845712 pl32 49/875568 pl33 113/1683292 pl34 96/1612344 pl25 96/1936464 pl26 89/1736368; ACF/vstr/sound lain tetap base)\n", rel, voice_files, (long long)st.st_size);
					{ char extra[1400], qq[1000];
					  snprintf(extra, sizeof extra, "host=\"%s\" why=dlc-voice-loose voice_files=%u",
					           fulllog_hostq(p, qq, sizeof qq), voice_files);
					  fulllog_serve("whole-file-resolve", rel, "dlc:00-update", (uint64_t)st.st_size, 0, extra); }
					memcpy(buf, p, (size_t)w + 1);
					return 1;
				}
				static int said_excl; if (__atomic_fetch_add(&said_excl, 1, __ATOMIC_RELAXED) < 24)
					fprintf(stderr, "repatch %s: 00-update %s not served whole-file (base v1.00 coherent set excluded from patch overlay, v170)\n", kind, rel);
				continue;
			}
		}
		if (blocked) {
			static int said; if (__atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < 16) fprintf(stderr, "repatch: mod \"%s\" has %s: refused -- a mod can't change the game's program (eboot.bin, sce_module/, .self/.suprx/.elf); the game's own is used\n", s->name[i], rel);
			{ char src[128]; fulllog_serve("whole-file-skip", rel, repatch_fl_source(s->name[i], 0, src, sizeof src),
			                               (uint64_t)st.st_size, 0, "why=blocked-program-file"); }
			return -1;
		}
		if ((size_t)w >= n) return 0;
		/* pemenang whole-file yang benar-benar ter-serve (sudah
		 * lolos state_patch + live ON di atas): gate Yoruichi */
		repatch_yoruichi_gate_note(s->name[i], rel, 1,
		                           (uint64_t)st.st_size);
		{ char extra[1400], qq[1000], src[128];
		  snprintf(extra, sizeof extra, "host=\"%s\" size=%lld", fulllog_hostq(p, qq, sizeof qq), (long long)st.st_size);
		  fulllog_serve("whole-file-resolve", rel, repatch_fl_source(s->name[i], 0, src, sizeof src),
		                (uint64_t)st.st_size, 0, extra); }
		memcpy(buf, p, (size_t)w + 1);
		return 1;
	}
	return 0;
}

/* ---- v118: per-entry Chunk overlay (see the header comment) ----
 * filename.bin: 8-byte header (u32 count at +4), then count entries of
 * (u32 name offset, u32 value = chunk index<<16 | chunk<<8 | flag); names are
 * NUL-terminated internal paths elsewhere in the file. ChunkXX.bin: 16-byte
 * header (u64 count at +8), then count entries of (u64 size, u64 offset)
 * into ChunkXX.tpk. All little-endian. The effective index files are the
 * ones the whole-file overlay above resolves; since v168 that excludes
 * 00-update's own filename.bin / ChunkXX.bin / ChunkXX.tpk (patch-as-
 * overlay), so the base index is what is parsed here. */
#define REPATCH_CHUNK_MAX_INDEX 100000   /* filename.bin / ChunkXX.bin entries */
#define REPATCH_CHUNK_MAX_FILES 10000    /* files walked per mod (ModStore's cap) */
#define REPATCH_CHUNK_MAX_PATH 512       /* internal path length */
#define REPATCH_CHUNK_LOG_MAX 64         /* per-entry log lines at init */

typedef struct {
	int chunk, mod, index;          /* mod: index into the priority-ordered RepatchSet; index: ChunkXX.bin entry */
	uint64_t off, size, max_end;    /* off/size: where the mod bytes live in the (virtual) .tpk; max_end: overlap scan */
	uint64_t orig_off, orig_size;   /* the original entry range (v119: size may differ, off is virtual-append) */
	char *path;                     /* the mod file to read the replacement bytes from */
	char *internal;                 /* its internal path, for the log */
	uint64_t file_size;             /* v122: this candidate's own file size (size = the slot's) */
	uint64_t src_off;               /* v168: byte offset inside path (patch ChunkXX.tpk entry), 0 loose */
	int fd;                         /* cached open of path, -1 until first use (atomic) */
	int warned, hit_logged;
	int ctx_original;               /* v120: serve original bytes in the dressing-room context */
	int ctx_logged, ctx_warned;
	int body_class;                 /* v122: ruled mod only: 1 = Normal (Uniform/FreeCos), 2 = Transform (Ninja) */
	int dynamic;                    /* Free Battle: file may appear/change mid-run; stat + fresh open per serve */
	uint64_t dyn_ino, dyn_last_ino; /* dynamic: ino seen at selection / at last serve (change log) */
	int64_t dyn_mtime_s, dyn_last_mtime_s;
	long dyn_mtime_ns, dyn_last_mtime_ns;
	int last_decision;              /* v122 atomic: -1 unseen, 0 original, else mod index + 1 served */
	int delta_synth;                /* v182: synthetic runtime_patch slot candidate (never a file winner) */
	int shirt_eligible, break_eligible; /* v182: this slot may take the kaos / Break Off transform */
	int last_delta;                 /* v182: last delta decision code logged for this slot */
	uint64_t serve_hash;            /* log: fnv1a64 isi kandidat ini (cache, cap 16 MiB) */
	uint64_t serve_hash_size; int64_t serve_hash_mtime_s; long serve_hash_mtime_ns;
	int serve_hash_ok;
	int slot_skip_logged;           /* v194: log file>slot sekali per entry */
	int dressing_logged_enter;      /* log: ENTER# terakhir dressing-part entri ini */
	int dressing_logged_decision;   /* log: keputusan terakhir yang terlog di dressing */
} RepatchChunkEntry;
/* v120 context watchlist: entry ranges (chunk, off, size) whose read enters/leaves dressing_room */
typedef struct { int chunk, enter; uint64_t off, size; char *name; } RepatchCtxWatch;
static RepatchCtxWatch *repatch_ctx_watch; static int repatch_ctx_watch_n;
static int repatch_ctx_dressing;                 /* atomic state: 1 = dressing_room */
static int repatch_ctx_seq, repatch_ctx_enter_n, repatch_ctx_exit_n;
static int repatch_ctx_orig_served, repatch_ctx_mod_served;
static int repatch_ctx_orig_fd[256];             /* cached effective .tpk fd per chunk, -1 = none */
static RepatchChunkEntry *repatch_chunk_entries;
static int repatch_chunk_n;   /* repatch_chunk_have di atas: published with release, read with acquire */
static int repatch_net_lobby_chunk = -1;   /* Free Battle: Ui/net_lobby.cat range (wireless lobby watch) */
static uint64_t repatch_net_lobby_off, repatch_net_lobby_size;
static pthread_mutex_t repatch_chunk_lock = PTHREAD_MUTEX_INITIALIZER;
/* v182 delta runtime_patch state (set at chunk build, read under the chunk
 * lock at serve; -1 = no valid declaration of that kind installed) */
static int repatch_rt_shirt_mod = -1, repatch_rt_break_mod = -1;
static uint8_t *repatch_rt_donor[2]; static size_t repatch_rt_donor_len[2];   /* FreeCos31_03 H/L CAT from the user's own game data */
static uint8_t *repatch_rt_payload; static size_t repatch_rt_payload_len;     /* repainted shirt textures from the mod zip */
/* one-slot transform cache: sequential partial reads of one CAT reuse it */
static struct {
	int chunk, index, sel_mod, serve_original, shirt, brk, shirt_mod, break_mod;
	uint64_t sel_size, sel_src_off, dyn_ino; int64_t dyn_mtime_s; long dyn_mtime_ns;
	uint8_t *data; size_t len; int shirt_failed, break_failed;
} repatch_rt_cache = {-1, -1, -1, 0, 0, 0, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0};

static void repatch_chunk_reset(void) {
	pthread_mutex_lock(&repatch_chunk_lock);
	for (int i = 0; i < repatch_chunk_n; i++) {
		free(repatch_chunk_entries[i].path); free(repatch_chunk_entries[i].internal);
		if (repatch_chunk_entries[i].fd >= 0) close(repatch_chunk_entries[i].fd);
	}
	free(repatch_chunk_entries); repatch_chunk_entries = 0; repatch_chunk_n = 0;
	for (int i = 0; i < repatch_dlc_n; i++) free(repatch_dlc_entries[i].name);
	free(repatch_dlc_entries); repatch_dlc_entries = 0; repatch_dlc_n = 0;
	repatch_dlc_built_on = 0; repatch_dlc_merged_ok = 0;
	__atomic_store_n(&repatch_dlc_merged_ok_shared, 0,
	                 __ATOMIC_RELEASE);
	memset(repatch_dlc_chunk_registered, 0, sizeof repatch_dlc_chunk_registered);
	for (int g = 0; g < 22; g++)
		__atomic_store_n(&repatch_dlc_guest_map_shared[g], 0,
		                 __ATOMIC_RELEASE);
	repatch_dlc_ayame_reset_ready();
	repatch_dlc_ce0002_reset_ids();
	repatch_net_lobby_chunk = -1; repatch_net_lobby_off = repatch_net_lobby_size = 0;
	repatch_rt_shirt_mod = repatch_rt_break_mod = -1;   /* v182 delta state rebuilt with the map */
	free(repatch_rt_donor[0]); free(repatch_rt_donor[1]); free(repatch_rt_payload);
	repatch_rt_donor[0] = repatch_rt_donor[1] = repatch_rt_payload = 0;
	repatch_rt_donor_len[0] = repatch_rt_donor_len[1] = repatch_rt_payload_len = 0;
	free(repatch_rt_cache.data); repatch_rt_cache.data = 0; repatch_rt_cache.len = 0;
	repatch_rt_cache.chunk = repatch_rt_cache.index = -1;
	for (int i = 0; i < repatch_ctx_watch_n; i++) free(repatch_ctx_watch[i].name);
	free(repatch_ctx_watch); repatch_ctx_watch = 0; repatch_ctx_watch_n = 0;
	for (int i = 0; i < 256; i++) { if (repatch_ctx_orig_fd[i] > 0) close(repatch_ctx_orig_fd[i]); repatch_ctx_orig_fd[i] = -1; }
	__atomic_store_n(&repatch_ctx_dressing, 0, __ATOMIC_RELEASE);
	repatch_ctx_seq = repatch_ctx_enter_n = repatch_ctx_exit_n = 0;
	repatch_ctx_orig_served = repatch_ctx_mod_served = 0;
	__atomic_store_n(&repatch_chunk_have, 0, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&repatch_chunk_lock);
}
static uint32_t repatch_rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t repatch_rd64(const uint8_t *p) { return (uint64_t)repatch_rd32(p) | (uint64_t)repatch_rd32(p + 4) << 32; }
/* a whole small file (an index), or 0; cap keeps a crafted index from eating memory */
static uint8_t *repatch_read_file(const char *path, size_t cap, size_t *out_len) {
	struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > cap) return 0;
	const size_t len = (size_t)st.st_size;
	uint8_t *buf = malloc(len ? len : 1); if (!buf) return 0;
	const int fd = open(path, O_RDONLY); if (fd < 0) { free(buf); return 0; }
	size_t got = 0;
	while (got < len) { const ssize_t r = read(fd, buf + got, len - got); if (r <= 0) break; got += (size_t)r; }
	close(fd);
	if (got != len) { free(buf); return 0; }
	*out_len = len; return buf;
}
/* an internal path a mod file may claim: relative, no ".." / "." component, no backslash or drive */
static int repatch_internal_ok(const char *p) {
	const size_t l = strlen(p);
	if (!l || l >= REPATCH_CHUNK_MAX_PATH || p[0] == '/' || strpbrk(p, "\\:")) return 0;
	for (const char *c = p;;) {
		const char *sl = strchr(c, '/'); const size_t cl = sl ? (size_t)(sl - c) : strlen(c);
		if (!cl || (cl == 1 && c[0] == '.') || (cl == 2 && c[0] == '.' && c[1] == '.')) return 0;
		if (!sl) return 1;
		c = sl + 1;
	}
}
typedef struct { char *name; int chunk, index; } RepatchNameEntry;
static int repatch_name_cmp(const void *a, const void *b) {
	const RepatchNameEntry *x = a, *y = b; const int c = strcasecmp(x->name, y->name);
	return c ? c : strcmp(x->name, y->name);
}
/* the filename.bin entries, sorted by internal path (case-insensitive), or 0 */
static RepatchNameEntry *repatch_chunk_names(const char *fs_root, repatch_fold_fn fold, int *out_n) {
	*out_n = 0;
	char p[1200]; snprintf(p, sizeof p, "%s/app0/Fnames/filename.bin", fs_root);
	repatch_apply(p, sizeof p, fs_root, fold);   /* the effective index, as the game reads it */
	size_t len; uint8_t *d = repatch_read_file(p, 16u << 20, &len);
	if (!d) { fprintf(stderr, "repatch chunk: no readable Fnames/filename.bin (%s): per-entry overlay off\n", p); return 0; }
	const uint32_t count = len >= 8 ? repatch_rd32(d + 4) : 0;
	if (len < 8 || count > REPATCH_CHUNK_MAX_INDEX || 8 + (uint64_t)count * 8 > len) {
		fprintf(stderr, "repatch chunk: filename.bin malformed (count %u, %zu bytes): per-entry overlay off\n", count, len);
		free(d); return 0;
	}
	RepatchNameEntry *e = calloc(count ? count : 1, sizeof *e); if (!e) { free(d); return 0; }
	int n = 0, bad = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t noff = repatch_rd32(d + 8 + (size_t)i * 8), val = repatch_rd32(d + 12 + (size_t)i * 8);
		if (noff >= len || !memchr(d + noff, 0, len - noff)) { bad++; continue; }
		const char *name = (const char *)d + noff;
		if (!repatch_internal_ok(name) || repatch_blocked(name)) { bad++; continue; }
		e[n].name = strdup(name); if (!e[n].name) { bad++; continue; }
		e[n].chunk = (int)(val >> 8) & 0xff; e[n].index = (int)(val >> 16); n++;
	}
	free(d);
	qsort(e, (size_t)n, sizeof *e, repatch_name_cmp);
	if (bad) fprintf(stderr, "repatch chunk: filename.bin: %d entr%s skipped (bad name/offset)\n", bad, bad == 1 ? "y" : "ies");
	*out_n = n; return e;
}
typedef struct { uint64_t size, off; } RepatchBinEntry;
/* one ChunkXX.bin table (cached per chunk by the caller), or 0 when there is none / it is malformed.
 * *tpk_size: the effective ChunkXX.tpk's size, or UINT64_MAX when it can't be stat'ed. */
static RepatchBinEntry *repatch_chunk_bin(const char *fs_root, repatch_fold_fn fold, int chunk, int *out_n, uint64_t *tpk_size) {
	*out_n = 0; *tpk_size = UINT64_MAX;
	char p[1200]; snprintf(p, sizeof p, "%s/app0/tpk/Chunk%02d.bin", fs_root, chunk);
	/* v194: chunk patch terdaftar tahap A (bin base absen) dibaca
	 * langsung dari 00-update supaya kandidat sintetik Break Off
	 * kostum DLC patch-only punya slot; repatch_apply di dalam
	 * build (in_overlay) tidak me-resolve merged/patch chunk.
	 * Bin base ada = base menang, patch tidak men-shadow. */
	int dlc_patch_chunk = 0;
	if (chunk >= 0 && chunk < 256 && repatch_dlc_built_on &&
	    repatch_dlc_chunk_registered[chunk]) {
		struct stat bst;
		if (stat(p, &bst) || !S_ISREG(bst.st_mode)) dlc_patch_chunk = 1;
	}
	if (dlc_patch_chunk)
		snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.bin",
		         fs_root, chunk);
	else
		repatch_apply(p, sizeof p, fs_root, fold);
	size_t len; uint8_t *d = repatch_read_file(p, 16u << 20, &len);
	if (!d) return 0;
	const uint64_t count = len >= 16 ? repatch_rd64(d + 8) : 0;
	if (len < 16 || count > REPATCH_CHUNK_MAX_INDEX || 16 + count * 16 > len) {
		fprintf(stderr, "repatch chunk: tpk/Chunk%02d.bin malformed (count %llu, %zu bytes): its entries refused\n",
		        chunk, (unsigned long long)count, len);
		free(d); return 0;
	}
	RepatchBinEntry *e = calloc(count ? (size_t)count : 1, sizeof *e); if (!e) { free(d); return 0; }
	for (uint64_t i = 0; i < count; i++) { e[i].size = repatch_rd64(d + 16 + (size_t)i * 16); e[i].off = repatch_rd64(d + 24 + (size_t)i * 16); }
	free(d);
	if (dlc_patch_chunk)
		snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.tpk",
		         fs_root, chunk);
	else {
		snprintf(p, sizeof p, "%s/app0/tpk/Chunk%02d.tpk", fs_root, chunk);
		repatch_apply(p, sizeof p, fs_root, fold);
	}
	struct stat st; if (!stat(p, &st) && S_ISREG(st.st_mode) && st.st_size >= 0) *tpk_size = (uint64_t)st.st_size;
	*out_n = (int)count; return e;
}
/* a mod file claiming an internal path, before the size check */
typedef struct { int mod, chunk, index; uint64_t file_size, src_off; char *path, *internal; int dynamic; int patch_entry; int acc_fill; int delta_synth, shirt_eligible, break_eligible; } RepatchChunkCand;
static int repatch_cand_cmp(const void *a, const void *b) {
	const RepatchChunkCand *x = a, *y = b;
	if (x->chunk != y->chunk) return x->chunk < y->chunk ? -1 : 1;
	if (x->index != y->index) return x->index < y->index ? -1 : 1;
	if (x->mod != y->mod) return x->mod < y->mod ? -1 : 1;   /* priority order within one entry */
	return strcmp(x->path, y->path);
}
typedef struct {
	const char *fs_root; const char *mod_name; int mod;
	const RepatchNameEntry *names; int n_names;
	RepatchChunkCand *cand; int n_cand, cap_cand, walked, truncated;
} RepatchWalk;
/* Free Battle dynamic internal paths: the arcade table + every character's
 * Girl's Heart mission-1 arena placement (freebattle.h / FreeBattleStore.java) */
static int repatch_fb_internal_of(const char *p) {
	if (!strcasecmp(p, "Binary/Mission/arcade.bin")) return 1;
	if (strncasecmp(p, "Placement/pl", 12)) return 0;
	const char *r = p + 12;
	if (r[0] < '0' || r[0] > '9' || r[1] < '0' || r[1] > '9') return 0;
	const int id = (r[0] - '0') * 10 + (r[1] - '0');
	return id < 25 && !strcasecmp(r + 2, "/ac000.cat");
}
/* every filename.bin entry with this internal path (duplicates included), as candidates */
static void repatch_walk_file(RepatchWalk *w, const char *rel, uint64_t file_size) {
	if (!strcmp(w->mod_name, "00-update")) {
		const char *kind = repatch_update_excluded_kind(rel);
		if (kind || repatch_is_index_rel(rel)) {
			static int said_walk; if (__atomic_fetch_add(&said_walk, 1, __ATOMIC_RELAXED) < 24)
				fprintf(stderr, "repatch %s: 00-update %s not a per-entry candidate (%s)\n",
				        kind ? kind : "patch-as-overlay", rel,
				        kind ? "base v1.00 coherent set excluded from patch overlay, v170"
				             : "patch index/chunk never whole-file or per-entry");
			return;
		}
	}
	int lo = 0, hi = w->n_names;
	while (lo < hi) { const int mid = (lo + hi) / 2; if (strcasecmp(w->names[mid].name, rel) < 0) lo = mid + 1; else hi = mid; }
	for (int i = lo; i < w->n_names && !strcasecmp(w->names[i].name, rel); i++) {
		if (w->n_cand == w->cap_cand) {
			const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
			RepatchChunkCand *c = realloc(w->cand, (size_t)cap * sizeof *c); if (!c) return;
			w->cand = c; w->cap_cand = cap;
		}
		char p[1200]; const int wn = snprintf(p, sizeof p, "%s/repatch/%s/%s", w->fs_root, w->mod_name, rel);
		if (wn < 0 || (size_t)wn >= sizeof p) continue;
		RepatchChunkCand *c = &w->cand[w->n_cand];
		c->mod = w->mod; c->chunk = w->names[i].chunk; c->index = w->names[i].index; c->file_size = file_size; c->src_off = 0;
		c->dynamic = !strcmp(w->mod_name, "005-freebattle") && repatch_fb_internal_of(rel); c->patch_entry = 0; c->acc_fill = 0;
		c->delta_synth = c->shirt_eligible = c->break_eligible = 0;
		c->path = strdup(p); c->internal = strdup(w->names[i].name);
		if (!c->path || !c->internal) { free(c->path); free(c->internal); continue; }
		w->n_cand++;
	}
}
static void repatch_walk_dir(RepatchWalk *w, const char *rel, int depth) {
	if (depth > 16 || w->truncated) return;
	char d[1200];
	const int wn = rel[0] ? snprintf(d, sizeof d, "%s/repatch/%s/%s", w->fs_root, w->mod_name, rel)
	                      : snprintf(d, sizeof d, "%s/repatch/%s", w->fs_root, w->mod_name);
	if (wn < 0 || (size_t)wn >= sizeof d) return;
	DIR *dir = opendir(d); if (!dir) return;
	struct dirent *de;
	while ((de = readdir(dir))) {
		if (de->d_name[0] == '.') continue;   /* ".", "..", staging/hidden files are never internal paths */
		char child[REPATCH_CHUNK_MAX_PATH];
		const int cn = rel[0] ? snprintf(child, sizeof child, "%s/%s", rel, de->d_name)
		                      : snprintf(child, sizeof child, "%s", de->d_name);
		if (cn < 0 || (size_t)cn >= sizeof child) continue;
		char p[1200]; if (snprintf(p, sizeof p, "%s/repatch/%s/%s", w->fs_root, w->mod_name, child) >= (int)sizeof p) continue;
		struct stat st; if (lstat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) { repatch_walk_dir(w, child, depth + 1); continue; }
		if (!S_ISREG(st.st_mode)) {   /* a symlinked file counts, a symlinked folder is not walked (loops) */
			if (!S_ISLNK(st.st_mode) || stat(p, &st) || !S_ISREG(st.st_mode)) continue;
		}
		if (++w->walked > REPATCH_CHUNK_MAX_FILES) { w->truncated = 1; break; }
		repatch_walk_file(w, child, (uint64_t)st.st_size);
	}
	closedir(dir);
}

/* ---- v120: mod.json context_overlay rules (mirror of ModStore.java validation) ---- */
typedef struct { int mod; char *path; } RepatchCtxRule;
typedef struct { const char *s; size_t pos, len; int err; } RepatchJson;
static void repatch_json_ws(RepatchJson *j) {
	while (j->pos < j->len && (j->s[j->pos] == ' ' || j->s[j->pos] == '\t' || j->s[j->pos] == '\n' || j->s[j->pos] == '\r')) j->pos++;
}
static int repatch_json_peek(RepatchJson *j) { repatch_json_ws(j); return j->pos < j->len ? (uint8_t)j->s[j->pos] : -1; }
static int repatch_json_expect(RepatchJson *j, char c) {
	if (repatch_json_peek(j) != c) { j->err = 1; return 0; } j->pos++; return 1;
}
/* a JSON string, malloc'd (escapes decoded, \u as UTF-8), or 0 with j->err set */
static char *repatch_json_string(RepatchJson *j) {
	if (!repatch_json_expect(j, '"')) return 0;
	char *out = malloc(1024); if (!out) { j->err = 1; return 0; }
	size_t n = 0;
	while (j->pos < j->len) {
		uint8_t c = (uint8_t)j->s[j->pos++];
		if (c == '"') { out[n] = 0; return out; }
		if (c < 0x20) break;
		if (c == '\\') {
			if (j->pos >= j->len) break;
			char e = j->s[j->pos++];
			switch (e) {
			case '"': c = '"'; break; case '\\': c = '\\'; break; case '/': c = '/'; break;
			case 'b': c = '\b'; break; case 'f': c = '\f'; break; case 'n': c = '\n'; break;
			case 'r': c = '\r'; break; case 't': c = '\t'; break;
			case 'u': {
				if (j->pos + 4 > j->len) { free(out); j->err = 1; return 0; }
				unsigned v = 0;
				for (int i = 0; i < 4; i++) { char h = j->s[j->pos++]; v <<= 4;
					if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
					else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
					else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
					else { free(out); j->err = 1; return 0; } }
				char enc[3]; int en = 0;
				if (v < 0x80) enc[en++] = (char)v;
				else if (v < 0x800) { enc[en++] = (char)(0xc0 | v >> 6); enc[en++] = (char)(0x80 | (v & 0x3f)); }
				else { enc[en++] = (char)(0xe0 | v >> 12); enc[en++] = (char)(0x80 | ((v >> 6) & 0x3f)); enc[en++] = (char)(0x80 | (v & 0x3f)); }
				for (int i = 0; i < en; i++) { if (n >= 1000) { free(out); j->err = 1; return 0; } out[n++] = enc[i]; }
				continue; }
			default: free(out); j->err = 1; return 0;
			}
		}
		if (n >= 1000) break;
		out[n++] = (char)c;
	}
	free(out); j->err = 1; return 0;
}
static void repatch_json_skip(RepatchJson *j, int depth) {
	if (j->err || depth > 16) { j->err = 1; return; }
	int c = repatch_json_peek(j);
	if (c == '"') { free(repatch_json_string(j)); return; }
	if (c == '{' || c == '[') {
		const char close = c == '{' ? '}' : ']'; j->pos++;
		if (repatch_json_peek(j) == close) { j->pos++; return; }
		for (;;) {
			if (c == '{') { free(repatch_json_string(j)); if (j->err) return; if (!repatch_json_expect(j, ':')) return; }
			repatch_json_skip(j, depth + 1); if (j->err) return;
			int d = repatch_json_peek(j);
			if (d == ',') { j->pos++; continue; }
			if (d == close) { j->pos++; return; }
			j->err = 1; return;
		}
	}
	/* number / true / false / null: a bare token up to a delimiter */
	size_t start = j->pos;
	while (j->pos < j->len && !strchr(",}] \t\n\r", j->s[j->pos])) j->pos++;
	if (j->pos == start) j->err = 1;
}
/* rules from one mod's mod.json appended to *rules; returns rules added, 0 = none, -1 = malformed
 * (the mod's rules are ignored whole: import already refused it, this is the second layer).
 * Only "context_overlay" is read; any other key (incl. an old "state_patch", whose mod
 * is dropped by the caller before this is even parsed) is skipped. */
static int repatch_ctx_rules_of(const char *fs_root, const char *mod_name, int mod,
                                RepatchCtxRule **rules, int *n_rules, int *cap_rules) {
	char p[1200]; snprintf(p, sizeof p, "%s/repatch/%s/mod.json", fs_root, mod_name);
	size_t len; uint8_t *d = repatch_read_file(p, 64u << 10, &len);
	if (!d) return 0;   /* no manifest (or unreadable/oversized): no rules, as before v120 */
	RepatchJson j = {(const char *)d, 0, len, 0};
	RepatchCtxRule *mine = 0; int n_mine = 0, cap_mine = 0, seen_ctx = 0, bad = 0;
	if (!repatch_json_expect(&j, '{')) bad = 1;
	while (!bad && !j.err) {
		if (repatch_json_peek(&j) == '}') { j.pos++; break; }
		char *key = repatch_json_string(&j); if (!key) { bad = 1; break; }
		if (!repatch_json_expect(&j, ':')) { free(key); bad = 1; break; }
		if (strcmp(key, "context_overlay")) { free(key); repatch_json_skip(&j, 0); }
		else {
			free(key);
			if (seen_ctx) { bad = 1; break; } seen_ctx = 1;
			if (!repatch_json_expect(&j, '{')) { bad = 1; break; }
			while (!bad && !j.err) {
				if (repatch_json_peek(&j) == '}') { j.pos++; break; }
				char *ctx = repatch_json_string(&j); if (!ctx) { bad = 1; break; }
				if (!repatch_json_expect(&j, ':') || strcmp(ctx, "dressing_room")
				    || !repatch_json_expect(&j, '{')) { free(ctx); bad = 1; break; }
				free(ctx);
				while (!bad && !j.err) {
					if (repatch_json_peek(&j) == '}') { j.pos++; break; }
					char *path = repatch_json_string(&j); if (!path) { bad = 1; break; }
					char *action = 0;
					if (!repatch_json_expect(&j, ':') || !(action = repatch_json_string(&j))
					    || strcmp(action, "original") || !repatch_internal_ok(path) || repatch_blocked(path)
					    || n_mine >= 256) { free(path); free(action); bad = 1; break; }
					free(action);
					for (int i = 0; i < n_mine; i++) if (!strcasecmp(mine[i].path, path)) bad = 1;
					if (bad) { free(path); break; }
					if (n_mine == cap_mine) { int cap = cap_mine ? cap_mine * 2 : 16;
						RepatchCtxRule *r = realloc(mine, (size_t)cap * sizeof *r);
						if (!r) { free(path); bad = 1; break; } mine = r; cap_mine = cap; }
					mine[n_mine].mod = mod; mine[n_mine].path = path; n_mine++;
					int c = repatch_json_peek(&j);
					if (c == ',') { j.pos++; continue; }
					if (c == '}') { j.pos++; break; }
					bad = 1;
				}
				if (bad || j.err) break;
				int c = repatch_json_peek(&j);
				if (c == ',') { j.pos++; continue; }
				if (c == '}') { j.pos++; break; }
				bad = 1;
			}
		}
		if (bad || j.err) break;
		int c = repatch_json_peek(&j);
		if (c == ',') { j.pos++; continue; }
		if (c == '}') { j.pos++; break; }
		bad = 1;
	}
	free(d);
	if (bad || j.err) {
		for (int i = 0; i < n_mine; i++) free(mine[i].path);
		free(mine);
		fprintf(stderr, "repatch context: mod \"%s\" mod.json context_overlay malformed: its declarations ignored\n", mod_name);
		return -1;
	}
	for (int i = 0; i < n_mine; i++) {
		if (*n_rules == *cap_rules) { int cap = *cap_rules ? *cap_rules * 2 : 16;
			RepatchCtxRule *r = realloc(*rules, (size_t)cap * sizeof *r);
			if (!r) { free(mine[i].path); continue; } *rules = r; *cap_rules = cap; }
		(*rules)[(*n_rules)++] = mine[i];
	}
	free(mine);
	return n_mine;
}
static int repatch_ctx_watch_cmp(const void *a, const void *b) {
	const RepatchCtxWatch *x = a, *y = b;
	if (x->chunk != y->chunk) return x->chunk < y->chunk ? -1 : 1;
	if (x->off != y->off) return x->off < y->off ? -1 : 1;
	return y->enter - x->enter;
}
/* 1 = enter dressing_room, -1 = leave it, 0 = no signal
 * (names verified in filename.bin, DESIGN.md; v122 signal set) */
static int repatch_ctx_signal_of(const char *name) {
	static const char *enter[] = {"Ui/dress_room.cat", "Ui/dress_uispt.bin",
		"Motion/Room/Dress_Motion.cat", "Binary/Room/Dress_MotSpt.bin"};
	static const char *leave[] = {"Ui/beach_menu.cat", "Ui/mission_select.cat", "Ui/chr_select.cat",
		"Ui/shop_menu.cat", "Ui/data_room.cat", "Ui/net_lobby.cat", "Ui/title.cat"};
	for (size_t i = 0; i < sizeof enter / sizeof *enter; i++) if (!strcasecmp(name, enter[i])) return 1;
	if (!strncasecmp(name, "Placement/bg/dress_bg", 21)) return 1;
	for (size_t i = 0; i < sizeof leave / sizeof *leave; i++) if (!strcasecmp(name, leave[i])) return -1;
	if (!strncasecmp(name, "Model/Field/", 12)) return -1;
	return 0;
}
/* v122 body options, live from the settings table (settings.c; the in-game menu writes it and
 * saves). Declared at the top of this file. Env wins for host tests. */
static unsigned repatch_body_gen; static int repatch_body_valid, repatch_body_normal, repatch_body_transform, repatch_yoruichi_body;
static void repatch_body_values(int *normal_miyabi, int *transform_miyabi) {
	const unsigned g = settings_gen();
	if (!repatch_body_valid || g != repatch_body_gen) {
		repatch_body_gen = g; repatch_body_valid = 1;
		repatch_body_normal = settings_int("miyabi_body_normal", 0) != 0;
		repatch_body_transform = settings_int("miyabi_body_transform", 1) != 0;
		repatch_yoruichi_body = settings_int("yoruichi_body", 1) != 0;
		const char *e;
		if ((e = getenv("RECOMP_MIYABI_BODY_NORMAL"))) repatch_body_normal = strcmp(e, "0") != 0;
		if ((e = getenv("RECOMP_MIYABI_BODY_TRANSFORM"))) repatch_body_transform = strcmp(e, "0") != 0;
		if ((e = getenv("RECOMP_YORUICHI_BODY"))) repatch_yoruichi_body = strcmp(e, "0") != 0;
	}
	*normal_miyabi = repatch_body_normal; *transform_miyabi = repatch_body_transform;
}
static int repatch_is_ryofu_dress(const char *p) {
	return p && (!strcasecmp(p, "Model/Costume/Ninja/30_00_H.cat") ||
	             !strcasecmp(p, "Model/Costume/Ninja/30_00_L.cat"));
}
static int repatch_entry_cmp(const void *a, const void *b) {
	const RepatchChunkEntry *x = a, *y = b;
	if (x->chunk != y->chunk) return x->chunk < y->chunk ? -1 : 1;
	if (x->off != y->off) return x->off < y->off ? -1 : 1;
	if (x->mod != y->mod) return x->mod < y->mod ? -1 : 1;
	return strcmp(x->internal, y->internal);
}
/* ChunkXX.bin table through a per-build cache (Free Battle slot synthesis) */
static RepatchBinEntry *repatch_bin_cached(const char *fs_root, repatch_fold_fn fold, int ch,
                                           RepatchBinEntry **bins, int *bin_ns,
                                           uint64_t *tpk_sizes, char *bin_tried) {
	if (ch < 0 || ch > 255) return 0;
	if (!bin_tried[ch]) { bin_tried[ch] = 1; bins[ch] = repatch_chunk_bin(fs_root, fold, ch, &bin_ns[ch], &tpk_sizes[ch]); }
	return bins[ch];
}
/* first filename.bin index with this internal path (names sorted case-insensitive), or -1 */
static int repatch_name_find(const RepatchNameEntry *names, int n_names, const char *path) {
	int lo = 0, hi = n_names;
	while (lo < hi) { const int mid = (lo + hi) / 2; if (strcasecmp(names[mid].name, path) < 0) lo = mid + 1; else hi = mid; }
	return lo < n_names && !strcasecmp(names[lo].name, path) ? lo : -1;
}

/* Ayame pl28 allowlist PERSIS 20 path terkunci _00 (audit
 * 2026-12-21 characters/ayame-pl28): face/hr/wpn/Uniform28_00/
 * Ninja27_00 H/L (internal ninjacos28_00; nomor Ninja bergeser
 * satu sesudah Sayuri pl27 tanpa kostum Ninja, Ninja28=Ayane)
 * + effect + motion act/cam/vis/facemot + anim
 * (HANYA hasil konversi 397, tidak pernah 452 whole-file) +
 * attack103/ai101/param1728 + sound/pl28.acb. Di luar daftar
 * ini pl28 tetap NONE: varian _01-_04, face variant, Placement,
 * Ui, vstr patch TIDAK didaftarkan (vstr base utuh). */
static const char *const repatch_dlc_ayame_paths[] = {
	"Model/Playable/pl28_00/pl28_00_H.cat",
	"Model/Playable/pl28_00/pl28_00_L.cat",
	"Model/Playable/hr28/hr28_H.cat",
	"Model/Playable/hr28/hr28_L.cat",
	"Model/Playable/wpn28/wpn28_H.cat",
	"Model/Playable/wpn28/wpn28_L.cat",
	"Model/Costume/Uniform/28_00_H.cat",
	"Model/Costume/Uniform/28_00_L.cat",
	"Model/Costume/Ninja/27_00_H.cat",
	"Model/Costume/Ninja/27_00_L.cat",
	"effect/pl28.cat",
	"Motion/Player/pl28_act.cat",
	"Motion/Player/pl28_act_cam.cat",
	"Motion/Player/pl28_act_vis.cat",
	"Motion/Adv/pl28_facemot.cat",
	"Binary/Action/pl28_anim.bin",
	"Binary/Action/pl28_attack.bin",
	"Binary/Action/pl28_ai.bin",
	"Binary/Param/Player/pl28_param1.bin",
	"sound/pl28.acb",
};
#define REPATCH_DLC_AYAME_N \
	((int)(sizeof repatch_dlc_ayame_paths / \
	       sizeof *repatch_dlc_ayame_paths))
/* Ryofu pl31 allowlist PERSIS 18 path terkunci _00 (audit
 * audit-dlc-characters-20261221/pl30-pl31): face/hr/wpn/
 * Ninja30_00 H/L (internal ninjacos31_00; Ninja31=Kan'u)
 * + effect + motion + anim397 + attack/ai/
 * param + acb. Cosinfo master normal=transform=72 rentang
 * Ninja, Uniform31 placeholder tidak dirujuk; voice: acb chunk
 * di sini, AWB loose pasangan-nya lewat repatch_dlc_voice_awb_ok,
 * vstr patch tidak didaftarkan. */
static const char *const repatch_dlc_ryofu_paths[] = {
	"Model/Playable/pl31_00/pl31_00_H.cat",
	"Model/Playable/pl31_00/pl31_00_L.cat",
	"Model/Playable/hr31/hr31_H.cat",
	"Model/Playable/hr31/hr31_L.cat",
	"Model/Playable/wpn31/wpn31_H.cat",
	"Model/Playable/wpn31/wpn31_L.cat",
	"Model/Costume/Ninja/30_00_H.cat",
	"Model/Costume/Ninja/30_00_L.cat",
	"effect/pl31.cat",
	"Motion/Player/pl31_act.cat",
	"Motion/Player/pl31_act_cam.cat",
	"Motion/Player/pl31_act_vis.cat",
	"Motion/Adv/pl31_facemot.cat",
	"Binary/Action/pl31_anim.bin",
	"Binary/Action/pl31_attack.bin",
	"Binary/Action/pl31_ai.bin",
	"Binary/Param/Player/pl31_param1.bin",
	"sound/pl31.acb",
};
#define REPATCH_DLC_RYOFU_N \
	((int)(sizeof repatch_dlc_ryofu_paths / \
	       sizeof *repatch_dlc_ryofu_paths))
/* Param Ryofu: filename id slot yang sama (6358 = 6327+31) di
 * base bernama pl31_param2.bin Chunk16 idx992 placeholder,
 * di patch pl31_param1.bin Chunk24 idx133 (data lokal base+
 * patch; 17 file Ryofu lain id+nama sama persis). Guest
 * merujuk param lewat id slot itu, BUKAN pencarian nama:
 * vc206 param1 di-append ke id baru tidak pernah dirujuk,
 * guest tetap membuka Chunk16 placeholder id6358 (9x not
 * found) dan tabel HP/stat tidak terbentuk. Fix: param1
 * patch me-replace NILAI entri base param2 di filename
 * gabungan (nama/id base dipertahankan), bukan append.
 * Pola sama pl32-34 param3/4/5 + face pl32-34 di tabel alias
 * repatch_dlc_alias di bawah (2026-12-21). */
#define REPATCH_DLC_RYOFU_PARAM_BASE \
	"Binary/Param/Player/pl31_param2.bin"
/* Sonsaku pl30 allowlist PERSIS 18 path terkunci _00 (audit
 * audit-sonsaku-pl30-20261221): face/hr/wpn/Ninja29_00 H/L
 * (internal ninjacos30_00; Ninja30=Ryofu) + effect + motion +
 * anim397 + attack/ai/param + acb. Cosinfo master normal=
 * transform=71 rentang Ninja, Uniform30 placeholder tidak
 * dirujuk (tanpa Uniform, tanpa Tenshin/Frantic di data);
 * param1 nama sama base/patch Chunk30 (tanpa alias); voice
 * acb chunk di sini, AWB loose lewat repatch_dlc_voice_awb_ok,
 * vstr patch tidak didaftarkan. */
static const char *const repatch_dlc_sonsaku_paths[] = {
	"Model/Playable/pl30_00/pl30_00_H.cat",
	"Model/Playable/pl30_00/pl30_00_L.cat",
	"Model/Playable/hr30/hr30_H.cat",
	"Model/Playable/hr30/hr30_L.cat",
	"Model/Playable/wpn30/wpn30_H.cat",
	"Model/Playable/wpn30/wpn30_L.cat",
	"Model/Costume/Ninja/29_00_H.cat",
	"Model/Costume/Ninja/29_00_L.cat",
	"effect/pl30.cat",
	"Motion/Player/pl30_act.cat",
	"Motion/Player/pl30_act_cam.cat",
	"Motion/Player/pl30_act_vis.cat",
	"Motion/Adv/pl30_facemot.cat",
	"Binary/Action/pl30_anim.bin",
	"Binary/Action/pl30_attack.bin",
	"Binary/Action/pl30_ai.bin",
	"Binary/Param/Player/pl30_param1.bin",
	"sound/pl30.acb",
};
#define REPATCH_DLC_SONSAKU_N \
	((int)(sizeof repatch_dlc_sonsaku_paths / \
	       sizeof *repatch_dlc_sonsaku_paths))
/* Ayane pl29 allowlist PERSIS 18 path terkunci _00 (audit
 * audit-dlc-characters-next-20261221/ayane-child.md): face/hr/
 * wpn/Ninja28_00 H/L (internal ninjacos29_00; Ninja29=Sonsaku)
 * + effect + motion + anim397 + attack/ai/param + acb.
 * Cosinfo master normal=transform=70 rentang Ninja,
 * Uniform29 ada fisik di patch tetapi tidak dirujuk tabel
 * game (tanpa Uniform, tanpa Tenshin/Frantic di data);
 * param1 nama sama Chunk30; voice acb chunk di sini, AWB
 * loose lewat gate, vstr patch tidak didaftarkan. Nama
 * ayane29 di kode supaya tidak tertukar Ayame pl28. */
static const char *const repatch_dlc_ayane29_paths[] = {
	"Model/Playable/pl29_00/pl29_00_H.cat",
	"Model/Playable/pl29_00/pl29_00_L.cat",
	"Model/Playable/hr29/hr29_H.cat",
	"Model/Playable/hr29/hr29_L.cat",
	"Model/Playable/wpn29/wpn29_H.cat",
	"Model/Playable/wpn29/wpn29_L.cat",
	"Model/Costume/Ninja/28_00_H.cat",
	"Model/Costume/Ninja/28_00_L.cat",
	"effect/pl29.cat",
	"Motion/Player/pl29_act.cat",
	"Motion/Player/pl29_act_cam.cat",
	"Motion/Player/pl29_act_vis.cat",
	"Motion/Adv/pl29_facemot.cat",
	"Binary/Action/pl29_anim.bin",
	"Binary/Action/pl29_attack.bin",
	"Binary/Action/pl29_ai.bin",
	"Binary/Param/Player/pl29_param1.bin",
	"sound/pl29.acb",
};
#define REPATCH_DLC_AYANE_N \
	((int)(sizeof repatch_dlc_ayane29_paths / \
	       sizeof *repatch_dlc_ayane29_paths))
/* Rin pl26 allowlist PERSIS 20 path terkunci _00 (audit
 * audit-dlc-characters-next-20261221/rin-child.md): pola
 * Ayame face/hr/wpn/Uniform26_00 (internal unicos26_00)/
 * Ninja26_00 (internal ninjacos26_00; Rin sebelum Sayuri
 * pl27, nomor Ninja TIDAK bergeser) H/L + effect + motion +
 * anim397 + attack/ai/param + acb. Uniform26 slot base
 * present Chunk01 dummy ninjacos08_00: wajib override-
 * replace (di bawah), bukan kandidat overlay. Tenshin+
 * Frantic ada di data anim/motion, tetapi cosinfo/equip
 * f2 patch=121 file-nya absen lokal: TIDAK disintesis di
 * langkah ini (Frantic underwear bukti log HP dulu).
 * Param1 nama sama Chunk30; voice acb patch + AWB loose gate
 * pl26.awb (prediksi 89/1736368, AWB base 86/1086661 tidak
 * koheren, vc211), vstr pasangan base utuh. */
static const char *const repatch_dlc_rin_paths[] = {
	"Model/Playable/pl26_00/pl26_00_H.cat",
	"Model/Playable/pl26_00/pl26_00_L.cat",
	"Model/Playable/hr26/hr26_H.cat",
	"Model/Playable/hr26/hr26_L.cat",
	"Model/Playable/wpn26/wpn26_H.cat",
	"Model/Playable/wpn26/wpn26_L.cat",
	"Model/Costume/Uniform/26_00_H.cat",
	"Model/Costume/Uniform/26_00_L.cat",
	"Model/Costume/Ninja/26_00_H.cat",
	"Model/Costume/Ninja/26_00_L.cat",
	"effect/pl26.cat",
	"Motion/Player/pl26_act.cat",
	"Motion/Player/pl26_act_cam.cat",
	"Motion/Player/pl26_act_vis.cat",
	"Motion/Adv/pl26_facemot.cat",
	"Binary/Action/pl26_anim.bin",
	"Binary/Action/pl26_attack.bin",
	"Binary/Action/pl26_ai.bin",
	"Binary/Param/Player/pl26_param1.bin",
	"sound/pl26.acb",
};
#define REPATCH_DLC_RIN_N \
	((int)(sizeof repatch_dlc_rin_paths / \
	       sizeof *repatch_dlc_rin_paths))
/* Daidoji pl25 allowlist PERSIS 20 path terkunci _00 (audit
 * audit-dlc-characters-next-20261221/daidoji-child.md): pola
 * Rin face/hr/wpn/Uniform25_00 (internal unicos25_00)/
 * Ninja25_00 (internal ninjacos25_00; Daidoji sebelum Sayuri
 * pl27, nomor Ninja TIDAK bergeser) H/L + effect + motion +
 * anim397 + attack/ai ringkas boss/param + acb. Uniform25
 * slot base present Chunk01 dummy ninjacos08_00: wajib
 * override-replace. Tenshin+Frantic ada di data, cosinfo/
 * equip f2/f3 patch 160/160 file absen: TIDAK disintesis.
 * Param1 nama sama Chunk30; voice acb patch + AWB loose gate
 * pl25.awb (prediksi 96/1936464, AWB base 86/1138224 tidak
 * koheren, vc211), vstr pasangan base utuh. */
static const char *const repatch_dlc_daidoji_paths[] = {
	"Model/Playable/pl25_00/pl25_00_H.cat",
	"Model/Playable/pl25_00/pl25_00_L.cat",
	"Model/Playable/hr25/hr25_H.cat",
	"Model/Playable/hr25/hr25_L.cat",
	"Model/Playable/wpn25/wpn25_H.cat",
	"Model/Playable/wpn25/wpn25_L.cat",
	"Model/Costume/Uniform/25_00_H.cat",
	"Model/Costume/Uniform/25_00_L.cat",
	"Model/Costume/Ninja/25_00_H.cat",
	"Model/Costume/Ninja/25_00_L.cat",
	"effect/pl25.cat",
	"Motion/Player/pl25_act.cat",
	"Motion/Player/pl25_act_cam.cat",
	"Motion/Player/pl25_act_vis.cat",
	"Motion/Adv/pl25_facemot.cat",
	"Binary/Action/pl25_anim.bin",
	"Binary/Action/pl25_attack.bin",
	"Binary/Action/pl25_ai.bin",
	"Binary/Param/Player/pl25_param1.bin",
	"sound/pl25.acb",
};
#define REPATCH_DLC_DAIDOJI_N \
	((int)(sizeof repatch_dlc_daidoji_paths / \
	       sizeof *repatch_dlc_daidoji_paths))
/* Kan'u pl32 allowlist PERSIS 18 path terkunci _00 (audit
 * audit-dlc-characters-next-20261221/kanu-child.md): face/hr/
 * wpn/Ninja31_00 H/L (internal ninjacos32_00; Sayuri pl27
 * tanpa kostum Ninja, nomor file Ninja = pl-1 sesudahnya,
 * Ninja31 BUKAN Ryofu) + effect + motion + anim397 +
 * attack/ai/param + acb. Cosinfo master normal=transform=73
 * rentang Ninja, Uniform31 placeholder tidak dirujuk (tanpa
 * Uniform, tanpa Tenshin/Frantic di data). Face H/L + param1
 * nama patch absen di filename base, slot id sama bernama
 * lain: alias id-sama di tabel repatch_dlc_alias, wajib
 * replace (append tidak dirujuk guest). Voice acb chunk di
 * sini, AWB loose lewat gate, vstr patch tidak didaftarkan. */
static const char *const repatch_dlc_kanu_paths[] = {
	"Model/Playable/pl32_00/pl32_00_H.cat",
	"Model/Playable/pl32_00/pl32_00_L.cat",
	"Model/Playable/hr32/hr32_H.cat",
	"Model/Playable/hr32/hr32_L.cat",
	"Model/Playable/wpn32/wpn32_H.cat",
	"Model/Playable/wpn32/wpn32_L.cat",
	"Model/Costume/Ninja/31_00_H.cat",
	"Model/Costume/Ninja/31_00_L.cat",
	"effect/pl32.cat",
	"Motion/Player/pl32_act.cat",
	"Motion/Player/pl32_act_cam.cat",
	"Motion/Player/pl32_act_vis.cat",
	"Motion/Adv/pl32_facemot.cat",
	"Binary/Action/pl32_anim.bin",
	"Binary/Action/pl32_attack.bin",
	"Binary/Action/pl32_ai.bin",
	"Binary/Param/Player/pl32_param1.bin",
	"sound/pl32.acb",
};
#define REPATCH_DLC_KANU_N \
	((int)(sizeof repatch_dlc_kanu_paths / \
	       sizeof *repatch_dlc_kanu_paths))
/* Naraku pl33 + True Kagura pl34 (audit
 * audit-dlc-characters-next-20261221/naraku-kagura-child.md,
 * koreksi normal 2026-12-22): BUKAN pola Ninja (Ninja32/33
 * + Uniform33/34 absen), tetapi kostum normal ADA: builder
 * fn_8107b274 file id H=973+master%174+(master/174)*348,
 * f0 master24 -> Uniform27_00 "Punk Outfit" Naraku,
 * f0 master25 -> Uniform28_00 "Kagura's Dress" Kagura,
 * f1 master164/166 -> FreeCos90/92 transform. Allowlist
 * logis 24/24 terkunci _00 per karakter: Naraku 18 entri
 * kategori (16 lama + Uniform27 H/L override dummy base
 * Chunk00 ninjacos08_00 -> patch Chunk28 unicos27_00) +
 * gate tahap A 6 (hr85 + FreeCos90/91 H/L); Kagura 16
 * entri + gate 8 (hr86 + FreeCos92/93 H/L + Uniform28
 * H/L: file itu sudah terdaftar kategori Ayame, kategori
 * tidak dipindah/Ayame tidak disentuh, gate mensyaratkan
 * entri Uniform28 kept+replace supaya Kagura tidak siap
 * tanpa kostum normalnya). Kategori fisik gate HR/FREECOS
 * tetap supaya hitungan tahap A/slot_ok tahap B/flag tahap
 * C tidak berubah; vc211 mod pengguna atas gate menang
 * file itu saja, tidak membatalkan karakter.
 * Face H/L + param1 alias id-sama (folder pl32_00 / param4
 * resp. param5). Record cosinfo base kosong total: sintesis
 * record patch utuh gated siap di repatch_dlc_synth_cosinfo.
 * Tenshin+Frantic ada di data; style f2/f3 patch 122/123
 * (Swim/Bura, bukan file FreeCos48/49), equip sesi di
 * hooks.c (placeholder/sync-lama -> tuple patch persis
 * normal/transform/style; record patch persis read-only;
 * lain = Mulai ditolak). Voice acb chunk, AWB loose lewat
 * gate, vstr patch tidak didaftarkan. */
static const char *const repatch_dlc_naraku_paths[] = {
	"Model/Playable/pl33_00/pl33_00_H.cat",
	"Model/Playable/pl33_00/pl33_00_L.cat",
	"Model/Playable/wpn33/wpn33_H.cat",
	"Model/Playable/wpn33/wpn33_L.cat",
	"Model/Costume/Uniform/27_00_H.cat",
	"Model/Costume/Uniform/27_00_L.cat",
	"effect/pl33.cat",
	"Motion/Player/pl33_act.cat",
	"Motion/Player/pl33_act_cam.cat",
	"Motion/Player/pl33_act_vis.cat",
	"Motion/Adv/pl33_facemot.cat",
	"Binary/Action/pl33_anim.bin",
	"Binary/Action/pl33_attack.bin",
	"Binary/Action/pl33_ai.bin",
	"Binary/Param/Player/pl33_param1.bin",
	"sound/pl33.acb",
	"Ui/act_pl33_tex.cat",
	"Ui/chr_ist_1080_pl33.cat",
};
#define REPATCH_DLC_NARAKU_N \
	((int)(sizeof repatch_dlc_naraku_paths / \
	       sizeof *repatch_dlc_naraku_paths))
static const char *const repatch_dlc_naraku_gate[] = {
	"Model/Playable/hr85/hr85_H.cat",
	"Model/Playable/hr85/hr85_L.cat",
	"Model/Costume/FreeCos/90_00_H.cat",
	"Model/Costume/FreeCos/90_00_L.cat",
	"Model/Costume/FreeCos/91_00_H.cat",
	"Model/Costume/FreeCos/91_00_L.cat",
};
static const char *const repatch_dlc_kagura_paths[] = {
	"Model/Playable/pl34_00/pl34_00_H.cat",
	"Model/Playable/pl34_00/pl34_00_L.cat",
	"Model/Playable/wpn34/wpn34_H.cat",
	"Model/Playable/wpn34/wpn34_L.cat",
	"effect/pl34.cat",
	"Motion/Player/pl34_act.cat",
	"Motion/Player/pl34_act_cam.cat",
	"Motion/Player/pl34_act_vis.cat",
	"Motion/Adv/pl34_facemot.cat",
	"Binary/Action/pl34_anim.bin",
	"Binary/Action/pl34_attack.bin",
	"Binary/Action/pl34_ai.bin",
	"Binary/Param/Player/pl34_param1.bin",
	"sound/pl34.acb",
	"Ui/act_pl34_tex.cat",
	"Ui/chr_ist_1080_pl34.cat",
};
#define REPATCH_DLC_KAGURA_N \
	((int)(sizeof repatch_dlc_kagura_paths / \
	       sizeof *repatch_dlc_kagura_paths))
static const char *const repatch_dlc_kagura_gate[] = {
	"Model/Playable/hr86/hr86_H.cat",
	"Model/Playable/hr86/hr86_L.cat",
	"Model/Costume/FreeCos/92_00_H.cat",
	"Model/Costume/FreeCos/92_00_L.cat",
	"Model/Costume/FreeCos/93_00_H.cat",
	"Model/Costume/FreeCos/93_00_L.cat",
	/* kostum normal master25; kategori fisik Ayame */
	"Model/Costume/Uniform/28_00_H.cat",
	"Model/Costume/Uniform/28_00_L.cat",
};
/* Tabel karakter baru 2026-12-21 untuk finalize generik
 * (atomik/anim397-cache/publikasi): slot 0-6 = Sonsaku/
 * Ayane/Rin/Daidoji/Kan'u/Naraku/Kagura di semua array
 * finalize. Ayame/Ryofu TIDAK ikut tabel ini: blok terbukti
 * HP-nya tidak diubah. gate/gate_n hanya Naraku/Kagura
 * (hr+FreeCos tahap A yang wajib kept+replace untuk ready;
 * kategori fisik gate tidak dipindah). */
#define REPATCH_DLC_NEW_CHAR_N 7
static const struct {
	int cat, pl, n;
	const char *slug, *name, *param, *cache;
	const char *const *gate;
	int gate_n;
} repatch_dlc_new_chars[REPATCH_DLC_NEW_CHAR_N] = {
	{ REPATCH_DLC_SONSAKU, 30, REPATCH_DLC_SONSAKU_N, "sonsaku",
	  "Sonsaku", "Binary/Param/Player/pl30_param1.bin",
	  ".dlc-sonsaku-pl30-anim397.bin", 0, 0 },
	{ REPATCH_DLC_AYANE, 29, REPATCH_DLC_AYANE_N, "ayane",
	  "Ayane", "Binary/Param/Player/pl29_param1.bin",
	  ".dlc-ayane-pl29-anim397.bin", 0, 0 },
	{ REPATCH_DLC_RIN, 26, REPATCH_DLC_RIN_N, "rin",
	  "Rin", "Binary/Param/Player/pl26_param1.bin",
	  ".dlc-rin-pl26-anim397.bin", 0, 0 },
	{ REPATCH_DLC_DAIDOJI, 25, REPATCH_DLC_DAIDOJI_N, "daidoji",
	  "Daidoji", "Binary/Param/Player/pl25_param1.bin",
	  ".dlc-daidoji-pl25-anim397.bin", 0, 0 },
	{ REPATCH_DLC_KANU, 32, REPATCH_DLC_KANU_N, "kanu",
	  "Kan'u", "Binary/Param/Player/pl32_param1.bin",
	  ".dlc-kanu-pl32-anim397.bin", 0, 0 },
	{ REPATCH_DLC_NARAKU, 33, REPATCH_DLC_NARAKU_N, "naraku",
	  "Naraku", "Binary/Param/Player/pl33_param1.bin",
	  ".dlc-naraku-pl33-anim397.bin",
	  repatch_dlc_naraku_gate, 6 },
	{ REPATCH_DLC_KAGURA, 34, REPATCH_DLC_KAGURA_N, "kagura",
	  "True Kagura", "Binary/Param/Player/pl34_param1.bin",
	  ".dlc-kagura-pl34-anim397.bin",
	  repatch_dlc_kagura_gate, 8 },
};
static int repatch_dlc_new_char_slot(int cat) {
	for (int i = 0; i < REPATCH_DLC_NEW_CHAR_N; i++)
		if (repatch_dlc_new_chars[i].cat == cat) return i;
	return -1;
}
/* Alias slot filename id-sama (generalisasi param Ryofu
 * vc206): nama patch absen di filename base, nama base absen
 * di filename patch, id slot sama persis (data asli audit
 * kanu/naraku-kagura-child.md). Guest merujuk id slot itu,
 * bukan pencarian nama: entri patch wajib me-replace NILAI
 * entri base bernama alias (nama/id base dipertahankan di
 * filename gabungan), bukan append ke id baru. Slot alias
 * absen/bukan placeholder Chunk absen = entri terkumpul
 * append lalu finalize membatalkan karakter itu atomik
 * (fail-closed). vc211: mod pengguna atas nama patch ATAU
 * nama alias menang file itu saja, grup tetap terdaftar. */
static const struct { const char *patch, *base; }
repatch_dlc_alias[] = {
	{ "Binary/Param/Player/pl31_param1.bin",
	  REPATCH_DLC_RYOFU_PARAM_BASE },
	{ "Model/Playable/pl32_00/pl32_00_H.cat",
	  "Model/Playable/pl31_00/pl32_00_H.cat" },
	{ "Model/Playable/pl32_00/pl32_00_L.cat",
	  "Model/Playable/pl31_00/pl32_00_L.cat" },
	{ "Binary/Param/Player/pl32_param1.bin",
	  "Binary/Param/Player/pl32_param3.bin" },
	{ "Model/Playable/pl33_00/pl33_00_H.cat",
	  "Model/Playable/pl32_00/pl33_00_H.cat" },
	{ "Model/Playable/pl33_00/pl33_00_L.cat",
	  "Model/Playable/pl32_00/pl33_00_L.cat" },
	{ "Binary/Param/Player/pl33_param1.bin",
	  "Binary/Param/Player/pl33_param4.bin" },
	{ "Model/Playable/pl34_00/pl34_00_H.cat",
	  "Model/Playable/pl32_00/pl34_00_H.cat" },
	{ "Model/Playable/pl34_00/pl34_00_L.cat",
	  "Model/Playable/pl32_00/pl34_00_L.cat" },
	{ "Binary/Param/Player/pl34_param1.bin",
	  "Binary/Param/Player/pl34_param5.bin" },
};
static const char *repatch_dlc_alias_base(const char *name) {
	for (size_t i = 0; i < sizeof repatch_dlc_alias /
	                        sizeof *repatch_dlc_alias; i++)
		if (!strcasecmp(name, repatch_dlc_alias[i].patch))
			return repatch_dlc_alias[i].base;
	return 0;
}

static int repatch_dlc_char_cat(int cat) {
	return cat == REPATCH_DLC_AYAME || cat == REPATCH_DLC_RYOFU ||
	       repatch_dlc_new_char_slot(cat) >= 0;
}
/* CE0002 exact-name allowlist 4 file (audit missions/ce0002):
 * sp002/sp003 patch-only append + descriptor id6562 + AdvSpt
 * id6472 replace Chunk27. Placement/Binary patch lain tetap
 * table-base; JP/AdvText/sound patch tidak diambil. */
static int repatch_dlc_ce0002_name(const char *name) {
	return !strcasecmp(name, "Placement/special/sp002.cat") ||
	       !strcasecmp(name, "Placement/special/sp003.cat") ||
	       !strcasecmp(name, "Binary/Mission/special.bin") ||
	       !strcasecmp(name, "Binary/Adv/AdvSpt_DLC01.cat");
}
static int repatch_dlc_ce0002_override(const char *name) {
	return !strcasecmp(name, "Binary/Mission/special.bin") ||
	       !strcasecmp(name, "Binary/Adv/AdvSpt_DLC01.cat");
}
/* Kostum/Ui karakter DLC: slot base Ayame Ninja27_00 present
 * Chunk00 placeholder ninjacos08 (Hikage), Ryofu Ninja30_00/
 * Sonsaku Ninja29_00/Ayane Ninja28_00/Rin Ninja26_00/
 * Daidoji Ninja25_00/Kan'u Ninja31_00 placeholder Chunk16
 * absen, Rin Uniform26_00 + Daidoji Uniform25_00 present
 * Chunk01 dummy ninjacos08_00, Naraku Uniform27_00 present
 * Chunk00 dummy ninjacos08_00, Kagura Uniform28_00 slot
 * Chunk16 placeholder (kategori Ayame, gate Kagura),
 * Ui pl33/pl34 present Chunk00
 * placeholder pl32 (aui_tex_face32/adv_wdn_big_pl32).
 * Semuanya wajib replace nilai entri base (bukan append).
 * vc211: mod pengguna ON untuk path yang sama TIDAK lagi
 * membatalkan grup: file mod menang atas slot patch file
 * itu (kandidat finalize), registrasi core tetap atomik.
 * Internal CAT patch divalidasi di
 * finalize (kostum +BRK3, BRKS khusus H; Ui internal saja). */
static int repatch_dlc_char_override(const char *name) {
	return !strcasecmp(name, "Model/Costume/Ninja/27_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/27_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/30_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/30_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/29_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/29_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/28_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/28_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/26_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/26_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/26_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/26_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/25_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/25_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/25_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/25_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/31_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Ninja/31_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/27_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/27_00_L.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/28_00_H.cat") ||
	       !strcasecmp(name, "Model/Costume/Uniform/28_00_L.cat") ||
	       !strcasecmp(name, "Ui/act_pl33_tex.cat") ||
	       !strcasecmp(name, "Ui/chr_ist_1080_pl33.cat") ||
	       !strcasecmp(name, "Ui/act_pl34_tex.cat") ||
	       !strcasecmp(name, "Ui/chr_ist_1080_pl34.cat");
}
static const char *repatch_dlc_char_override_internal(const char *name) {
	if (!strcasecmp(name, "Model/Costume/Ninja/27_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/27_00_L.cat"))
		return "ninjacos28_00";
	if (!strcasecmp(name, "Model/Costume/Ninja/30_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/30_00_L.cat"))
		return "ninjacos31_00";
	if (!strcasecmp(name, "Model/Costume/Ninja/29_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/29_00_L.cat"))
		return "ninjacos30_00";
	if (!strcasecmp(name, "Model/Costume/Ninja/28_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/28_00_L.cat"))
		return "ninjacos29_00";
	if (!strcasecmp(name, "Model/Costume/Ninja/26_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/26_00_L.cat"))
		return "ninjacos26_00";
	if (!strcasecmp(name, "Model/Costume/Uniform/26_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Uniform/26_00_L.cat"))
		return "unicos26_00";
	if (!strcasecmp(name, "Model/Costume/Ninja/25_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/25_00_L.cat"))
		return "ninjacos25_00";
	if (!strcasecmp(name, "Model/Costume/Uniform/25_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Uniform/25_00_L.cat"))
		return "unicos25_00";
	if (!strcasecmp(name, "Model/Costume/Ninja/31_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Ninja/31_00_L.cat"))
		return "ninjacos32_00";
	if (!strcasecmp(name, "Model/Costume/Uniform/27_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Uniform/27_00_L.cat"))
		return "unicos27_00";
	if (!strcasecmp(name, "Model/Costume/Uniform/28_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/Uniform/28_00_L.cat"))
		return "unicos28_00";
	if (!strcasecmp(name, "Ui/act_pl33_tex.cat"))
		return "aui_tex_face33";
	if (!strcasecmp(name, "Ui/chr_ist_1080_pl33.cat"))
		return "adv_wdn_big_pl33";
	if (!strcasecmp(name, "Ui/act_pl34_tex.cat"))
		return "aui_tex_face34";
	if (!strcasecmp(name, "Ui/chr_ist_1080_pl34.cat"))
		return "adv_wdn_big_pl34";
	return 0;
}
/* Gate FreeCos90-93 Naraku/Kagura: internal wajib persis
 * freecosNN_00 (descriptor master164-167 yang dibuktikan
 * untuk equip-sync/roster; kategori fisik tetap FREECOS). */
static const char *repatch_dlc_freecos_gate_internal(const char *name) {
	if (!strcasecmp(name, "Model/Costume/FreeCos/90_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/FreeCos/90_00_L.cat"))
		return "freecos90_00";
	if (!strcasecmp(name, "Model/Costume/FreeCos/91_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/FreeCos/91_00_L.cat"))
		return "freecos91_00";
	if (!strcasecmp(name, "Model/Costume/FreeCos/92_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/FreeCos/92_00_L.cat"))
		return "freecos92_00";
	if (!strcasecmp(name, "Model/Costume/FreeCos/93_00_H.cat") ||
	    !strcasecmp(name, "Model/Costume/FreeCos/93_00_L.cat"))
		return "freecos93_00";
	return 0;
}
static int repatch_dlc_category(const char *name);   /* definisi di bawah */
/* vc211: gate hr/FreeCos/Uniform28 Naraku/Kagura bagian karakter
 * itu untuk aturan mod-overlay di bawah, walau kategori fisiknya
 * HR/FREECOS tahap A. Mengembalikan kategori pemilik gate. */
static int repatch_dlc_gate_owner(const char *name) {
	for (size_t i = 0; i < sizeof repatch_dlc_naraku_gate /
	                       sizeof *repatch_dlc_naraku_gate; i++)
		if (!strcasecmp(name, repatch_dlc_naraku_gate[i]))
			return REPATCH_DLC_NARAKU;
	for (size_t i = 0; i < sizeof repatch_dlc_kagura_gate /
	                       sizeof *repatch_dlc_kagura_gate; i++)
		if (!strcasecmp(name, repatch_dlc_kagura_gate[i]))
			return REPATCH_DLC_KAGURA;
	return REPATCH_DLC_NONE;
}
/* Path yang overlay mod pengguna-nya tidak boleh membatalkan
 * registrasi/roster: semua path karakter DLC pl25-34 + gate
 * Naraku/Kagura. File mod ON menang atas slot patch file itu
 * sendiri (kandidat di finalize, validasi aman), core patch
 * tetap terdaftar atomik. Di luar ini (FreeCos Wedding dsb,
 * CE0002) aturan lama utuh. */
static int repatch_dlc_char_overlay_path(const char *name) {
	return repatch_dlc_char_cat(repatch_dlc_category(name)) ||
	       repatch_dlc_gate_owner(name) != REPATCH_DLC_NONE;
}
/* vc210 Rin tidak siap di HP (Sonsaku/Ayane aman): slot kostum
 * override di atas isinya dummy base ninjacos08_00, jadi mod
 * universal plain (transform-bura/clothes pack-uniform-lain,
 * break-off v0.1, SUGOI umum) yang menyapu semua slot present
 * ikut menyediakan Uniform26_00 H/L turunan dummy itu (byte
 * identik Uniform25_00, internal ninjacos08_00, BUKAN
 * unicos26_00 Rin) -- bukan mod yang sengaja mengganti Rin.
 * File seperti itu tidak boleh membatalkan registrasi atomik:
 * filename gabungan mengarahkan slot ke CAT patch asli, file
 * dummy mod tetap melayani jalur base saat DLC OFF. File mod
 * dengan internal karakter asli (unicos26_00/ninjacosXX lain)
 * atau tanpa penanda dummy = pengganti sengaja, tetap menang
 * dan membatalkan grup seperti sebelumnya. Tidak terbaca /
 * di luar cap = bukan dummy (gagal tertutup). */
static int repatch_dlc_mem_contains(const uint8_t *d, size_t len,
                                    const char *needle) {
	const size_t nl = strlen(needle);
	if (!d || len < nl) return 0;
	for (size_t i = 0; i + nl <= len; i++)
		if (!memcmp(d + i, needle, nl)) return 1;
	return 0;
}
static int repatch_dlc_dummy_user_file(const char *path,
                                       uint64_t file_size,
                                       const char *name) {
	/* vc211: gate FreeCos90-93 internal freecosNN_00 ikut;
	 * path karakter/gate lain tanpa internal dikenal (face/
	 * hr/effect/Ui/motion) yang isinya turunan dummy
	 * ninjacos08_00 = sapuan mod universal, bukan mod visual
	 * sengaja: patch menang file itu, registrasi tetap.
	 * Di luar path karakter/gate perilaku lama (bukan dummy). */
	const char *want = repatch_dlc_char_override_internal(name);
	if (!want) want = repatch_dlc_freecos_gate_internal(name);
	if ((!want && !repatch_dlc_char_overlay_path(name)) ||
	    !path || !file_size || file_size > (32ull << 20))
		return 0;
	size_t len;
	uint8_t *d = repatch_read_file(path, 32u << 20, &len);
	if (!d || len != file_size) { free(d); return 0; }
	const int dummy =
		repatch_dlc_mem_contains(d, len, "ninjacos08_00") &&
		(!want || !repatch_dlc_mem_contains(d, len, want));
	free(d);
	return dummy;
}
/* UI Naraku/Kagura dari mod pengguna: nama internal CAT wajib
 * persis karakter itu (aui_tex_face33/34, adv_wdn_big_pl33/34).
 * Terbukti 2026-12-22: mod Miyabi+Kaos v0.3 memasok
 * Ui/act_pl33_tex.cat + act_pl34_tex.cat yang byte-identik
 * salinan act_pl32 (internal aui_tex_face32_0..3); game lookup
 * aui_tex_face33/34 di dalam CAT gagal -> portrait/UI Naraku/
 * Kagura hilang walau roster/grid jalan. File mod seperti itu
 * bukan pengganti UI yang sah: kandidat dilewati, byte patch
 * core diserve, registrasi/roster tetap. Mod UI NK yang benar
 * (internal face33/34) tetap menang seperti vc211. Scope hanya
 * 4 path Ui NK ini; kostum/model mod internal bebas tidak
 * disentuh. */
static const char *repatch_dlc_nk_ui_want_internal(const char *name) {
	if (!strcasecmp(name, "Ui/act_pl33_tex.cat") ||
	    !strcasecmp(name, "Ui/chr_ist_1080_pl33.cat") ||
	    !strcasecmp(name, "Ui/act_pl34_tex.cat") ||
	    !strcasecmp(name, "Ui/chr_ist_1080_pl34.cat"))
		return repatch_dlc_char_override_internal(name);
	return 0;
}
static int repatch_dlc_nk_ui_internal_ok(const char *name,
                                         const uint8_t *d, size_t len) {
	const char *want = repatch_dlc_nk_ui_want_internal(name);
	return !want || repatch_dlc_mem_contains(d, len, want);
}
/* DLC tahap A allowlist (audit 358 entri chunk patch HP):
 * FreeCos 190 + Swim/Bura 110 + canbadge 38 + hr85-94 20,
 * + Ayame pl28 20 + Ryofu pl31 18 + Sonsaku pl30 18 +
 * Ayane pl29 18 + Rin pl26 20 + Daidoji pl25 20 + Kan'u
 * pl32 18 + Naraku pl33 18 + True Kagura pl34 16 (gate
 * hr/FreeCos Naraku/Kagura sudah terhitung di 358,
 * Uniform28 gate Kagura terhitung di Ayame 20) + CE0002
 * 4 (2026-12-21, atomik per grup/karakter). Di luar ini
 * patch-only tetap unavailable: sound/action/Ui/Binary
 * (cosinfo/accoffset termasuk)/Placement/effect/Obj/Field
 * base, tag-team ditunda. Cek exact-name karakter/CE0002
 * SEBELUM gate .cat (anim/attack/ai/param/acb/special.bin
 * bukan .cat; Ui pl33/pl34 exact-name di sini). */
static int repatch_dlc_category(const char *name) {
	for (int i = 0; i < REPATCH_DLC_AYAME_N; i++)
		if (!strcasecmp(name, repatch_dlc_ayame_paths[i]))
			return REPATCH_DLC_AYAME;
	for (int i = 0; i < REPATCH_DLC_RYOFU_N; i++)
		if (!strcasecmp(name, repatch_dlc_ryofu_paths[i]))
			return REPATCH_DLC_RYOFU;
	for (int i = 0; i < REPATCH_DLC_SONSAKU_N; i++)
		if (!strcasecmp(name, repatch_dlc_sonsaku_paths[i]))
			return REPATCH_DLC_SONSAKU;
	for (int i = 0; i < REPATCH_DLC_AYANE_N; i++)
		if (!strcasecmp(name, repatch_dlc_ayane29_paths[i]))
			return REPATCH_DLC_AYANE;
	for (int i = 0; i < REPATCH_DLC_RIN_N; i++)
		if (!strcasecmp(name, repatch_dlc_rin_paths[i]))
			return REPATCH_DLC_RIN;
	for (int i = 0; i < REPATCH_DLC_DAIDOJI_N; i++)
		if (!strcasecmp(name, repatch_dlc_daidoji_paths[i]))
			return REPATCH_DLC_DAIDOJI;
	for (int i = 0; i < REPATCH_DLC_KANU_N; i++)
		if (!strcasecmp(name, repatch_dlc_kanu_paths[i]))
			return REPATCH_DLC_KANU;
	for (int i = 0; i < REPATCH_DLC_NARAKU_N; i++)
		if (!strcasecmp(name, repatch_dlc_naraku_paths[i]))
			return REPATCH_DLC_NARAKU;
	for (int i = 0; i < REPATCH_DLC_KAGURA_N; i++)
		if (!strcasecmp(name, repatch_dlc_kagura_paths[i]))
			return REPATCH_DLC_KAGURA;
	if (repatch_dlc_ce0002_name(name)) return REPATCH_DLC_CE0002;
	const size_t l = strlen(name);
	if (l < 4 || strcasecmp(name + l - 4, ".cat")) return REPATCH_DLC_NONE;
	if (!strncasecmp(name, "Model/Costume/FreeCos/", 22))
		return REPATCH_DLC_FREECOS;
	if (!strncasecmp(name, "Model/Costume/Swim/", 19) ||
	    !strncasecmp(name, "Model/Costume/Bura/", 19))
		return REPATCH_DLC_SWIMBURA;
	if (!strncasecmp(name, "Model/Acc/canbadge", 18))
		return REPATCH_DLC_CANBADGE;
	if (!strncasecmp(name, "Model/Playable/hr", 17) &&
	    name[17] >= '0' && name[17] <= '9' &&
	    name[18] >= '0' && name[18] <= '9' && name[19] == '/') {
		const int id = (name[17] - '0') * 10 + (name[18] - '0');
		if (id >= 85 && id <= 94) return REPATCH_DLC_HR;
	}
	return REPATCH_DLC_NONE;
}
/* Aksesori DLC pengisi slot kosong (2026-12-21): entri patch
 * Model/Acc/ (bukan canbadge tahap A) yang SEMUA slot base-nya
 * ada di filename base dan descriptor Chunk base-nya size0
 * (152 entri data lokal: acce_head31-34/face18-20/body06-07/
 * arm10/richacce_head08-14/richacce_body08-19/extacce10-12
 * x varian). Hanya entri seperti ini yang boleh lewat
 * asset-base v194, dan hanya saat toggle DLC ON (dicek
 * pemanggil); slot base present (termasuk CAT dummy
 * acce_head16/17/19/26/27/28/30) tetap asset-base, loose
 * whole-file Model/Acc/ tetap ditolak. Descriptor dibaca
 * langsung dari app0/tpk/ChunkXX.bin base (bukan overlay). */
static int repatch_dlc_slot_size0(const char *fs_root,
                                const RepatchNameEntry *names,
                                int n_names, const char *name) {
	const int first = repatch_name_find(names, n_names, name);
	if (first < 0) return 0;
	static RepatchBinEntry *base_bins[256];
	static int base_bin_ns[256];
	static char base_bin_tried[256];
	static char base_bin_root[1200];
	if (strcmp(base_bin_root, fs_root)) {
		for (int q = 0; q < 256; q++) {
			free(base_bins[q]); base_bins[q] = 0;
			base_bin_ns[q] = 0; base_bin_tried[q] = 0;
		}
		snprintf(base_bin_root, sizeof base_bin_root, "%s", fs_root);
	}
	for (int k = first; k < n_names &&
	     !strcasecmp(names[k].name, name); k++) {
		const int bc = names[k].chunk, bi = names[k].index;
		if (bc < 0 || bc > 255 || bi < 0) return 0;
		if (!base_bin_tried[bc]) {
			base_bin_tried[bc] = 1;
			char bp[1200];
			snprintf(bp, sizeof bp, "%s/app0/tpk/Chunk%02d.bin",
			         fs_root, bc);
			size_t blen;
			uint8_t *bd = repatch_read_file(bp, 16u << 20, &blen);
			if (bd) {
				const uint64_t cnt = blen >= 16
					? repatch_rd64(bd + 8) : 0;
				if (blen >= 16 &&
				    cnt <= REPATCH_CHUNK_MAX_INDEX &&
				    16 + cnt * 16 <= blen) {
					base_bins[bc] = calloc(
						cnt ? (size_t)cnt : 1,
						sizeof *base_bins[bc]);
					if (base_bins[bc]) {
						base_bin_ns[bc] = (int)cnt;
						for (uint64_t q = 0; q < cnt; q++) {
							base_bins[bc][q].size =
								repatch_rd64(bd + 16 + (size_t)q * 16);
							base_bins[bc][q].off =
								repatch_rd64(bd + 24 + (size_t)q * 16);
						}
					}
				}
				free(bd);
			}
		}
		if (!base_bins[bc] || bi >= base_bin_ns[bc] ||
		    base_bins[bc][bi].size != 0)
			return 0;   /* slot present/absen: asset-base */
	}
	return 1;
}
static int repatch_dlc_acc_fill(const char *fs_root,
                                const RepatchNameEntry *names,
                                int n_names, const char *name) {
	if (strncasecmp(name, "Model/Acc/", 10) || !name[10] ||
	    !strncasecmp(name, "Model/Acc/canbadge", 18))
		return 0;
	return repatch_dlc_slot_size0(fs_root, names, n_names, name);
}
/* FreeCos14-29,34: slot base size0 diisi patch, master/nama
 * terbukti (dlc_stagec.h); kandidat patch-nya sudah lewat
 * (bukan asset-base) tapi finalize menolak descriptor
 * size0. Hanya slot ini + size0 + toggle ON yang boleh. */
static int repatch_dlc_freecos_fill(const char *fs_root,
                                    const RepatchNameEntry *names,
                                    int n_names, const char *name) {
	if (strncasecmp(name, "Model/Costume/FreeCos/", 22) ||
	    name[22] < '0' || name[22] > '9' ||
	    name[23] < '0' || name[23] > '9' || name[24] != '_')
		return 0;
	const int slot = (name[22] - '0') * 10 + (name[23] - '0');
	if (!((slot >= 14 && slot <= 29) || slot == 34)) return 0;
	return repatch_dlc_slot_size0(fs_root, names, n_names, name);
}
/* v168 patch-as-overlay candidate builder (core v165).
 * Parse repatch/00-update/Fnames/filename.bin + ChunkXX.bin/.tpk by
 * direct host path (never repatch_apply: base index effective). Each
 * patch entry with a base slot becomes a 00-update candidate over
 * that base chunk/index, src_off into the patch .tpk. Patch-only
 * entries counted unavailable (DLC tahap A ON: allowlist di atas
 * dikumpulkan untuk registrasi, divalidasi di finalize); sound/
 * files skipped; size 0 invalid; malformed patch index/bin/range
 * skips, base continues. */
static void repatch_patch_candidates(const char *fs_root,
                                     const RepatchSet *mods,
                                     const RepatchNameEntry *names,
                                     int n_names, RepatchWalk *w) {
	int update_mod = -1;
	for (int i = 0; i < mods->n; i++)
		if (!strcmp(mods->name[i], "00-update")) update_mod = i;
	repatch_dlc_built_on = repatch_dlc_stagea_enabled(fs_root);
	if (update_mod < 0) return;
	/* v194: 00-update OFF = kandidat patch tidak dikumpulkan
	 * (slot/serve identik tanpa 00-update). Toggle ON menghapus
	 * .off -> fingerprint folder berubah -> rescan+rebuild. */
	if (!mods->on[update_mod]) {
		fprintf(stderr, "repatch patch-as-overlay: 00-update OFF: kandidat patch tidak dikumpulkan (OFF identik tanpa 00-update; ON memicu rescan live reload)\n");
		return;
	}
	if (!repatch_update_data_installed(fs_root)) {
		fprintf(stderr, "repatch patch-as-overlay: 00-update belum lengkap (tanpa filename sah + pasangan Chunk22-33): kandidat patch tidak dikumpulkan, persis tanpa update\n");
		return;
	}
	char p[1200];
	snprintf(p, sizeof p, "%s/repatch/00-update/Fnames/filename.bin", fs_root);
	size_t len; uint8_t *d = repatch_read_file(p, 16u << 20, &len);
	if (!d) return;   /* loose-files-only update layer */
	const uint32_t count = len >= 8 ? repatch_rd32(d + 4) : 0;
	if (len < 8 || count > REPATCH_CHUNK_MAX_INDEX ||
	    8 + (uint64_t)count * 8 > len) {
		fprintf(stderr, "repatch patch-as-overlay: patch filename.bin malformed (count %u, %zu bytes); patch chunk entries skipped, base continues\n", count, len);
		free(d); return;
	}
	RepatchBinEntry *bins[256] = {0};
	int bin_ns[256] = {0}; uint64_t tpk_sizes[256]; char bin_tried[256] = {0};
	for (int i = 0; i < 256; i++) tpk_sizes[i] = UINT64_MAX;
	int candidates = 0, patch_only = 0, invalid = 0, loose_dup = 0, sound_skip = 0, base_skip = 0;
	int dlc_collected[REPATCH_DLC_NCAT] = {0}, dlc_dup = 0, dlc_cap = 0, acc_fill = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t noff = repatch_rd32(d + 8 + (size_t)i * 8);
		const uint32_t val = repatch_rd32(d + 12 + (size_t)i * 8);
		if (noff >= len || !memchr(d + noff, 0, len - noff)) { invalid++; continue; }
		const char *name = (const char *)d + noff;
		const int pchunk = (int)(val >> 8) & 0xff;
		const int pindex = (int)(val >> 16);
		int dlc_asset_exempt = 0;
		int dlc_acc_fill = repatch_dlc_built_on &&
			repatch_dlc_freecos_fill(fs_root, names, n_names, name);
		{
			const char *kind = repatch_update_excluded_kind(name);
			/* v194: hr85-94/canbadge tahap A boleh lewat hanya
			 * untuk registrasi patch-only (dicek lagi di bawah:
			 * slot base present = tetap asset-base, bukan
			 * kandidat overlay). 2026-12-21: Model/Acc/ patch
			 * pengisi descriptor base size0 (toggle ON saja)
			 * boleh lewat sebagai kandidat overlay atas slot
			 * kosong itu; slot present tetap asset-base. */
			if (kind && repatch_dlc_built_on &&
			    repatch_dlc_category(name) != REPATCH_DLC_NONE)
				dlc_asset_exempt = 1;
			else if (kind && repatch_dlc_built_on &&
			         repatch_dlc_acc_fill(fs_root, names,
			                              n_names, name))
				dlc_acc_fill = 1;
			else if (kind) {
				if (!strcmp(kind, "sound-base")) sound_skip++; else base_skip++;
				static int said_excl; if (__atomic_fetch_add(&said_excl, 1, __ATOMIC_RELAXED) < 24)
					fprintf(stderr, "repatch %s: 00-update patch entry %s skipped (base v1.00 coherent set excluded from patch overlay, v170)\n", kind, name);
				continue;
			}
		}
		if (!repatch_internal_ok(name) || repatch_blocked(name) ||
		    repatch_is_index_rel(name)) { invalid++; continue; }
		if (!bin_tried[pchunk]) {
			bin_tried[pchunk] = 1;
			snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.bin", fs_root, pchunk);
			size_t blen; uint8_t *bd = repatch_read_file(p, 16u << 20, &blen);
			if (bd) {
				const uint64_t bc = blen >= 16 ? repatch_rd64(bd + 8) : 0;
				if (blen >= 16 && bc <= REPATCH_CHUNK_MAX_INDEX && 16 + bc * 16 <= blen) {
					bins[pchunk] = calloc(bc ? (size_t)bc : 1, sizeof *bins[pchunk]);
					if (bins[pchunk]) {
						for (uint64_t k = 0; k < bc; k++) {
							bins[pchunk][k].size = repatch_rd64(bd + 16 + (size_t)k * 16);
							bins[pchunk][k].off = repatch_rd64(bd + 24 + (size_t)k * 16);
						}
						bin_ns[pchunk] = (int)bc;
					}
				} else
					fprintf(stderr, "repatch patch-as-overlay: patch tpk/Chunk%02d.bin malformed (count %llu, %zu bytes); its entries skipped, base continues\n",
					        pchunk, (unsigned long long)bc, blen);
				free(bd);
			}
			snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.tpk", fs_root, pchunk);
			struct stat st;
			if (!stat(p, &st) && S_ISREG(st.st_mode) && st.st_size >= 0)
				tpk_sizes[pchunk] = (uint64_t)st.st_size;
		}
		if (!bins[pchunk]) continue;   /* base chunk entry: base bytes serve */
		if (pindex < 0 || pindex >= bin_ns[pchunk]) { invalid++; continue; }
		const uint64_t psize = bins[pchunk][pindex].size;
		const uint64_t poff = bins[pchunk][pindex].off;
		if (!psize || poff > UINT64_MAX - psize ||
		    poff + psize > tpk_sizes[pchunk]) { invalid++; continue; }   /* size0 refused */
		const int first = repatch_name_find(names, n_names, name);
		/* DLC tahap A: patch-only allowlist dikumpulkan, plus
		 * nama yang ada di filename base tetapi slot base-nya
		 * menunjuk Chunk yang tidak ada di base (FreeCos70+
		 * 190 + hr85-94 20 -> Chunk16 absen; kandidat overlay
		 * atas slot itu selalu refused no-bin). Yang kedua
		 * diregistrasi sebagai pengganti nilai entri base di
		 * filename gabungan, bukan nama duplikat. Slot base
		 * size0 dengan bin ada TIDAK termasuk scope 358.
		 * OFF = unavailable/refused persis v188. */
		int dlc_replace = 0;
		if (first >= 0 && repatch_dlc_built_on &&
		    repatch_dlc_category(name) != REPATCH_DLC_NONE) {
			static int base_bin_have[256];
			static char base_bin_root[1200];
			if (strcmp(base_bin_root, fs_root)) {
				for (int q = 0; q < 256; q++) base_bin_have[q] = -1;
				snprintf(base_bin_root, sizeof base_bin_root,
				         "%s", fs_root);
			}
			int any_bin = 0;
			for (int k = first; k < n_names &&
			     !strcasecmp(names[k].name, name); k++) {
				const int bc = names[k].chunk;
				if (bc < 0 || bc > 255) continue;
				if (base_bin_have[bc] < 0) {
					char bp2[1200]; struct stat bst;
					snprintf(bp2, sizeof bp2,
					         "%s/app0/tpk/Chunk%02d.bin",
					         fs_root, bc);
					base_bin_have[bc] =
						!stat(bp2, &bst) && S_ISREG(bst.st_mode);
				}
				if (base_bin_have[bc]) any_bin = 1;
			}
			/* mod pengguna ON untuk path ini: vc211 path
			 * karakter DLC/gate (Yoruichi->Ryofu 17 path,
			 * Miyabi+Kaos->Ui act_pl33/34) TIDAK membatalkan
			 * registrasi: entri patch tetap terkumpul,
			 * file mod menang atas slot patch file itu
			 * (kandidat overlay finalize). Di luar itu
			 * (CE0002/FreeCos Wedding dsb) aturan lama:
			 * mod menang, entri patch tidak terkumpul.
			 * Kandidat mod OFF tidak dihitung (v122 slot
			 * live-toggle saja; OFF = original, toggle ON
			 * memicu rescan+rebuild) dan file turunan
			 * dummy base dari mod universal tidak
			 * membatalkan/menang (vc210 Rin). */
			int user_has = 0;
			for (int q = 0; q < w->n_cand; q++) {
				if (w->cand[q].mod == update_mod ||
				    !mods->on[w->cand[q].mod] ||
				    strcasecmp(w->cand[q].internal, name))
					continue;
				if (repatch_dlc_dummy_user_file(
					    w->cand[q].path,
					    w->cand[q].file_size, name)) {
					fprintf(stderr, "repatch dlc-stagea: %s dari mod \"%s\" turunan dummy base ninjacos08_00 (mod universal, bukan pengganti karakter DLC): registrasi patch tetap jalan, file mod melayani jalur base saat DLC OFF\n",
					        name, mods->name[w->cand[q].mod]);
					continue;
				}
				user_has = 1;
				if (repatch_dlc_char_overlay_path(name))
					fprintf(stderr, "repatch dlc-stagea: %s disediakan mod pengguna \"%s\"; registrasi core patch tetap jalan, file mod menang file itu saja (vc211, roster tidak batal)\n",
					        name, mods->name[w->cand[q].mod]);
				else if (repatch_dlc_category(name) !=
				         REPATCH_DLC_NONE)
					fprintf(stderr, "repatch dlc-stagea: %s disediakan mod pengguna \"%s\"; entri patch tidak diregistrasi (grup atomik CE0002 batal bila ini path-nya)\n",
					        name, mods->name[w->cand[q].mod]);
			}
			/* CE0002 descriptor/AdvSpt: replace nilai entri
			 * base id6562/id6472 (Chunk00 present) ke patch
			 * Chunk27 hasil remap; selain itu replace hanya
			 * slot base Chunk absen (placeholder). Path
			 * karakter/gate: user_has tidak menghalangi. */
			dlc_replace = (!any_bin ||
			               repatch_dlc_ce0002_override(name) ||
			               repatch_dlc_char_override(name)) &&
			              (!user_has ||
			               repatch_dlc_char_overlay_path(name));
		}
		/* Alias slot id sama (tabel repatch_dlc_alias:
		 * param Ryofu vc206 + face/param Kan'u/Naraku/
		 * Kagura): nama patch absen di filename base,
		 * slot guest-nya entri base bernama alias
		 * placeholder Chunk absen. Replace nilai entri
		 * alias itu, BUKAN append ke id baru (append
		 * tidak dirujuk, Chunk16 dibuka). Slot alias
		 * absen/bukan placeholder = tetap terkumpul
		 * append lalu finalize membatalkan karakter itu
		 * atomik (fail-closed, bukan setengah jalan). */
		const char *dlc_replace_name = 0;
		const char *alias_base = first < 0 && repatch_dlc_built_on
			? repatch_dlc_alias_base(name) : 0;
		if (alias_base) {
			const int afirst = repatch_name_find(
				names, n_names, alias_base);
			if (afirst >= 0) {
				int any_bin = 0;
				for (int k = afirst; k < n_names &&
				     !strcasecmp(names[k].name, alias_base);
				     k++) {
					const int bc = names[k].chunk;
					char bp2[1200]; struct stat bst;
					if (bc < 0 || bc > 255 ||
					    snprintf(bp2, sizeof bp2,
					             "%s/app0/tpk/Chunk%02d.bin",
					             fs_root, bc) >=
					        (int)sizeof bp2 ||
					    (!stat(bp2, &bst) &&
					     S_ISREG(bst.st_mode)))
						any_bin = 1;
				}
				if (!any_bin) {
					dlc_replace = 1;
					dlc_replace_name = alias_base;
				}
			}
		}
		if (dlc_asset_exempt && first >= 0 && !dlc_replace) {
			base_skip++;   /* hr/canbadge punya slot base: asset-base */
			continue;
		}
		if (dlc_acc_fill && first < 0) { base_skip++; continue; }
		if (first < 0 || dlc_replace) {
			const int cat = repatch_dlc_built_on
				? repatch_dlc_category(name) : REPATCH_DLC_NONE;
			if (cat == REPATCH_DLC_NONE) { patch_only++; continue; }
			if (repatch_dlc_char_cat(cat) ||
			    cat == REPATCH_DLC_CE0002) {
				/* vc211: mod pengguna ON atas nama
				 * karakter patch-only/alias (pl31_param1
				 * Yoruichi) menang file itu saja,
				 * registrasi core tetap terkumpul;
				 * CE0002 tetap batal atomik seperti lama.
				 * Kandidat OFF dan file turunan dummy
				 * universal tidak membatalkan/menang. */
				int user_has = 0;
				for (int q = 0; q < w->n_cand; q++) {
					if (w->cand[q].mod == update_mod ||
					    !mods->on[w->cand[q].mod] ||
					    (strcasecmp(w->cand[q].internal, name) &&
					     !(dlc_replace_name &&
					       !strcasecmp(w->cand[q].internal,
					                   dlc_replace_name))))
						continue;
					if (repatch_dlc_dummy_user_file(
						    w->cand[q].path,
						    w->cand[q].file_size,
						    w->cand[q].internal))
						continue;
					user_has = 1;
				}
				/* patch-only (sp002/sp003): tidak ada slot
				 * base, jadi file mod pengguna tidak jadi
				 * kandidat walk; cek file-nya langsung.
				 * Alias id-sama: nama patch + nama slot
				 * base dua-duanya dicek. */
				for (int q = 0; q < mods->n && !user_has; q++) {
					if (q == update_mod || !mods->on[q]) continue;
					for (int a = 0; a < 2 && !user_has; a++) {
						const char *want = a
							? dlc_replace_name : name;
						if (!want) continue;
						char up[1200]; struct stat ust;
						if (snprintf(up, sizeof up,
						             "%s/repatch/%s/%s",
						             fs_root, mods->name[q],
						             want) <
						        (int)sizeof up &&
						    !stat(up, &ust) &&
						    S_ISREG(ust.st_mode) &&
						    !repatch_dlc_dummy_user_file(
							    up,
							    (uint64_t)ust.st_size,
							    want))
							user_has = 1;
					}
				}
				if (user_has &&
				    cat == REPATCH_DLC_CE0002) {
					base_skip++;
					fprintf(stderr, "repatch dlc-ce0002: %s disediakan mod pengguna; registrasi CE0002 dibatalkan (atomik/all-or-none)\n",
					        name);
					continue;
				}
				if (user_has)
					fprintf(stderr, "repatch dlc-stagea: %s disediakan mod pengguna; registrasi core patch tetap jalan, file mod menang file itu saja (vc211, roster tidak batal)\n",
					        name);
			}
			int dup = 0;
			for (int q = 0; q < repatch_dlc_n; q++)
				if (!strcasecmp(repatch_dlc_entries[q].name, name)) { dup = 1; break; }
			if (dup) { dlc_dup++; continue; }
			if (repatch_dlc_n == dlc_cap) {
				const int cap = dlc_cap ? dlc_cap * 2 : 64;
				RepatchDlcEntry *r = realloc(repatch_dlc_entries,
				                             (size_t)cap * sizeof *r);
				if (!r) { patch_only++; continue; }
				repatch_dlc_entries = r; dlc_cap = cap;
			}
			RepatchDlcEntry *de = &repatch_dlc_entries[repatch_dlc_n];
			de->name = strdup(name);
			if (!de->name) { patch_only++; continue; }
			de->chunk = pchunk; de->index = pindex; de->cat = cat;
			de->keep = 1; de->replace = dlc_replace;
			de->replace_name = dlc_replace_name;
			de->size = psize; de->src_off = poff;
			de->flag = val & 0xff;
			repatch_dlc_n++; dlc_collected[cat]++;
			continue;
		}
		snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.tpk", fs_root, pchunk);
		for (int k = first; k < n_names && !strcasecmp(names[k].name, name); k++) {
			int dup = 0;
			for (int q = 0; q < w->n_cand; q++)
				if (w->cand[q].mod == update_mod &&
				    w->cand[q].chunk == names[k].chunk &&
				    w->cand[q].index == names[k].index) { dup = 1; break; }
			if (dup) { loose_dup++; continue; }
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(w->cand, (size_t)cap * sizeof *c);
				if (!c) { invalid++; continue; }
				w->cand = c; w->cap_cand = cap;
			}
			RepatchChunkCand *c = &w->cand[w->n_cand];
			c->mod = update_mod; c->chunk = names[k].chunk;
			c->index = names[k].index; c->file_size = psize;
			c->src_off = poff; c->dynamic = 0; c->patch_entry = 1; c->acc_fill = dlc_acc_fill; c->delta_synth = c->shirt_eligible = c->break_eligible = 0;
			c->path = strdup(p); c->internal = strdup(names[k].name);
			if (!c->path || !c->internal) {
				free(c->path); free(c->internal); invalid++; continue;
			}
			w->n_cand++; candidates++;
			if (dlc_acc_fill) acc_fill++;
		}
	}
	for (int i = 0; i < 256; i++) free(bins[i]);
	free(d);
	fprintf(stderr, "repatch patch-as-overlay: patch filename %u entries -> %d candidate(s) over base slots (00-update last, user mods win), %d patch-only unavailable (no base slot, not registered), %d sound/ files excluded (base coherent), %d action/id-ui/arcade/table base-coherent excluded (v170), %d invalid/skipped (incl. size0), %d loose-file duplicate(s); base filename.bin/Chunk effective%s\n",
	        count, candidates, patch_only, sound_skip, base_skip, invalid, loose_dup,
	        repatch_dlc_built_on ? ", DLC tahap A ON (allowlist di bawah)"
	                             : ", patch Chunk never served whole-file (DLC tahap A OFF=v188)");
	if (repatch_dlc_built_on)
		fprintf(stderr, "repatch dlc-stagea: terkumpul patch-only FreeCos=%d Swim/Bura=%d canbadge=%d hr85-94=%d ayame=%d ryofu=%d sonsaku=%d ayane=%d rin=%d daidoji=%d kanu=%d naraku=%d kagura=%d ce0002=%d total=%d dup-skip=%d acc-fill-size0=%d (audit HP 190/110/38/20=358 + Ayame 20 + Ryofu 18 + Sonsaku 18 + Ayane 18 + Rin 20 + Daidoji 20 + Kan'u 18 + Naraku 18+gate6 + Kagura 16+gate8 + CE0002 4; validasi berikutnya)\n",
		        dlc_collected[REPATCH_DLC_FREECOS],
		        dlc_collected[REPATCH_DLC_SWIMBURA],
		        dlc_collected[REPATCH_DLC_CANBADGE],
		        dlc_collected[REPATCH_DLC_HR],
		        dlc_collected[REPATCH_DLC_AYAME],
		        dlc_collected[REPATCH_DLC_RYOFU],
		        dlc_collected[REPATCH_DLC_SONSAKU],
		        dlc_collected[REPATCH_DLC_AYANE],
		        dlc_collected[REPATCH_DLC_RIN],
		        dlc_collected[REPATCH_DLC_DAIDOJI],
		        dlc_collected[REPATCH_DLC_KANU],
		        dlc_collected[REPATCH_DLC_NARAKU],
		        dlc_collected[REPATCH_DLC_KAGURA],
		        dlc_collected[REPATCH_DLC_CE0002],
		        repatch_dlc_n, dlc_dup, acc_fill);
}
/* ---- v182 delta runtime_patch: CAT/TMD surgery for the two narrow transforms ----
 * Mirrors the proven offline recipes byte-for-byte where they exist:
 * mod-uzaki-shirt/build_uzaki_shirt.py (uzaki_cat) and
 * mod-break-off-universal/build_break_off.py (retag_cat). Every parse is
 * bounds-checked with hard caps; any failure returns 0 and the caller
 * serves the winner/original bytes with a log line (never a crash, never
 * a truncated CAT). No game data is embedded: the shirt donor geometry
 * comes from the user's own FreeCos31_03 CAT, only the repainted shirt
 * textures ride in the mod zip payload. */
typedef struct { uint8_t *p; size_t len, cap; } RtBuf;
static int rt_buf_reserve(RtBuf *b, size_t need) {
	if (need <= b->cap) return 1;
	size_t cap = b->cap ? b->cap : 256;
	while (cap < need) { if (cap > (size_t)64 << 20) return 0; cap *= 2; }
	uint8_t *p = realloc(b->p, cap); if (!p) return 0;
	b->p = p; b->cap = cap; return 1;
}
static int rt_buf_append(RtBuf *b, const void *data, size_t len) {
	if (!rt_buf_reserve(b, b->len + len)) return 0;
	if (len) memcpy(b->p + b->len, data, len);
	b->len += len; return 1;
}
static int rt_buf_zero(RtBuf *b, size_t len) {
	if (!rt_buf_reserve(b, b->len + len)) return 0;
	memset(b->p + b->len, 0, len); b->len += len; return 1;
}
static int rt_buf_set(RtBuf *b, const void *data, size_t len) { b->len = 0; return rt_buf_append(b, data, len); }
static void rt_buf_free(RtBuf *b) { free(b->p); b->p = 0; b->len = b->cap = 0; }
static uint16_t rt_rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void rt_wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void rt_wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static float rt_rdf32(const uint8_t *p) { float f; const uint32_t v = repatch_rd32(p); memcpy(&f, &v, 4); return f; }
static void rt_wrf32(uint8_t *p, float f) { uint32_t v; memcpy(&v, &f, 4); rt_wr32(p, v); }
static uint32_t rt_crc32(const uint8_t *p, size_t len) {   /* zlib crc32, for the payload blobs */
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; i++) {
		crc ^= p[i];
		for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1));
	}
	return crc ^ 0xFFFFFFFFu;
}
static uint32_t rt_tam_crc32(const char *name) {   /* Tamsoft name hash (senran_cat.tam_crc32) */
	uint32_t h = (uint32_t)strlen(name);
	for (const uint8_t *p = (const uint8_t *)name; *p; p++) {
		uint32_t c = (uint32_t)(*p ^ (h & 0xFF));
		for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1));
		h = (h >> 8) ^ c;
	}
	return h;
}

/* CAT container tree (senran_cat.parse_cat/repack_cat, caps added) */
typedef struct RtCatNode {
	int flags, type, count, is_leaf;
	uint8_t *leaf; size_t leaf_len;
	struct RtCatNode **kids;
} RtCatNode;
static void rt_cat_free(RtCatNode *n) {
	if (!n) return;
	for (int i = 0; i < n->count; i++) rt_cat_free(n->kids ? n->kids[i] : 0);
	free(n->kids); free(n->leaf); free(n);
}
static int rt_cat_plausible(const uint8_t *d, size_t len, size_t off, size_t size) {
	if (size < 28 || off > len || size > len - off) return 0;
	const uint32_t flags = repatch_rd32(d + off), count = repatch_rd32(d + off + 4), typ = repatch_rd32(d + off + 8);
	if (flags > 1 || count < 1 || count > 256 || typ > 16) return 0;
	size_t hdr;
	if (flags == 1) { hdr = 12 + 16 * (size_t)count; if (hdr > 64) return 0; }   /* repack header must fit its 64 bytes */
	else {
		if (repatch_rd32(d + off + 12) != 64 || repatch_rd32(d + off + 16) != 0) return 0;
		hdr = 20 + 8 * (size_t)count; if (hdr > 64) return 0;
	}
	for (uint32_t i = 0; i < count; i++) {
		const size_t o = repatch_rd32(d + off + (flags == 1 ? 12 : 20) + 4 * i);
		const size_t s = repatch_rd32(d + off + (flags == 1 ? 12 : 20) + 4 * count + 4 * i);
		if (!o || o >= size || !s || s > size - o || o % 64) return 0;
	}
	return 1;
}
static RtCatNode *rt_cat_parse_rec(const uint8_t *d, size_t len, size_t off, size_t size, int depth, int *budget) {
	if (depth > 16 || --*budget < 0 || !rt_cat_plausible(d, len, off, size)) return 0;
	RtCatNode *n = calloc(1, sizeof *n); if (!n) return 0;
	n->flags = (int)repatch_rd32(d + off); n->count = (int)repatch_rd32(d + off + 4); n->type = (int)repatch_rd32(d + off + 8);
	n->kids = calloc((size_t)n->count, sizeof *n->kids);
	if (!n->kids) { free(n); return 0; }
	for (int i = 0; i < n->count; i++) {
		const size_t o = repatch_rd32(d + off + (n->flags == 1 ? 12 : 20) + 4 * i);
		const size_t s = repatch_rd32(d + off + (n->flags == 1 ? 12 : 20) + 4 * n->count + 4 * i);
		if (rt_cat_plausible(d, len, off + o, s)) {
			n->kids[i] = rt_cat_parse_rec(d, len, off + o, s, depth + 1, budget);
			if (!n->kids[i]) { rt_cat_free(n); return 0; }
			/* declared type/subcount of a typed parent must match (senran_cat) */
			if (n->flags == 1) {
				const uint32_t dt = repatch_rd32(d + off + 12 + 8 * n->count + 4 * i);
				const uint32_t ds = repatch_rd32(d + off + 12 + 12 * n->count + 4 * i);
				if ((int)dt != n->kids[i]->type || (int)ds != n->kids[i]->count) { rt_cat_free(n); return 0; }
			}
		} else {
			RtCatNode *leaf = calloc(1, sizeof *leaf); if (!leaf) { rt_cat_free(n); return 0; }
			leaf->is_leaf = 1; leaf->leaf_len = s; leaf->leaf = malloc(s ? s : 1);
			if (!leaf->leaf) { free(leaf); rt_cat_free(n); return 0; }
			memcpy(leaf->leaf, d + off + o, s);
			n->kids[i] = leaf;
			if (--*budget < 0) { rt_cat_free(n); return 0; }
		}
	}
	return n;
}
static RtCatNode *rt_cat_parse(const uint8_t *d, size_t len) {
	int budget = 512;
	return rt_cat_parse_rec(d, len, 0, len, 0, &budget);
}
static int rt_cat_build_rec(const RtCatNode *n, RtBuf *out) {
	if (n->is_leaf) return rt_buf_append(out, n->leaf, n->leaf_len);
	RtBuf payloads[256]; size_t offsets[256]; int ok = 0;
	for (int i = 0; i < n->count; i++) { payloads[i].p = 0; payloads[i].len = payloads[i].cap = 0; }
	size_t pos = 64;
	for (int i = 0; i < n->count; i++) {
		if (!rt_cat_build_rec(n->kids[i], &payloads[i])) goto done;
		offsets[i] = pos;
		pos += (payloads[i].len + 63) & ~(size_t)63;
	}
	if (!rt_buf_zero(out, pos)) goto done;
	rt_wr32(out->p, (uint32_t)n->flags); rt_wr32(out->p + 4, (uint32_t)n->count); rt_wr32(out->p + 8, (uint32_t)n->type);
	if (n->flags == 1) {
		for (int i = 0; i < n->count; i++) {
			rt_wr32(out->p + 12 + 4 * i, (uint32_t)offsets[i]);
			rt_wr32(out->p + 12 + 4 * n->count + 4 * i, (uint32_t)payloads[i].len);
			rt_wr32(out->p + 12 + 8 * n->count + 4 * i, n->kids[i]->is_leaf ? 0 : (uint32_t)n->kids[i]->type);
			rt_wr32(out->p + 12 + 12 * n->count + 4 * i, n->kids[i]->is_leaf ? 0 : (uint32_t)n->kids[i]->count);
		}
	} else {
		rt_wr32(out->p + 12, 64); rt_wr32(out->p + 16, 0);
		for (int i = 0; i < n->count; i++) {
			rt_wr32(out->p + 20 + 4 * i, (uint32_t)offsets[i]);
			rt_wr32(out->p + 20 + 4 * n->count + 4 * i, (uint32_t)payloads[i].len);
		}
	}
	for (int i = 0; i < n->count; i++)
		if (payloads[i].len) memcpy(out->p + offsets[i], payloads[i].p, payloads[i].len);
	ok = 1;
done:
	for (int i = 0; i < n->count; i++) rt_buf_free(&payloads[i]);
	return ok;
}
static int rt_cat_leaves_rec(RtCatNode *n, RtCatNode **out, int cap, int *count) {
	if (n->is_leaf) {
		if (*count >= cap) return 0;
		out[(*count)++] = n; return 1;
	}
	for (int i = 0; i < n->count; i++) if (!rt_cat_leaves_rec(n->kids[i], out, cap, count)) return 0;
	return 1;
}

/* TMD0 v0x201 sections (senran_cat.parse_tmd/repack_tmd, caps added) */
enum { RT_SEC_MODELS, RT_SEC_ENTRIES, RT_SEC_MATERIALS, RT_SEC_PARAMS, RT_SEC_NAMES,
       RT_SEC_TRANS, RT_SEC_SUBMESHES, RT_SEC_TRIANGLES, RT_SEC_TEXTURES, RT_SEC_MATTEX,
       RT_SEC_VERTICES, RT_SEC_INDEX_TABLES, RT_SEC_TABLE_INDICES, RT_SEC_BONE_MATRICES,
       RT_SEC_BONE_HIER, RT_SEC_N };
static const int rt_sec_hdr_off[RT_SEC_N] = {40, 52, 56, 60, 64, 68, 72, 76, 80, 88, 92, 160, 164, 168, 172};
static const int rt_sec_cnt_off[RT_SEC_N] = {104, 116, 120, 124, 128, 132, 136, 140, 144, 152, 156, 176, 180, 184, 184};
/* python _tmd_sections dict insertion order, for stable layout ties */
static const int rt_sec_order[RT_SEC_N] = {RT_SEC_MODELS, RT_SEC_ENTRIES, RT_SEC_MATERIALS, RT_SEC_PARAMS,
	RT_SEC_NAMES, RT_SEC_TRANS, RT_SEC_INDEX_TABLES, RT_SEC_TABLE_INDICES, RT_SEC_SUBMESHES,
	RT_SEC_TRIANGLES, RT_SEC_TEXTURES, RT_SEC_MATTEX, RT_SEC_BONE_MATRICES, RT_SEC_BONE_HIER, RT_SEC_VERTICES};
typedef struct {
	uint8_t hdr[192];
	RtBuf sec[RT_SEC_N];
	uint32_t orig_off[RT_SEC_N];
	int tex_rec, mattex_rec, stride, model_flags;
} RtTmd;
static int rt_tmd_rec(const RtTmd *t, int sec) {
	switch (sec) {
	case RT_SEC_MODELS: return 44; case RT_SEC_ENTRIES: return 2; case RT_SEC_MATERIALS: return 20;
	case RT_SEC_PARAMS: return 8; case RT_SEC_TRANS: return 8; case RT_SEC_SUBMESHES: return 8;
	case RT_SEC_TRIANGLES: return 6; case RT_SEC_TEXTURES: return t->tex_rec;
	case RT_SEC_MATTEX: return t->mattex_rec; case RT_SEC_VERTICES: return t->stride;
	case RT_SEC_INDEX_TABLES: return 8; case RT_SEC_BONE_MATRICES: return 64;
	case RT_SEC_BONE_HIER: return 24; default: return 1;   /* names, table_indices */
	}
}
static int rt_tmd_count(const RtTmd *t, int sec) { return (int)(t->sec[sec].len / (size_t)rt_tmd_rec(t, sec)); }
static void rt_tmd_free(RtTmd *t) { for (int i = 0; i < RT_SEC_N; i++) rt_buf_free(&t->sec[i]); }
static int rt_vertex_stride(int flags) {
	int s = 0;
	if (flags & 0x0002) s += 12;
	if (flags & 0x0400) s += 8;
	if (flags & 0x0004) s += 4;
	if (flags & 0x0080) s += 4;
	if (flags & 0x0010) s += 4;
	if (flags & 0x0020) s += 4;
	return s;
}
static int rt_tmd_parse(const uint8_t *d, size_t len, RtTmd *t) {
	memset(t, 0, sizeof *t);
	if (len < 192 || memcmp(d, "tmd0", 4)) return 0;
	t->model_flags = rt_rd16(d + 6);
	if (rt_rd16(d + 10) != 0x201) return 0;   /* version */
	t->stride = rt_vertex_stride(t->model_flags);
	/* costume layout the recipes assume: pos+skin+normal+color+uv0 (+uv1 on H) */
	if ((t->model_flags & 0x0496) != 0x0496 || (t->stride != 32 && t->stride != 36)
	    || ((t->stride == 36) != ((t->model_flags & 0x0020) != 0))) return 0;
	memcpy(t->hdr, d, 192);
	uint32_t offs[RT_SEC_N], cnts[RT_SEC_N];
	for (int i = 0; i < RT_SEC_N; i++) {
		offs[i] = repatch_rd32(d + rt_sec_hdr_off[i]);
		cnts[i] = repatch_rd32(d + rt_sec_cnt_off[i]);
		t->orig_off[i] = offs[i];
	}
	static const uint32_t caps[RT_SEC_N] = {1024, 16384, 1024, 8192, 65536, 8192, 4096,
		262144, 1024, 1024, 65536, 4096, 65536, 4096, 4096};
	for (int i = 0; i < RT_SEC_N; i++) if (cnts[i] > caps[i]) return 0;
	/* texture/material-texture record size: 12 (costume) vs 16, by section span */
	for (int s = 0; s < 2; s++) {
		const int sec = s ? RT_SEC_MATTEX : RT_SEC_TEXTURES;
		int rec = 16;
		if (cnts[sec] && offs[sec]) {
			size_t later = len;
			for (int i = 0; i < RT_SEC_N; i++)
				if (offs[i] > offs[sec] && offs[i] < later) later = offs[i];
			if (later - offs[sec] < 16 * (size_t)cnts[sec]) rec = 12;
		}
		if (s) t->mattex_rec = rec; else t->tex_rec = rec;
	}
	for (int i = 0; i < RT_SEC_N; i++) {
		const size_t size = (size_t)cnts[i] * (size_t)rt_tmd_rec(t, i);
		if (!size) continue;
		if (!offs[i] || offs[i] > len || size > len - offs[i]) { rt_tmd_free(t); return 0; }
		if (!rt_buf_set(&t->sec[i], d + offs[i], size)) { rt_tmd_free(t); return 0; }
	}
	/* vertex section ends exactly at the TMD end (senran_cat) */
	if ((size_t)offs[RT_SEC_VERTICES] + t->sec[RT_SEC_VERTICES].len != len) { rt_tmd_free(t); return 0; }
	/* no two nonempty sections overlap */
	for (int i = 0; i < RT_SEC_N; i++) for (int j = i + 1; j < RT_SEC_N; j++) {
		if (!t->sec[i].len || !t->sec[j].len) continue;
		if (offs[i] < offs[j] + t->sec[j].len && offs[j] < offs[i] + t->sec[i].len) { rt_tmd_free(t); return 0; }
	}
	/* index tables and their indices come as a pair */
	if ((cnts[RT_SEC_INDEX_TABLES] == 0) != (cnts[RT_SEC_TABLE_INDICES] == 0)) { rt_tmd_free(t); return 0; }
	return 1;
}
static int rt_tmd_build(RtTmd *t, RtBuf *out) {
	int order[RT_SEC_N], n = 0;
	for (int k = 0; k < RT_SEC_N; k++) {
		const int sec = rt_sec_order[k];
		if (t->sec[sec].len) order[n++] = sec;
	}
	for (int i = 1; i < n; i++) {   /* stable sort by original offset */
		const int sec = order[i]; int j = i - 1;
		while (j >= 0 && t->orig_off[order[j]] > t->orig_off[sec]) { order[j + 1] = order[j]; j--; }
		order[j + 1] = sec;
	}
	size_t new_off[RT_SEC_N] = {0}, pos = 192;
	for (int i = 0; i < n; i++) {
		const int sec = order[i];
		if (sec != RT_SEC_TABLE_INDICES) pos = (pos + 15) & ~(size_t)15;
		new_off[sec] = pos; pos += t->sec[sec].len;
	}
	if (!rt_buf_zero(out, pos)) return 0;
	memcpy(out->p, t->hdr, 192);
	for (int i = 0; i < RT_SEC_N; i++) {
		const size_t off = t->sec[i].len ? new_off[i]
			: (t->orig_off[i] < pos ? t->orig_off[i] : pos);
		rt_wr32(out->p + rt_sec_hdr_off[i], (uint32_t)off);
		if (t->sec[i].len) memcpy(out->p + new_off[i], t->sec[i].p, t->sec[i].len);
	}
	for (int i = 0; i < RT_SEC_N; i++) {
		if (t->sec[i].len % (size_t)rt_tmd_rec(t, i)) return 0;
		rt_wr32(out->p + rt_sec_cnt_off[i], (uint32_t)rt_tmd_count(t, i));
	}
	rt_wr32(out->p + 188, (uint32_t)rt_tmd_count(t, RT_SEC_BONE_HIER));   /* bones_total */
	return 1;
}
/* model record fields */
static uint8_t *rt_model(RtTmd *t, int mi) { return t->sec[RT_SEC_MODELS].p + 44 * mi; }
#define RT_MAX_TAGS 32
typedef struct { char tag[RT_MAX_TAGS][24]; int n; } RtTags;
static int rt_tags_of(RtTmd *t, int mi, RtTags *out) {
	out->n = 0;
	const int32_t noff = (int32_t)repatch_rd32(rt_model(t, mi) + 32);
	if (noff < 0) return 1;
	if ((size_t)noff >= t->sec[RT_SEC_NAMES].len) return 0;
	const char *s = (const char *)t->sec[RT_SEC_NAMES].p + noff;
	const size_t max = t->sec[RT_SEC_NAMES].len - (size_t)noff;
	size_t len = 0;
	while (len < max && s[len]) {
		if (s[len] < 0x20 || s[len] > 0x7E) return 0;
		len++;
	}
	if (len >= max) return 0;   /* unterminated */
	size_t i = 0;
	while (i < len) {
		while (i < len && s[i] == ' ') i++;
		if (i >= len) break;
		size_t j = i;
		while (j < len && s[j] != ' ') j++;
		if (out->n >= RT_MAX_TAGS || j - i >= sizeof out->tag[0]) return 0;
		memcpy(out->tag[out->n], s + i, j - i); out->tag[out->n][j - i] = 0; out->n++;
		i = j;
	}
	return 1;
}
static int rt_tags_has(const RtTags *t, const char *tag) {
	for (int i = 0; i < t->n; i++) if (!strcmp(t->tag[i], tag)) return 1;
	return 0;
}
static int rt_tags_add(RtTags *t, const char *tag) {
	if (rt_tags_has(t, tag)) return 1;
	if (t->n >= RT_MAX_TAGS) return 0;
	snprintf(t->tag[t->n++], sizeof t->tag[0], "%s", tag);
	return 1;
}
static int rt_tags_push(RtTags *t, const char *tag) {
	if (t->n >= RT_MAX_TAGS) return 0;
	snprintf(t->tag[t->n++], sizeof t->tag[0], "%s", tag);
	return 1;
}
static const char *rt_bust_of(const RtTags *t) {
	if (rt_tags_has(t, "BAKU")) return "BAKU";
	if (rt_tags_has(t, "HIN")) return "HIN";
	return 0;
}
/* rebuild the names section from per-model tags, updating name_offsets */
static int rt_tmd_set_names(RtTmd *t, RtTags *tags, int n_models) {
	RtBuf names = {0, 0, 0};
	for (int mi = 0; mi < n_models; mi++) {
		rt_wr32(rt_model(t, mi) + 32, (uint32_t)names.len);
		for (int i = 0; i < tags[mi].n; i++) {
			if (i && !rt_buf_append(&names, " ", 1)) { rt_buf_free(&names); return 0; }
			if (!rt_buf_append(&names, tags[mi].tag[i], strlen(tags[mi].tag[i]))) { rt_buf_free(&names); return 0; }
		}
		if (!rt_buf_append(&names, "", 1)) { rt_buf_free(&names); return 0; }
	}
	rt_buf_free(&t->sec[RT_SEC_NAMES]);
	t->sec[RT_SEC_NAMES] = names;
	return 1;
}
/* draws of one model: (material, material_type, submesh, table) in entry order */
#define RT_MAX_DRAWS 256
typedef struct { int mat, mtype, sub, table, src; } RtDraw;   /* src: 0 target, 1 donor, 2 dummy */
static int rt_model_draws(RtTmd *t, int mi, RtDraw *out, int *n_out) {
	const uint8_t *m = rt_model(t, mi);
	const int start = (int)repatch_rd32(m + 28), count = rt_rd16(m + 24);
	if (start < 0 || count < 0 || start + count > rt_tmd_count(t, RT_SEC_ENTRIES)) return 0;
	int mat = -1, mtype = 0, table = -1, n = 0;
	for (int i = 0; i < count; i++) {
		const uint8_t *e = t->sec[RT_SEC_ENTRIES].p + 2 * (start + i);
		const int idx = e[0], typ = e[1];
		if (typ == 96 || typ == 80) {
			if (idx >= rt_tmd_count(t, RT_SEC_MATERIALS)) return 0;
			mat = idx; mtype = typ;
		} else if (typ == 64) {
			if (idx >= rt_tmd_count(t, RT_SEC_INDEX_TABLES)) return 0;
			table = idx;
		} else if (typ == 48) {
			if (idx >= rt_tmd_count(t, RT_SEC_SUBMESHES) || mat < 0 || table < 0) return 0;
			if (n >= RT_MAX_DRAWS) return 0;
			out[n].mat = mat; out[n].mtype = mtype; out[n].sub = idx; out[n].table = table; out[n].src = 0; n++;
		} else if (typ != 16) return 0;
	}
	*n_out = n;
	return 1;
}
static uint32_t rt_sub_tris(RtTmd *t, int sub) {
	return repatch_rd32(t->sec[RT_SEC_SUBMESHES].p + 8 * sub);
}
/* texture names from the CAT name-list leaves, in walk order */
#define RT_MAX_TEXNAMES 256
typedef struct { char name[RT_MAX_TEXNAMES][64]; int n; } RtTexNames;
static int rt_leaf_names(const RtCatNode *leaf, char (*out)[64], int cap, int *n_out) {
	/* a name list is ASCII "name,\r\n" repeated (senran_cat CatLeaf.names) */
	const uint8_t *d = leaf->leaf; const size_t len = leaf->leaf_len;
	int has_sep = 0;
	for (size_t i = 0; i + 2 < len; i++) if (d[i] == ',' && d[i + 1] == '\r' && d[i + 2] == '\n') has_sep = 1;
	if (!has_sep) { *n_out = 0; return 1; }
	for (size_t i = 0; i < len; i++) if (d[i] >= 0x80) { *n_out = 0; return 1; }
	int n = 0; size_t i = 0;
	while (i < len) {
		size_t j = i;
		while (j + 2 < len && !(d[j] == ',' && d[j + 1] == '\r' && d[j + 2] == '\n')) j++;
		if (j + 2 >= len && !(j + 2 < len)) {   /* trailing chunk without separator */
			if (j > i) {
				if (n >= cap || j - i >= 64) return 0;
				memcpy(out[n], d + i, j - i); out[n][j - i] = 0; n++;
			}
			break;
		}
		if (j > i) {
			if (n >= cap || j - i >= 64) return 0;
			memcpy(out[n], d + i, j - i); out[n][j - i] = 0; n++;
		}
		i = j + 3;
	}
	*n_out = n;
	return 1;
}
static int rt_tex_names_of(RtCatNode **leaves, int n_leaves, RtTexNames *out) {
	out->n = 0;
	for (int i = 0; i < n_leaves; i++) {
		int got = 0;
		if (!rt_leaf_names(leaves[i], out->name + out->n, RT_MAX_TEXNAMES - out->n, &got)) return 0;
		out->n += got;
	}
	return 1;
}
static void rt_tex_of(RtTmd *t, RtTexNames *names, int mat, char *out, size_t cap) {
	out[0] = 0;
	if (mat < 0 || mat >= rt_tmd_count(t, RT_SEC_MATERIALS)) return;
	const uint8_t *m = t->sec[RT_SEC_MATERIALS].p + 20 * mat;
	if (!rt_rd16(m + 10)) return;   /* texture_count */
	const int ts = rt_rd16(m + 8);
	if (ts >= rt_tmd_count(t, RT_SEC_MATTEX)) return;
	const uint32_t h = repatch_rd32(t->sec[RT_SEC_MATTEX].p + t->mattex_rec * ts);
	for (int i = 0; i < names->n; i++)
		if (rt_tam_crc32(names->name[i]) == h) { snprintf(out, cap, "%s", names->name[i]); return; }
	snprintf(out, cap, "hash%08x", h);
}
static int rt_is_clothes(RtTmd *t, RtTexNames *names, int mi) {
	RtDraw draws[RT_MAX_DRAWS]; int n;
	if (!rt_model_draws(t, mi, draws, &n) || !n) return 0;
	for (int i = 0; i < n; i++) {
		char tex[64]; rt_tex_of(t, names, draws[i].mat, tex, sizeof tex);
		if (!strncmp(tex, "skin00", 6) || !strncmp(tex, "bura", 4)) return 0;
	}
	return 1;
}
/* GXT: append one texture (record copied from the donor's), repack canonically */
static int rt_gxt_append(RtCatNode *leaf, const uint8_t *donor_rec,
                         const uint8_t *data, size_t data_len) {
	const uint8_t *d = leaf->leaf; const size_t len = leaf->leaf_len;
	if (len < 32 || memcmp(d, "GXT\0", 4)) return 0;
	const uint32_t count = repatch_rd32(d + 8);
	if (count > 1024 || 32 + 32 * (size_t)count > len) return 0;
	RtBuf out = {0, 0, 0};
	const size_t data_off = 32 + 32 * (size_t)(count + 1);
	if (!rt_buf_zero(&out, data_off)) return 0;
	memcpy(out.p, d, 32);
	rt_wr32(out.p + 8, count + 1);
	rt_wr32(out.p + 12, (uint32_t)data_off);
	size_t pos = data_off;
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t *r = d + 32 + 32 * i;
		const size_t off = repatch_rd32(r), size = repatch_rd32(r + 4);
		if (off > len || size > len - off) { rt_buf_free(&out); return 0; }
		memcpy(out.p + 32 + 32 * i, r, 32);
		rt_wr32(out.p + 32 + 32 * i, (uint32_t)pos);
		if (!rt_buf_append(&out, d + off, size)) { rt_buf_free(&out); return 0; }
		pos += size;
	}
	memcpy(out.p + 32 + 32 * count, donor_rec, 32);
	rt_wr32(out.p + 32 + 32 * count, (uint32_t)pos);
	rt_wr32(out.p + 32 + 32 * count + 4, (uint32_t)data_len);
	if (!rt_buf_append(&out, data, data_len)) { rt_buf_free(&out); return 0; }
	rt_wr32(out.p + 16, (uint32_t)(out.len - data_off));   /* dataSize */
	free(leaf->leaf); leaf->leaf = out.p; leaf->leaf_len = out.len;
	return 1;
}
static const uint8_t *rt_gxt_rec(const RtCatNode *leaf, int idx, uint32_t *size_out) {
	const uint8_t *d = leaf->leaf;
	if (leaf->leaf_len < 32 || memcmp(d, "GXT\0", 4)) return 0;
	const uint32_t count = repatch_rd32(d + 8);
	if (idx < 0 || (uint32_t)idx >= count || 32 + 32 * (size_t)count > leaf->leaf_len) return 0;
	if (size_out) *size_out = repatch_rd32(d + 32 + 32 * idx + 4);
	return d + 32 + 32 * idx;
}
/* structural validation of a rebuilt TMD (senran_cat.validate_tmd + grammar_relaxed) */
static int rt_tmd_validate(RtTmd *t) {
	uint32_t tri_sum = 0, run = 0;
	for (int i = 0; i < rt_tmd_count(t, RT_SEC_SUBMESHES); i++) {
		const uint8_t *s = t->sec[RT_SEC_SUBMESHES].p + 8 * i;
		if (repatch_rd32(s + 4) != run) return 0;
		run += repatch_rd32(s); tri_sum += repatch_rd32(s);
	}
	if (tri_sum != (uint32_t)rt_tmd_count(t, RT_SEC_TRIANGLES)) return 0;
	run = 0;
	for (int i = 0; i < rt_tmd_count(t, RT_SEC_INDEX_TABLES); i++) {
		const uint8_t *s = t->sec[RT_SEC_INDEX_TABLES].p + 8 * i;
		if (repatch_rd32(s + 4) != run || repatch_rd32(s) > 32) return 0;
		run += repatch_rd32(s);
	}
	if (run != t->sec[RT_SEC_TABLE_INDICES].len) return 0;
	const int bones = rt_tmd_count(t, RT_SEC_BONE_HIER);
	for (size_t i = 0; i < t->sec[RT_SEC_TABLE_INDICES].len; i++)
		if (t->sec[RT_SEC_TABLE_INDICES].p[i] >= bones) return 0;
	const int verts = rt_tmd_count(t, RT_SEC_VERTICES);
	for (int i = 0; i < rt_tmd_count(t, RT_SEC_TRIANGLES); i++)
		for (int k = 0; k < 3; k++)
			if (rt_rd16(t->sec[RT_SEC_TRIANGLES].p + 6 * i + 2 * k) >= verts) return 0;
	for (int i = 0; i < verts; i++) {
		const uint8_t *v = t->sec[RT_SEC_VERTICES].p + (size_t)t->stride * i;
		if (v[12] + v[13] + v[14] + v[15] != 255) return 0;
		if (v[16] >= 32 || v[17] >= 32 || v[18] >= 32 || v[19] >= 32) return 0;
	}
	for (int i = 0; i < bones; i++) {
		const int32_t parent = (int32_t)repatch_rd32(t->sec[RT_SEC_BONE_HIER].p + 24 * i + 16);
		if (parent < -1 || parent >= i) return 0;
	}
	for (int mi = 0; mi < rt_tmd_count(t, RT_SEC_MODELS); mi++) {
		RtDraw draws[RT_MAX_DRAWS]; int n;
		const uint8_t *m = rt_model(t, mi);
		const int start = (int)repatch_rd32(m + 28), count = rt_rd16(m + 24);
		if (!count || start + count > rt_tmd_count(t, RT_SEC_ENTRIES)) return 0;
		const uint8_t *last = t->sec[RT_SEC_ENTRIES].p + 2 * (start + count - 1);
		if (last[0] != 0 || last[1] != 16) return 0;
		if (!rt_model_draws(t, mi, draws, &n) || !n) return 0;
		for (int di = 0; di < n; di++) {
			const uint8_t *tab = t->sec[RT_SEC_INDEX_TABLES].p + 8 * draws[di].table;
			const uint32_t pcnt = repatch_rd32(tab);
			const uint8_t *sub = t->sec[RT_SEC_SUBMESHES].p + 8 * draws[di].sub;
			const uint32_t scnt = repatch_rd32(sub), sstart = repatch_rd32(sub + 4);
			if (sstart + scnt > (uint32_t)rt_tmd_count(t, RT_SEC_TRIANGLES)) return 0;
			for (uint32_t ti = 0; ti < scnt; ti++)
				for (int k = 0; k < 3; k++) {
					const int v = rt_rd16(t->sec[RT_SEC_TRIANGLES].p + 6 * (sstart + ti) + 2 * k);
					const uint8_t *vert = t->sec[RT_SEC_VERTICES].p + (size_t)t->stride * v;
					if (vert[16] >= pcnt || vert[17] >= pcnt || vert[18] >= pcnt || vert[19] >= pcnt) return 0;
				}
		}
	}
	return 1;
}
/* find the single tmd0 leaf + leaf list of a parsed CAT */
static int rt_cat_parts(RtCatNode *root, RtCatNode **leaves, int *n_leaves, RtCatNode **tmd_leaf) {
	int n = 0;
	if (!rt_cat_leaves_rec(root, leaves, 256, &n)) return 0;
	*n_leaves = n; *tmd_leaf = 0;
	for (int i = 0; i < n; i++)
		if (leaves[i]->leaf_len >= 4 && !memcmp(leaves[i]->leaf, "tmd0", 4)) {
			if (*tmd_leaf) return 0;
			*tmd_leaf = leaves[i];
		}
	return *tmd_leaf != 0;
}
/* Break Off: BRK0/BRK1/BRK2 membership := NTRL, everything else untouched.
 * Byte-equivalent to build_break_off.retag_cat. */
static int repatch_rt_breakoff(const uint8_t *in, size_t in_len, uint8_t **out, size_t *out_len, const char **why) {
	*out = 0; *out_len = 0; *why = "parse";
	RtCatNode *root = rt_cat_parse(in, in_len);
	if (!root) return 0;
	RtCatNode *leaves[256], *tmd_leaf; int n_leaves;
	RtTmd t; int have_tmd = 0, ok = 0;
	RtTags *tags = 0;
	RtBuf built = {0, 0, 0};
	if (!rt_cat_parts(root, leaves, &n_leaves, &tmd_leaf)) goto done;
	if (!rt_tmd_parse(tmd_leaf->leaf, tmd_leaf->leaf_len, &t)) goto done;
	have_tmd = 1;
	{
		const int models = rt_tmd_count(&t, RT_SEC_MODELS);
		tags = calloc((size_t)(models ? models : 1), sizeof *tags);
		if (!tags) goto done;
		for (int mi = 0; mi < models; mi++) {
			RtTags old;
			if (!rt_tags_of(&t, mi, &old)) goto done;
			int inserted = 0;
			for (int i = 0; i < old.n; i++) {
				if (!strcmp(old.tag[i], "BRK0") || !strcmp(old.tag[i], "BRK1") || !strcmp(old.tag[i], "BRK2")) continue;
				if (!rt_tags_push(&tags[mi], old.tag[i])) goto done;
				if (!inserted && !strcmp(old.tag[i], "NTRL")) {
					inserted = 1;
					if (!rt_tags_push(&tags[mi], "BRK0") || !rt_tags_push(&tags[mi], "BRK1")
					    || !rt_tags_push(&tags[mi], "BRK2")) goto done;
				}
			}
		}
		if (!rt_tmd_set_names(&t, tags, models)) goto done;
	}
	{
		RtBuf tmd = {0, 0, 0};
		if (!rt_tmd_build(&t, &tmd)) { rt_buf_free(&tmd); goto done; }
		free(tmd_leaf->leaf); tmd_leaf->leaf = tmd.p; tmd_leaf->leaf_len = tmd.len;
	}
	if (!rt_cat_build_rec(root, &built)) goto done;
	*out = built.p; *out_len = built.len; built.p = 0; ok = 1;
done:
	rt_buf_free(&built);
	free(tags);
	if (have_tmd) rt_tmd_free(&t);
	rt_cat_free(root);
	if (!ok && *why) *why = "retag";
	return ok;
}
/* shirt texture payload (mod zip): "UZK1" + 4x(u32 size,u32 crc32) + blobs
 * in order H clothes, H outline, L clothes, L outline. Painted offline
 * (build_delta_shirt.py); sizes must match the donor GXT records. */
static int rt_payload_blob(const uint8_t *p, size_t len, int is_h, int outline,
                           const uint8_t **blob, size_t *blob_len) {
	if (len < 36 || memcmp(p, "UZK1", 4)) return 0;
	size_t off = 36;
	for (int i = 0; i < 4; i++) {
		const uint32_t size = repatch_rd32(p + 4 + 8 * i);
		const uint32_t crc = repatch_rd32(p + 8 + 8 * i);
		if (!size || size > (512u << 10) || off > len || size > len - off) return 0;
		if (rt_crc32(p + off, size) != crc) return 0;
		if (i == (is_h ? 0 : 2) + (outline ? 1 : 0)) { *blob = p + off; *blob_len = size; }
		off += size;
	}
	return off == len;
}
/* donor shirt draws for one bust: NTRL clothes00 draws (jeans skirt00 excluded) */
static int rt_shirt_draws(RtTmd *donor, RtTexNames *dnames, const char *bust,
                          int new_mat, RtDraw *out, int *n_out, uint32_t *tris_out) {
	int n = 0; uint32_t tris = 0;
	for (int mi = 0; mi < rt_tmd_count(donor, RT_SEC_MODELS); mi++) {
		RtTags tags;
		if (!rt_tags_of(donor, mi, &tags)) return 0;
		const char *b = rt_bust_of(&tags);
		if (!rt_tags_has(&tags, "NTRL") || !b || strcmp(b, bust)) continue;
		RtDraw draws[RT_MAX_DRAWS]; int nd;
		if (!rt_model_draws(donor, mi, draws, &nd)) return 0;
		for (int i = 0; i < nd; i++) {
			char tex[64]; rt_tex_of(donor, dnames, draws[i].mat, tex, sizeof tex);
			if (strcmp(tex, "clothes00_EE")) continue;
			if (n >= RT_MAX_DRAWS) return 0;
			out[n] = draws[i]; out[n].mat = new_mat; out[n].src = 1; n++;
			tris += rt_sub_tris(donor, draws[i].sub);
		}
	}
	*n_out = n; *tris_out = tris;
	return n > 0;
}
/* Kaos SUGOI DEKAI synthesis. Byte-equivalent to build_uzaki_shirt.uzaki_cat
 * given the same donor CAT + painted textures. */
static int repatch_rt_shirt(const uint8_t *in, size_t in_len,
                            const uint8_t *donor_in, size_t donor_len,
                            const uint8_t *payload, size_t payload_len, int is_h,
                            uint8_t **out, size_t *out_len, const char **why) {
	*out = 0; *out_len = 0; *why = "parse";
	RtCatNode *root = 0, *droot = 0;
	RtTmd t, donor; int have_t = 0, have_d = 0, ok = 0;
	RtTags *tags = 0;
	RtDraw *per_model = 0; int *per_n = 0;   /* models x RT_MAX_DRAWS */
	RtBuf built = {0, 0, 0};
	root = rt_cat_parse(in, in_len);
	droot = rt_cat_parse(donor_in, donor_len);
	if (!root || !droot) goto done;
	RtCatNode *leaves[256], *dleaves[256], *tmd_leaf, *dtmd_leaf; int n_leaves, n_dleaves;
	if (!rt_cat_parts(root, leaves, &n_leaves, &tmd_leaf)) goto done;
	if (!rt_cat_parts(droot, dleaves, &n_dleaves, &dtmd_leaf)) goto done;
	if (!rt_tmd_parse(tmd_leaf->leaf, tmd_leaf->leaf_len, &t)) goto done;
	have_t = 1;
	if (!rt_tmd_parse(dtmd_leaf->leaf, dtmd_leaf->leaf_len, &donor)) goto done;
	have_d = 1;
	/* donor/target stride may differ (some Ninja L are 36, donor L 32;
	 * Uniform20 H is 32, donor H 36): vertex records convert field-wise
	 * in the rebuild (first 32 bytes shared, uv1 zeroed/dropped) */
	RtTexNames names, dnames;
	if (!rt_tex_names_of(leaves, n_leaves, &names)) goto done;
	if (!rt_tex_names_of(dleaves, n_dleaves, &dnames)) goto done;
	const int models = rt_tmd_count(&t, RT_SEC_MODELS);
	if (!models) goto done;
	tags = calloc((size_t)models, sizeof *tags);
	per_model = calloc((size_t)models * RT_MAX_DRAWS, sizeof *per_model);
	per_n = calloc((size_t)models, sizeof *per_n);
	if (!tags || !per_model || !per_n) goto done;
	for (int mi = 0; mi < models; mi++) if (!rt_tags_of(&t, mi, &tags[mi])) goto done;

	/* bura models (bra texture, or the small L placeholder patch) */
	int bura[1024], n_bura = 0;
	for (int mi = 0; mi < models; mi++) {
		RtDraw draws[RT_MAX_DRAWS]; int nd;
		if (!rt_model_draws(&t, mi, draws, &nd)) goto done;
		uint32_t tris = 0; int all_bura = nd > 0, all_hash = nd > 0;
		for (int i = 0; i < nd; i++) {
			char tex[64]; rt_tex_of(&t, &names, draws[i].mat, tex, sizeof tex);
			if (strncmp(tex, "bura", 4)) all_bura = 0;
			if (strncmp(tex, "hash", 4)) all_hash = 0;
			tris += rt_sub_tris(&t, draws[i].sub);
		}
		const uint8_t *bb = rt_model(&t, mi);
		int patch = 0;
		if (nd && all_hash && rt_bust_of(&tags[mi])) {
			int has_brk = 0;
			for (int i = 0; i < tags[mi].n; i++) if (!strncmp(tags[mi].tag[i], "BRK", 3)) has_brk = 1;
			patch = has_brk && rt_rdf32(bb + 4) > 1.05f && rt_rdf32(bb + 16) < 1.28f
				&& rt_rdf32(bb + 12) < 0.16f && rt_rdf32(bb + 12) > -0.16f && tris <= 300;
		}
		if (nd && tris > 1 && (all_bura || patch)) bura[n_bura++] = mi;
	}
	/* one slot per bust gains BRK3 (+BRKS on H): BRKS > BRK2 > last */
	int frantic_slot[2] = {-1, -1};
	static const char *busts[2] = {"BAKU", "HIN"};
	for (int bi = 0; bi < 2; bi++) {
		int best_key = -1;
		for (int i = 0; i < n_bura; i++) {
			const int mi = bura[i];
			const char *b = rt_bust_of(&tags[mi]);
			if (strcmp(b ? b : "BAKU", busts[bi])) continue;
			const int key = (rt_tags_has(&tags[mi], "BRKS") ? 4 : 0)
				+ (rt_tags_has(&tags[mi], "BRK2") ? 2 : 0);
			if (key >= best_key) { best_key = key; frantic_slot[bi] = mi; }
		}
	}

	/* append shirt texture + outline + material (append_shirt_texture) */
	int new_mat = -1;
	{
		RtCatNode *gxt[2] = {0, 0}, *dgxt[2] = {0, 0};
		int ng = 0, ndg = 0;
		for (int i = 0; i < n_leaves; i++)
			if (leaves[i]->leaf_len >= 4 && !memcmp(leaves[i]->leaf, "GXT\0", 4)) {
				if (ng >= 2) { *why = "gxt-count"; goto done; }
				gxt[ng++] = leaves[i];
			}
		for (int i = 0; i < n_dleaves; i++)
			if (dleaves[i]->leaf_len >= 4 && !memcmp(dleaves[i]->leaf, "GXT\0", 4)) {
				if (ndg >= 2) { *why = "gxt-count"; goto done; }
				dgxt[ndg++] = dleaves[i];
			}
		if (ng != 2 || ndg != 2) { *why = "gxt-count"; goto done; }
		int tex_index = -1;
		static const char *src_names[2] = {"clothes00_EE", "clothes00_outline_EE"};
		static const char *dst_names[2] = {"uzcl00_EE", "uzcl00_outline_EE"};
		for (int gi = 0; gi < 2; gi++) {
			/* name-list leaf immediately before each GXT leaf */
			int ti = -1, di = -1;
			for (int i = 0; i < n_leaves; i++) if (leaves[i] == gxt[gi]) ti = i;
			for (int i = 0; i < n_dleaves; i++) if (dleaves[i] == dgxt[gi]) di = i;
			if (ti <= 0 || di <= 0) { *why = "gxt-names"; goto done; }
			char tn[RT_MAX_TEXNAMES][64], dn[RT_MAX_TEXNAMES][64]; int ntn = 0, ndn = 0;
			if (!rt_leaf_names(leaves[ti - 1], tn, RT_MAX_TEXNAMES, &ntn)) goto done;
			if (!rt_leaf_names(dleaves[di - 1], dn, RT_MAX_TEXNAMES, &ndn)) goto done;
			int sidx = -1;
			for (int i = 0; i < ndn; i++) if (!strcmp(dn[i], src_names[gi])) sidx = i;
			if (sidx < 0) {
				if (gi == 1) continue;
				*why = "donor-texture"; goto done;
			}
			for (int i = 0; i < ntn; i++)
				if (!strcmp(tn[i], dst_names[gi])) { *why = "already-shirt"; goto done; }
			const uint8_t *blob; size_t blob_len;
			if (!rt_payload_blob(payload, payload_len, is_h, gi == 1, &blob, &blob_len)) { *why = "payload"; goto done; }
			uint32_t rec_size = 0;
			const uint8_t *rec = rt_gxt_rec(dgxt[gi], sidx, &rec_size);
			if (!rec || rec_size != blob_len) { *why = "payload-size"; goto done; }
			const uint32_t before = repatch_rd32(gxt[gi]->leaf + 8);
			if (!rt_gxt_append(gxt[gi], rec, blob, blob_len)) { *why = "gxt-append"; goto done; }
			/* names leaf += uzcl name */
			RtBuf nl = {0, 0, 0};
			for (int i = 0; i < ntn; i++) {
				if (!rt_buf_append(&nl, tn[i], strlen(tn[i])) || !rt_buf_append(&nl, ",\r\n", 3)) { rt_buf_free(&nl); goto done; }
			}
			if (!rt_buf_append(&nl, dst_names[gi], strlen(dst_names[gi])) || !rt_buf_append(&nl, ",\r\n", 3)) { rt_buf_free(&nl); goto done; }
			free(leaves[ti - 1]->leaf); leaves[ti - 1]->leaf = nl.p; leaves[ti - 1]->leaf_len = nl.len;
			if (gi == 0) {
				if (sidx >= rt_tmd_count(&donor, RT_SEC_TEXTURES)) goto done;
				const uint8_t *sr = donor.sec[RT_SEC_TEXTURES].p + donor.tex_rec * sidx;
				uint8_t rec12[16] = {0};
				rt_wr32(rec12, rt_tam_crc32(dst_names[0]));
				rt_wr16(rec12 + 4, (uint16_t)before);
				rt_wr16(rec12 + 6, rt_rd16(sr + 6)); rt_wr16(rec12 + 8, rt_rd16(sr + 8));
				rt_wr16(rec12 + 10, rt_rd16(sr + 10));
				if (t.tex_rec == 16 && donor.tex_rec == 16) memcpy(rec12 + 12, sr + 12, 4);
				if (!rt_buf_append(&t.sec[RT_SEC_TEXTURES], rec12, (size_t)t.tex_rec)) goto done;
				tex_index = rt_tmd_count(&t, RT_SEC_TEXTURES) - 1;
			}
		}
		if (tex_index < 0) { *why = "donor-texture"; goto done; }
		/* material from the first donor NTRL clothes00 draw */
		int smi = -1;
		for (int mi = 0; mi < rt_tmd_count(&donor, RT_SEC_MODELS) && smi < 0; mi++) {
			RtTags dt;
			if (!rt_tags_of(&donor, mi, &dt)) goto done;
			if (!rt_tags_has(&dt, "NTRL")) continue;
			RtDraw draws[RT_MAX_DRAWS]; int nd;
			if (!rt_model_draws(&donor, mi, draws, &nd)) goto done;
			for (int i = 0; i < nd; i++) {
				char tex[64]; rt_tex_of(&donor, &dnames, draws[i].mat, tex, sizeof tex);
				if (!strcmp(tex, "clothes00_EE")) { smi = draws[i].mat; break; }
			}
		}
		if (smi < 0) { *why = "donor-material"; goto done; }
		const uint8_t *sm = donor.sec[RT_SEC_MATERIALS].p + 20 * smi;
		const int pstart = rt_rd16(sm + 12), pcount = rt_rd16(sm + 14);
		if (pstart + pcount > rt_tmd_count(&donor, RT_SEC_PARAMS)) goto done;
		const int mts = rt_rd16(sm + 8);
		if (mts >= rt_tmd_count(&donor, RT_SEC_MATTEX)) goto done;
		uint8_t mat[20]; memcpy(mat, sm, 20);
		rt_wr32(mat, rt_tam_crc32("uzcl00_EE"));
		rt_wr16(mat + 8, (uint16_t)rt_tmd_count(&t, RT_SEC_MATTEX));
		rt_wr16(mat + 10, 1);
		rt_wr16(mat + 12, (uint16_t)rt_tmd_count(&t, RT_SEC_PARAMS));
		if (!rt_buf_append(&t.sec[RT_SEC_PARAMS],
		                   donor.sec[RT_SEC_PARAMS].p + 8 * pstart, 8 * (size_t)pcount)) goto done;
		const uint8_t *smt = donor.sec[RT_SEC_MATTEX].p + donor.mattex_rec * mts;
		uint8_t mtr[16] = {0};
		rt_wr32(mtr, rt_tam_crc32("uzcl00_EE"));
		rt_wr16(mtr + 4, (uint16_t)tex_index);
		memcpy(mtr + 6, smt + 6, 6);
		if (t.mattex_rec == 16 && donor.mattex_rec == 16) memcpy(mtr + 12, smt + 12, 4);
		if (!rt_buf_append(&t.sec[RT_SEC_MATTEX], mtr, (size_t)t.mattex_rec)) goto done;
		if (!rt_buf_append(&t.sec[RT_SEC_MATERIALS], mat, 20)) goto done;
		new_mat = rt_tmd_count(&t, RT_SEC_MATERIALS) - 1;
		if (new_mat > 255 || rt_tmd_count(&t, RT_SEC_MATERIALS) > 255) { *why = "materials>255"; goto done; }
		/* tex_names += both renames (recipe appends both unconditionally) */
		if (names.n + 2 > RT_MAX_TEXNAMES) goto done;
		snprintf(names.name[names.n++], 64, "uzcl00_EE");
		snprintf(names.name[names.n++], 64, "uzcl00_outline_EE");
	}

	/* per-model draws: original, with bura slots / skin hosts replaced */
	for (int mi = 0; mi < models; mi++) {
		if (!rt_model_draws(&t, mi, per_model + (size_t)mi * RT_MAX_DRAWS, &per_n[mi])) goto done;
	}
	uint32_t shirt_tris[2] = {0, 0}; (void)shirt_tris;
	int shirt_present[2] = {0, 0};
	if (n_bura) {
		for (int i = 0; i < n_bura; i++) {
			const int mi = bura[i];
			const char *b = rt_bust_of(&tags[mi]);
			const int bi = (b && !strcmp(b, "HIN")) ? 1 : 0;
			RtDraw sd[RT_MAX_DRAWS]; int nsd; uint32_t tris;
			if (!rt_shirt_draws(&donor, &dnames, busts[bi], new_mat, sd, &nsd, &tris)) { *why = "donor-shirt"; goto done; }
			memcpy(per_model + (size_t)mi * RT_MAX_DRAWS, sd, sizeof *sd * (size_t)nsd);
			per_n[mi] = nsd; shirt_tris[bi] = tris; shirt_present[bi] = 1;
			if (!rt_tags_add(&tags[mi], busts[bi])) goto done;
			if (frantic_slot[bi] == mi) {
				if (!rt_tags_add(&tags[mi], "BRK3")) goto done;
				if (is_h && !rt_tags_add(&tags[mi], "BRKS")) goto done;
			}
			int has_brk = 0;
			for (int k = 0; k < tags[mi].n; k++) if (!strncmp(tags[mi].tag[k], "BRK", 3)) has_brk = 1;
			if (!has_brk) {
				if (!rt_tags_add(&tags[mi], "BRK2") || !rt_tags_add(&tags[mi], "BRK3")) goto done;
				if (is_h && !rt_tags_add(&tags[mi], "BRKS")) goto done;
			}
			/* bbox from the first donor NTRL model of this bust */
			for (int di = 0; di < rt_tmd_count(&donor, RT_SEC_MODELS); di++) {
				RtTags dt;
				if (!rt_tags_of(&donor, di, &dt)) goto done;
				const char *db = rt_bust_of(&dt);
				if (rt_tags_has(&dt, "NTRL") && db && !strcmp(db, busts[bi])) {
					memcpy(rt_model(&t, mi), rt_model(&donor, di), 24);
					break;
				}
			}
		}
	} else {
		/* no bra slot: graft onto the BRK3/BRKS skin hosts, both busts required */
		int hosts[2] = {-1, -1};
		for (int mi = 0; mi < models; mi++) {
			const char *b = rt_bust_of(&tags[mi]);
			if (!b || !rt_tags_has(&tags[mi], "BRK3")) continue;
			if (is_h && !rt_tags_has(&tags[mi], "BRKS")) continue;
			if (rt_tags_has(&tags[mi], "BRK0") || rt_tags_has(&tags[mi], "BRK1")
			    || rt_tags_has(&tags[mi], "BRK2") || rt_tags_has(&tags[mi], "NTRL")) continue;
			if (rt_is_clothes(&t, &names, mi)) continue;
			hosts[!strcmp(b, "HIN") ? 1 : 0] = mi;
		}
		if (hosts[0] < 0 || hosts[1] < 0) { *why = "no-bura-no-host"; goto done; }
		for (int bi = 0; bi < 2; bi++) {
			const int mi = hosts[bi];
			RtDraw sd[RT_MAX_DRAWS]; int nsd; uint32_t tris;
			if (!rt_shirt_draws(&donor, &dnames, busts[bi], new_mat, sd, &nsd, &tris)) { *why = "donor-shirt"; goto done; }
			if (per_n[mi] + nsd > RT_MAX_DRAWS) goto done;
			memcpy(per_model + (size_t)mi * RT_MAX_DRAWS + per_n[mi], sd, sizeof *sd * (size_t)nsd);
			per_n[mi] += nsd; shirt_tris[bi] = tris; shirt_present[bi] = 1;
		}
	}
	if (!rt_tmd_set_names(&t, tags, models)) goto done;

	/* near the 65536-vertex cap: dummy BRKS clothes slots + compact unused
	 * vertices before the rebuild (drawn geometry is not cut) */
	{
		const int verts_before = rt_tmd_count(&t, RT_SEC_VERTICES);
		/* unique donor shirt vertices */
		uint8_t *shirt_used = calloc((size_t)(rt_tmd_count(&donor, RT_SEC_VERTICES) ? rt_tmd_count(&donor, RT_SEC_VERTICES) : 1), 1);
		if (!shirt_used) goto done;
		int shirt_verts = 0;
		for (int bi = 0; bi < 2; bi++) if (shirt_present[bi]) {
			RtDraw sd[RT_MAX_DRAWS]; int nsd; uint32_t tris;
			if (!rt_shirt_draws(&donor, &dnames, busts[bi], new_mat, sd, &nsd, &tris)) { free(shirt_used); goto done; }
			for (int i = 0; i < nsd; i++) {
				const uint8_t *sub = donor.sec[RT_SEC_SUBMESHES].p + 8 * sd[i].sub;
				const uint32_t cnt = repatch_rd32(sub), start = repatch_rd32(sub + 4);
				if (start + cnt > (uint32_t)rt_tmd_count(&donor, RT_SEC_TRIANGLES)) { free(shirt_used); goto done; }
				for (uint32_t ti = 0; ti < cnt; ti++)
					for (int k = 0; k < 3; k++) {
						const int v = rt_rd16(donor.sec[RT_SEC_TRIANGLES].p + 6 * (start + ti) + 2 * k);
						if (v >= rt_tmd_count(&donor, RT_SEC_VERTICES)) { free(shirt_used); goto done; }
						if (!shirt_used[v]) { shirt_used[v] = 1; shirt_verts++; }
					}
			}
		}
		free(shirt_used);
		if (verts_before + shirt_verts > 65000) {
			for (int mi = 0; mi < models; mi++) {
				int subset = tags[mi].n > 0, is_bura = 0;
				for (int k = 0; k < tags[mi].n; k++) {
					const char *g = tags[mi].tag[k];
					if (strcmp(g, "BRKS") && strcmp(g, "BAKU") && strcmp(g, "HIN") && strcmp(g, "INF4")) subset = 0;
				}
				for (int i = 0; i < n_bura; i++) if (bura[i] == mi) is_bura = 1;
				if (subset && !is_bura && per_n[mi] > 0 && rt_is_clothes(&t, &names, mi)) {
					RtDraw *d0 = per_model + (size_t)mi * RT_MAX_DRAWS;
					d0[0].src = 2; d0[0].sub = -1; d0[0].table = -1;
					per_n[mi] = 1;
				}
			}
			uint8_t *used = calloc((size_t)(verts_before ? verts_before : 1), 1);
			int *remap = malloc(sizeof(int) * (size_t)(verts_before ? verts_before : 1));
			if (!used || !remap) { free(used); free(remap); goto done; }
			for (int mi = 0; mi < models; mi++)
				for (int di = 0; di < per_n[mi]; di++) {
					RtDraw *dr = per_model + (size_t)mi * RT_MAX_DRAWS + di;
					if (dr->src != 0 || dr->sub < 0) continue;
					const uint8_t *sub = t.sec[RT_SEC_SUBMESHES].p + 8 * dr->sub;
					const uint32_t cnt = repatch_rd32(sub), start = repatch_rd32(sub + 4);
					if (start + cnt > (uint32_t)rt_tmd_count(&t, RT_SEC_TRIANGLES)) { free(used); free(remap); goto done; }
					for (uint32_t ti = 0; ti < cnt; ti++)
						for (int k = 0; k < 3; k++) {
							const int v = rt_rd16(t.sec[RT_SEC_TRIANGLES].p + 6 * (start + ti) + 2 * k);
							if (v >= verts_before) { free(used); free(remap); goto done; }
							used[v] = 1;
						}
				}
			int n_used = 0;
			for (int i = 0; i < verts_before; i++) remap[i] = used[i] ? n_used++ : 0;
			for (int i = 0; i < rt_tmd_count(&t, RT_SEC_TRIANGLES); i++)
				for (int k = 0; k < 3; k++) {
					uint8_t *p = t.sec[RT_SEC_TRIANGLES].p + 6 * i + 2 * k;
					const int v = rt_rd16(p);
					if (v >= verts_before) { free(used); free(remap); goto done; }
					rt_wr16(p, (uint16_t)remap[v]);
				}
			RtBuf nv = {0, 0, 0};
			for (int i = 0; i < verts_before; i++) if (used[i])
				if (!rt_buf_append(&nv, t.sec[RT_SEC_VERTICES].p + (size_t)t.stride * i, (size_t)t.stride)) {
					rt_buf_free(&nv); free(used); free(remap); goto done;
				}
			rt_buf_free(&t.sec[RT_SEC_VERTICES]);
			t.sec[RT_SEC_VERTICES] = nv;
			free(used); free(remap);
		}
	}

	/* rebuild draws (rebuild_draws): entries/submeshes/tables/triangles/vertices */
	{
		RtBuf verts = {0, 0, 0}, tris = {0, 0, 0}, subs = {0, 0, 0},
		      tables = {0, 0, 0}, tindices = {0, 0, 0}, entries = {0, 0, 0};
		int *vert_map = malloc(sizeof(int) * (size_t)(rt_tmd_count(&donor, RT_SEC_VERTICES) ? rt_tmd_count(&donor, RT_SEC_VERTICES) : 1));
		int rebuild_ok = 0;
		if (!vert_map) goto rebuild_done;
		for (int i = 0; i < rt_tmd_count(&donor, RT_SEC_VERTICES); i++) vert_map[i] = -1;
		if (!rt_buf_append(&verts, t.sec[RT_SEC_VERTICES].p, t.sec[RT_SEC_VERTICES].len)) goto rebuild_done;
		for (int mi = 0; mi < models; mi++) {
			uint8_t *m = rt_model(&t, mi);
			const int entries_start = (int)(entries.len / 2);
			rt_wr32(m + 28, (uint32_t)entries_start);
			int last_mat = -1, last_mtype = -1;
			for (int di = 0; di < per_n[mi]; di++) {
				RtDraw *dr = per_model + (size_t)mi * RT_MAX_DRAWS + di;
				const int new_sub = (int)(subs.len / 8);
				uint8_t rec[8];
				if (dr->src == 2) {   /* dummy 1-tri slot */
					static const int16_t dummy_uv[3][2] = {{0, 1023}, {1023, 1023}, {0, 0}};
					float pos[3];
					for (int axis = 0; axis < 3; axis++) {
						const float centre = (rt_rdf32(m + 4 * axis) + rt_rdf32(m + 12 + 4 * axis)) / 2.0f;
						const float lo = rt_rdf32(t.hdr + 16 + 4 * axis);
						const float hi = rt_rdf32(t.hdr + 28 + 4 * axis);
						pos[axis] = hi >= lo ? (centre < lo ? lo : centre > hi ? hi : centre) : centre;
					}
					const int base = (int)(verts.len / (size_t)t.stride);
					for (int vi = 0; vi < 3; vi++) {
						uint8_t v[36] = {0};
						rt_wrf32(v, pos[0]); rt_wrf32(v + 4, pos[1]); rt_wrf32(v + 8, pos[2]);
						v[12] = 0xFF; v[20] = v[21] = v[22] = 0x7F;
						v[24] = v[25] = v[26] = v[27] = 0xFF;
						rt_wr16(v + 28, (uint16_t)dummy_uv[vi][0]);
						rt_wr16(v + 30, (uint16_t)dummy_uv[vi][1]);
						rt_wr16(v + 32, (uint16_t)dummy_uv[vi][0]);
						rt_wr16(v + 34, (uint16_t)dummy_uv[vi][1]);
						if (!rt_buf_append(&verts, v, (size_t)t.stride)) goto rebuild_done;
					}
					rt_wr32(rec, 1); rt_wr32(rec + 4, (uint32_t)(tris.len / 6));
					if (!rt_buf_append(&subs, rec, 8)) goto rebuild_done;
					uint8_t tri[6];
					rt_wr16(tri, (uint16_t)base); rt_wr16(tri + 2, (uint16_t)(base + 1)); rt_wr16(tri + 4, (uint16_t)(base + 2));
					if (!rt_buf_append(&tris, tri, 6)) goto rebuild_done;
					rt_wr32(rec, 1); rt_wr32(rec + 4, (uint32_t)tindices.len);
					if (!rt_buf_append(&tables, rec, 8)) goto rebuild_done;
					if (!rt_buf_append(&tindices, "", 1)) goto rebuild_done;
				} else if (dr->src == 0) {
					const uint8_t *sub = t.sec[RT_SEC_SUBMESHES].p + 8 * dr->sub;
					const uint32_t cnt = repatch_rd32(sub), start = repatch_rd32(sub + 4);
					if (start + cnt > (uint32_t)rt_tmd_count(&t, RT_SEC_TRIANGLES)) goto rebuild_done;
					rt_wr32(rec, cnt); rt_wr32(rec + 4, (uint32_t)(tris.len / 6));
					if (!rt_buf_append(&subs, rec, 8)) goto rebuild_done;
					if (!rt_buf_append(&tris, t.sec[RT_SEC_TRIANGLES].p + 6 * start, 6 * (size_t)cnt)) goto rebuild_done;
					const uint8_t *tab = t.sec[RT_SEC_INDEX_TABLES].p + 8 * dr->table;
					const uint32_t tcnt = repatch_rd32(tab), tstart = repatch_rd32(tab + 4);
					if (tstart + tcnt > t.sec[RT_SEC_TABLE_INDICES].len) goto rebuild_done;
					rt_wr32(rec, tcnt); rt_wr32(rec + 4, (uint32_t)tindices.len);
					if (!rt_buf_append(&tables, rec, 8)) goto rebuild_done;
					if (!rt_buf_append(&tindices, t.sec[RT_SEC_TABLE_INDICES].p + tstart, tcnt)) goto rebuild_done;
				} else {   /* donor shirt draw: vertices + bone palette remapped by hash */
					const uint8_t *sub = donor.sec[RT_SEC_SUBMESHES].p + 8 * dr->sub;
					const uint32_t cnt = repatch_rd32(sub), start = repatch_rd32(sub + 4);
					if (start + cnt > (uint32_t)rt_tmd_count(&donor, RT_SEC_TRIANGLES)) goto rebuild_done;
					rt_wr32(rec, cnt); rt_wr32(rec + 4, (uint32_t)(tris.len / 6));
					if (!rt_buf_append(&subs, rec, 8)) goto rebuild_done;
					for (uint32_t ti = 0; ti < cnt; ti++) {
						uint8_t tri[6];
						for (int k = 0; k < 3; k++) {
							const int v = rt_rd16(donor.sec[RT_SEC_TRIANGLES].p + 6 * (start + ti) + 2 * k);
							if (v >= rt_tmd_count(&donor, RT_SEC_VERTICES)) goto rebuild_done;
							if (vert_map[v] < 0) {
								vert_map[v] = (int)(verts.len / (size_t)t.stride);
								uint8_t vrec[36] = {0};
								const size_t vcopy = donor.stride < t.stride
									? (size_t)donor.stride : (size_t)t.stride;
								memcpy(vrec, donor.sec[RT_SEC_VERTICES].p + (size_t)donor.stride * v, vcopy);
								if (!rt_buf_append(&verts, vrec, (size_t)t.stride)) goto rebuild_done;
							}
							rt_wr16(tri + 2 * k, (uint16_t)vert_map[v]);
						}
						if (!rt_buf_append(&tris, tri, 6)) goto rebuild_done;
					}
					const uint8_t *tab = donor.sec[RT_SEC_INDEX_TABLES].p + 8 * dr->table;
					const uint32_t tcnt = repatch_rd32(tab), tstart = repatch_rd32(tab + 4);
					if (tstart + tcnt > donor.sec[RT_SEC_TABLE_INDICES].len) goto rebuild_done;
					rt_wr32(rec, tcnt); rt_wr32(rec + 4, (uint32_t)tindices.len);
					if (!rt_buf_append(&tables, rec, 8)) goto rebuild_done;
					for (uint32_t bi = 0; bi < tcnt; bi++) {
						int db = donor.sec[RT_SEC_TABLE_INDICES].p[tstart + bi];
						if (db >= rt_tmd_count(&donor, RT_SEC_BONE_HIER)) goto rebuild_done;
						int tb = -1;
						for (;;) {
							const uint32_t h = repatch_rd32(donor.sec[RT_SEC_BONE_HIER].p + 24 * db);
							for (int q = 0; q < rt_tmd_count(&t, RT_SEC_BONE_HIER); q++)
								if (repatch_rd32(t.sec[RT_SEC_BONE_HIER].p + 24 * q) == h) { tb = q; break; }
							if (tb >= 0) break;
							const int32_t parent = (int32_t)repatch_rd32(donor.sec[RT_SEC_BONE_HIER].p + 24 * db + 16);
							if (parent < 0 || parent == db || parent >= rt_tmd_count(&donor, RT_SEC_BONE_HIER)) break;
							db = parent;   /* nearest ancestor present in target */
						}
						if (tb < 0 || tb >= 256) { *why = "bone-remap"; goto rebuild_done; }
						const uint8_t b8 = (uint8_t)tb;
						if (!rt_buf_append(&tindices, &b8, 1)) goto rebuild_done;
					}
				}
				if (dr->mat != last_mat || dr->mtype != last_mtype) {
					const uint8_t e[2] = {(uint8_t)dr->mat, (uint8_t)dr->mtype};
					if (!rt_buf_append(&entries, e, 2)) goto rebuild_done;
					last_mat = dr->mat; last_mtype = dr->mtype;
				}
				{
					const uint8_t e1[2] = {(uint8_t)new_sub, 64}, e2[2] = {(uint8_t)new_sub, 48};
					if (!rt_buf_append(&entries, e1, 2) || !rt_buf_append(&entries, e2, 2)) goto rebuild_done;
				}
			}
			{
				const uint8_t e[2] = {0, 16};
				if (!rt_buf_append(&entries, e, 2)) goto rebuild_done;
			}
			rt_wr16(m + 24, (uint16_t)(entries.len / 2 - entries_start));
		}
		if (subs.len / 8 > 255) { *why = "submeshes>255"; goto rebuild_done; }
		if (verts.len / (size_t)t.stride > 65536) { *why = "vertices>65536"; goto rebuild_done; }
		rt_buf_free(&t.sec[RT_SEC_VERTICES]); t.sec[RT_SEC_VERTICES] = verts; verts.p = 0;
		rt_buf_free(&t.sec[RT_SEC_TRIANGLES]); t.sec[RT_SEC_TRIANGLES] = tris; tris.p = 0;
		rt_buf_free(&t.sec[RT_SEC_SUBMESHES]); t.sec[RT_SEC_SUBMESHES] = subs; subs.p = 0;
		rt_buf_free(&t.sec[RT_SEC_INDEX_TABLES]); t.sec[RT_SEC_INDEX_TABLES] = tables; tables.p = 0;
		rt_buf_free(&t.sec[RT_SEC_TABLE_INDICES]); t.sec[RT_SEC_TABLE_INDICES] = tindices; tindices.p = 0;
		rt_buf_free(&t.sec[RT_SEC_ENTRIES]); t.sec[RT_SEC_ENTRIES] = entries; entries.p = 0;
		rebuild_ok = 1;
	rebuild_done:
		free(vert_map);
		rt_buf_free(&verts); rt_buf_free(&tris); rt_buf_free(&subs);
		rt_buf_free(&tables); rt_buf_free(&tindices); rt_buf_free(&entries);
		if (!rebuild_ok) goto done;
	}

	/* shirt must be present in BRK3 (and BRKS on H), no bra left there */
	if (!rt_tmd_validate(&t)) { *why = "validate"; goto done; }
	for (int si = 0; si < (is_h ? 2 : 1); si++) {
		const char *state = si ? "BRKS" : "BRK3";
		for (int bi = 0; bi < 2; bi++) if (shirt_present[bi]) {
			uint32_t shirt = 0, bura_tris = 0;
			for (int mi = 0; mi < models; mi++) {
				const char *b = rt_bust_of(&tags[mi]);
				if (!rt_tags_has(&tags[mi], state)) continue;
				if (b && strcmp(b, busts[bi])) continue;
				RtDraw draws[RT_MAX_DRAWS]; int nd;
				if (!rt_model_draws(&t, mi, draws, &nd)) goto done;
				for (int i = 0; i < nd; i++) {
					char tex[64]; rt_tex_of(&t, &names, draws[i].mat, tex, sizeof tex);
					if (!strcmp(tex, "uzcl00_EE")) shirt += rt_sub_tris(&t, draws[i].sub);
					else if (!strncmp(tex, "bura", 4)) bura_tris += rt_sub_tris(&t, draws[i].sub);
				}
			}
			if (shirt < 500 || bura_tris) { *why = "shirt-state-check"; goto done; }
		}
	}
	{
		RtBuf tmd = {0, 0, 0};
		if (!rt_tmd_build(&t, &tmd)) { rt_buf_free(&tmd); goto done; }
		free(tmd_leaf->leaf); tmd_leaf->leaf = tmd.p; tmd_leaf->leaf_len = tmd.len;
	}
	if (!rt_cat_build_rec(root, &built)) goto done;
	*out = built.p; *out_len = built.len; built.p = 0; ok = 1;
done:
	rt_buf_free(&built);
	free(tags); free(per_model); free(per_n);
	if (have_t) rt_tmd_free(&t);
	if (have_d) rt_tmd_free(&donor);
	rt_cat_free(root); rt_cat_free(droot);
	return ok;
}
/* costume slot pattern: Model/Costume/{Uniform,FreeCos,Ninja}/NN[a]_0[0-4]_[HL].cat.
 * Shirt-excluded: 01_00 (Miyabi) in all three categories + Uniform07_00
 * (sweater) -- those mods win those paths, the shirt never grafts there.
 * Break-excluded (v192, dipersempit v195): hanya Ninja/01[a]_0[0-4]_[HL]
 * (kostum transformasi Ikaruga/Miyabi) -- bawaan break-off Miyabi
 * tidak ditimpa. Uniform/01 = Seragam Hanzo 2 dan FreeCos/01 =
 * School Bloomers adalah kostum generik semua karakter (Nelliel
 * v194: Break Off ikut off di Hanzo 2), jadi eligible; serve-time
 * winner-aware: CAT ruled Miyabi yang menang tetap tidak di-retag. */
static int repatch_rt_costume_path(const char *p, int *is_h, int *shirt_excluded,
                                   int *break_excluded) {
	*is_h = 0; *shirt_excluded = 0; *break_excluded = 0;
	if (strncasecmp(p, "Model/Costume/", 14)) return 0;
	p += 14;
	int uniform = 0, ninja = 0;
	if (!strncasecmp(p, "Uniform/", 8)) { uniform = 1; p += 8; }
	else if (!strncasecmp(p, "FreeCos/", 8)) p += 8;
	else if (!strncasecmp(p, "Ninja/", 6)) { ninja = 1; p += 6; }
	else return 0;
	if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return 0;
	const int id = (p[0] - '0') * 10 + (p[1] - '0');
	p += 2;
	if (*p == 'a') p++;
	if (p[0] != '_' || p[1] != '0' || p[2] < '0' || p[2] > '4' || p[3] != '_') return 0;
	const int color = p[2] - '0';
	if (p[4] != 'H' && p[4] != 'L') return 0;
	*is_h = p[4] == 'H';
	if (strcasecmp(p + 5, ".cat")) return 0;
	if (color == 0 && (id == 1 || (uniform && id == 7))) *shirt_excluded = 1;
	if (id == 1 && ninja) *break_excluded = 1;   /* v195: Hanzo 2/School Bloomers eligible */
	return 1;
}
/* v194 pilihan deklarasi runtime_patch: pertama yang ON per
 * kind, semua OFF = pertama, tidak ada = -1. Dipakai kaos +
 * Break Off (posisi kaos = prioritas mod terpilih). */
static int repatch_rt_choose_decl(const int *on, const int *decl, int n) {
	for (int k = 0; k < n; k++) if (on[decl[k]]) return decl[k];
	return n ? decl[0] : -1;
}
/* "runtime_patch" declaration of one mod: 1 = valid (*kind 1 shirt / 2 break,
 * *payload malloc'd for shirt), 0 = none, -1 = malformed (ignored + log by
 * caller; the mod's plain files still serve). Mirror of ModStore.java. */
static int repatch_rt_declaration(const char *fs_root, const char *mod_name,
                                  int *kind, char **payload) {
	*kind = 0; *payload = 0;
	char p[1200]; snprintf(p, sizeof p, "%s/repatch/%s/mod.json", fs_root, mod_name);
	size_t len; uint8_t *d = repatch_read_file(p, 64u << 10, &len);
	if (!d) return 0;
	RepatchJson j = {(const char *)d, 0, len, 0};
	char *kind_s = 0, *payload_s = 0;
	int seen = 0, bad = 0;
	if (!repatch_json_expect(&j, '{')) bad = 1;
	while (!bad && !j.err) {
		if (repatch_json_peek(&j) == '}') { j.pos++; break; }
		char *key = repatch_json_string(&j); if (!key) { bad = 1; break; }
		if (!repatch_json_expect(&j, ':')) { free(key); bad = 1; break; }
		if (strcmp(key, "runtime_patch")) { free(key); repatch_json_skip(&j, 0); }
		else {
			free(key);
			if (seen) { bad = 1; break; }
			seen = 1;
			if (!repatch_json_expect(&j, '{')) { bad = 1; break; }
			while (!bad && !j.err) {
				if (repatch_json_peek(&j) == '}') { j.pos++; break; }
				char *k = repatch_json_string(&j); if (!k) { bad = 1; break; }
				if (!repatch_json_expect(&j, ':')) { free(k); bad = 1; break; }
				char **slot = !strcmp(k, "kind") ? &kind_s
					: !strcmp(k, "payload") ? &payload_s : 0;
				free(k);
				if (!slot || *slot) { bad = 1; break; }
				*slot = repatch_json_string(&j);
				if (!*slot) { bad = 1; break; }
				int c = repatch_json_peek(&j);
				if (c == ',') { j.pos++; continue; }
				if (c == '}') { j.pos++; break; }
				bad = 1;
			}
		}
		if (bad || j.err) break;
		int c = repatch_json_peek(&j);
		if (c == ',') { j.pos++; continue; }
		if (c == '}') { j.pos++; break; }
		bad = 1;
	}
	free(d);
	if (!seen && !bad && !j.err) { free(kind_s); free(payload_s); return 0; }
	if (bad || j.err || !kind_s) { free(kind_s); free(payload_s); return -1; }
	if (!strcmp(kind_s, "uzaki_shirt")) {
		if (!payload_s || !repatch_internal_ok(payload_s) || repatch_blocked(payload_s)) {
			free(kind_s); free(payload_s); return -1;
		}
		*kind = 1; *payload = payload_s;
	} else if (!strcmp(kind_s, "break_off")) {
		if (payload_s) { free(kind_s); free(payload_s); return -1; }
		*kind = 2;
	} else { free(kind_s); free(payload_s); return -1; }
	free(kind_s);
	return 1;
}
static int rt_read_range(const char *path, uint64_t off, size_t len, uint8_t **out) {
	*out = malloc(len ? len : 1); if (!*out) return 0;
	const int fd = open(path, O_RDONLY);
	if (fd < 0) { free(*out); *out = 0; return 0; }
	size_t got = 0;
	while (got < len) {
		const ssize_t r = pread(fd, *out + got, len - got, (off_t)(off + got));
		if (r <= 0) break;
		got += (size_t)r;
	}
	close(fd);
	if (got != len) { free(*out); *out = 0; return 0; }
	return 1;
}
/* load + validate the shirt payload and the FreeCos31_03 donor CATs (H/L)
 * from the user's own game data into the delta globals. 0 = shirt inactive. */
static int repatch_rt_load_shirt(const char *fs_root, repatch_fold_fn fold,
                                 const RepatchNameEntry *names, int n_names,
                                 const char *mod_name, const char *payload_rel) {
	char p[1200];
	snprintf(p, sizeof p, "%s/repatch/%s/%s", fs_root, mod_name, payload_rel);
	size_t plen; uint8_t *payload = repatch_read_file(p, 1u << 20, &plen);
	if (!payload) {
		fprintf(stderr, "repatch runtime_patch: kaos payload %s unreadable/oversized: kaos inactive, other mods/original serve\n", p);
		return 0;
	}
	for (int hl = 0; hl < 2; hl++) for (int ol = 0; ol < 2; ol++) {
		const uint8_t *blob; size_t blob_len;
		if (!rt_payload_blob(payload, plen, hl == 0, ol, &blob, &blob_len)) {
			fprintf(stderr, "repatch runtime_patch: kaos payload %s malformed (magic/size/crc): kaos inactive\n", p);
			free(payload); return 0;
		}
	}
	RepatchBinEntry *bins[256] = {0}; int bin_ns[256] = {0};
	uint64_t tpk_sizes[256]; char bin_tried[256] = {0};
	uint8_t *donor[2] = {0, 0}; size_t donor_len[2] = {0, 0};
	int ok = 0;
	for (int hl = 0; hl < 2; hl++) {
		char want[64];
		snprintf(want, sizeof want, "Model/Costume/FreeCos/31_03_%c.cat", hl ? 'L' : 'H');
		const int first = repatch_name_find(names, n_names, want);
		if (first < 0) {
			fprintf(stderr, "repatch runtime_patch: donor %s not in filename.bin: kaos inactive\n", want);
			goto done;
		}
		const int ch = names[first].chunk, idx = names[first].index;
		RepatchBinEntry *bin = repatch_bin_cached(fs_root, fold, ch, bins, bin_ns, tpk_sizes, bin_tried);
		if (!bin || idx < 0 || idx >= bin_ns[ch] || !bin[idx].size || bin[idx].size > (16u << 20)
		    || bin[idx].off > UINT64_MAX - bin[idx].size || bin[idx].off + bin[idx].size > tpk_sizes[ch]) {
			fprintf(stderr, "repatch runtime_patch: donor %s entry invalid: kaos inactive\n", want);
			goto done;
		}
		snprintf(p, sizeof p, "%s/app0/tpk/Chunk%02d.tpk", fs_root, ch);
		repatch_apply(p, sizeof p, fs_root, fold);
		if (!rt_read_range(p, bin[idx].off, (size_t)bin[idx].size, &donor[hl])) {
			fprintf(stderr, "repatch runtime_patch: donor %s unreadable: kaos inactive\n", want);
			goto done;
		}
		donor_len[hl] = (size_t)bin[idx].size;
		/* donor must really carry the shirt draws + texture records the
		 * payload sizes claim, else synthesis would fail per CAT anyway */
		RtCatNode *droot = rt_cat_parse(donor[hl], donor_len[hl]);
		RtTmd dt; int have_dt = 0, donor_ok = 0;
		if (droot) {
			RtCatNode *dleaves[256], *dtmd; int n_dleaves;
			if (rt_cat_parts(droot, dleaves, &n_dleaves, &dtmd)
			    && rt_tmd_parse(dtmd->leaf, dtmd->leaf_len, &dt)) {
				have_dt = 1;
				RtTexNames dnames;
				if (rt_tex_names_of(dleaves, n_dleaves, &dnames)) {
					donor_ok = 1;
					for (int bi = 0; bi < 2 && donor_ok; bi++) {
						RtDraw sd[RT_MAX_DRAWS]; int nsd; uint32_t tris;
						if (!rt_shirt_draws(&dt, &dnames, bi ? "HIN" : "BAKU", 0, sd, &nsd, &tris)
						    || tris < 500) donor_ok = 0;
					}
				}
			}
		}
		if (have_dt) rt_tmd_free(&dt);
		rt_cat_free(droot);
		if (!donor_ok) {
			fprintf(stderr, "repatch runtime_patch: donor %s has no usable clothes00 shirt draws: kaos inactive\n", want);
			goto done;
		}
	}
	repatch_rt_payload = payload; repatch_rt_payload_len = plen; payload = 0;
	repatch_rt_donor[0] = donor[0]; repatch_rt_donor_len[0] = donor_len[0]; donor[0] = 0;
	repatch_rt_donor[1] = donor[1]; repatch_rt_donor_len[1] = donor_len[1]; donor[1] = 0;
	ok = 1;
done:
	for (int i = 0; i < 256; i++) free(bins[i]);
	free(payload); free(donor[0]); free(donor[1]);
	return ok;
}

/* DLC tahap A finalize: validasi CAT parse + pasangan H/L,
 * lalu filename gabungan base+terdaftar ke cache. Gagal apa pun
 * = registrasi batal seluruhnya / entri di-skip + log, base
 * jalan persis v188. cosinfo/accoffset/sound/action/Ui/Binary
 * tidak disentuh; tampil dressing tidak dijanjikan. */
static void repatch_wr32(uint8_t *p, uint32_t v) {
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
/* ---- DLC tahap B (v191): tabel enumerasi dressing ----
 * Tahap A mendaftarkan CAT-nya saja; dressing meng-enumerasi dari
 * cosinfo master table (base 145 master, patch 173; master =
 * FreeCos slot+74, jadi slot70-79/90-98 = master144-153/164-172),
 * accoffset (base 200 record, patch 300; penempatan aksesori),
 * nama Binary/Text/JP.cat section2 (id = slot+142 FreeCos,
 * hr+244, canbadge 2124+; base NU untuk Sakura bikini 236-240 +
 * Cute Hair 334-338), dan gate EVD per kategori (di atas).
 * Sintesis sempit dari data patch pengguna sendiri, toggle sama
 * (OFF = v190 persis, tidak ada kandidat):
 * - cosinfo: header+record karakter+master base utuh, master
 *   ditambah dari patch HANYA untuk slot FreeCos terdaftar tahap
 *   A; master baru lain di-nol-kan {0,0} (tidak ter-enumerasi).
 * - accoffset: record base utuh + record patch 200..count-1
 *   (penempatan; enumerasi tetap gate EVD+nama).
 * - JP.cat: hanya section2, hanya id tahap A (212-241, 329-343,
 *   2124-2161), hanya bila nama efektif NU/absen atau sama dengan
 *   nama base (terjemahan ID pengguna tidak ditimpa); section
 *   lain byte-identik. Input efektif = kandidat pemenang slot
 *   itu (mod ID) bila ada, kandidat sintesis menempel mod
 *   pemenang yang sama; tanpa pemenang menempel 00-update.
 * Sound/action/Ui/Binary lain tetap base; record karakter
 * hanya Ayame f2/f3 + Naraku/Kagura record utuh gated siap
 * (di bawah). Gagal parse apa pun = tabel itu dilewati +
 * log, base jalan (bukan v167 semua-sekaligus). */
static int repatch_dlc_write_cache(const char *fs_root, const char *leaf,
                                   const uint8_t *data, size_t len,
                                   char *out_path, size_t out_n) {
	char tmp[1240];
	snprintf(out_path, out_n, "%s/repatch/%s", fs_root, leaf);
	snprintf(tmp, sizeof tmp, "%s.tmp", out_path);
	FILE *f = fopen(tmp, "wb");
	const int wrote = f && fwrite(data, 1, len, f) == len;
	if (f) fclose(f);
	if (!wrote || rename(tmp, out_path)) { unlink(tmp); return 0; }
	return 1;
}
/* entri patch by-name dari indeks 00-update sendiri (bukan
 * repatch_apply: indeks base tetap efektif) */
static uint8_t *repatch_dlc_patch_entry(const char *fs_root,
                                        const char *want, size_t *out_len) {
	*out_len = 0;
	char p[1200];
	snprintf(p, sizeof p, "%s/repatch/00-update/Fnames/filename.bin",
	         fs_root);
	size_t len; uint8_t *d = repatch_read_file(p, 16u << 20, &len);
	if (!d) return 0;
	const uint32_t count = len >= 8 ? repatch_rd32(d + 4) : 0;
	uint8_t *res = 0;
	if (len >= 8 && count <= REPATCH_CHUNK_MAX_INDEX &&
	    8 + (uint64_t)count * 8 <= len)
		for (uint32_t i = 0; i < count && !res; i++) {
			const uint32_t noff = repatch_rd32(d + 8 + (size_t)i * 8);
			const uint32_t val = repatch_rd32(d + 12 + (size_t)i * 8);
			if (noff >= len || !memchr(d + noff, 0, len - noff)) continue;
			if (strcasecmp((const char *)d + noff, want)) continue;
			const int chunk = (int)(val >> 8) & 0xff;
			const int index = (int)(val >> 16);
			snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.bin",
			         fs_root, chunk);
			size_t blen; uint8_t *bd = repatch_read_file(p, 16u << 20, &blen);
			if (!bd) break;
			const uint64_t bc = blen >= 16 ? repatch_rd64(bd + 8) : 0;
			if (blen >= 16 && bc <= REPATCH_CHUNK_MAX_INDEX &&
			    16 + bc * 16 <= blen && index >= 0 && (uint64_t)index < bc) {
				const uint64_t sz = repatch_rd64(bd + 16 + (size_t)index * 16);
				const uint64_t off = repatch_rd64(bd + 24 + (size_t)index * 16);
				if (sz && sz <= (8ull << 20)) {
					snprintf(p, sizeof p,
					         "%s/repatch/00-update/tpk/Chunk%02d.tpk",
					         fs_root, chunk);
					if (rt_read_range(p, off, (size_t)sz, &res))
						*out_len = (size_t)sz;
				}
			}
			free(bd);
		}
	free(d);
	return res;
}
/* entri base by-name dari app0 langsung (chunk/index dari names) */
static uint8_t *repatch_dlc_base_entry(const char *fs_root,
                                       const RepatchNameEntry *names,
                                       int n_names, const char *want,
                                       size_t *out_len) {
	*out_len = 0;
	const int first = repatch_name_find(names, n_names, want);
	if (first < 0) return 0;
	const int chunk = names[first].chunk, index = names[first].index;
	char p[1200];
	snprintf(p, sizeof p, "%s/app0/tpk/Chunk%02d.bin", fs_root, chunk);
	size_t blen; uint8_t *bd = repatch_read_file(p, 16u << 20, &blen);
	if (!bd) return 0;
	uint8_t *res = 0;
	const uint64_t bc = blen >= 16 ? repatch_rd64(bd + 8) : 0;
	if (blen >= 16 && bc <= REPATCH_CHUNK_MAX_INDEX &&
	    16 + bc * 16 <= blen && index >= 0 && (uint64_t)index < bc) {
		const uint64_t sz = repatch_rd64(bd + 16 + (size_t)index * 16);
		const uint64_t off = repatch_rd64(bd + 24 + (size_t)index * 16);
		if (sz && sz <= (8ull << 20)) {
			snprintf(p, sizeof p, "%s/app0/tpk/Chunk%02d.tpk",
			         fs_root, chunk);
			if (rt_read_range(p, off, (size_t)sz, &res))
				*out_len = (size_t)sz;
		}
	}
	free(bd);
	return res;
}
/* cosinfo: 16B header (1,0,karakter,master), karakter x56B,
 * master x8B. slot_ok[100]: FreeCos slot terdaftar tahap A. */
static uint8_t *repatch_dlc_synth_cosinfo(const uint8_t *base, size_t blen,
                                          const uint8_t *patch, size_t plen,
                                          const char *slot_ok,
                                          size_t *out_len, int *kept,
                                          int *zeroed) {
	*out_len = 0; *kept = 0; *zeroed = 0;
	const int ayame_ready = __atomic_load_n(
		&repatch_dlc_ayame_ready_shared, __ATOMIC_ACQUIRE);
	const int ryofu_ready = __atomic_load_n(
		&repatch_dlc_ryofu_ready_shared, __ATOMIC_ACQUIRE);
	const int naraku_ready = __atomic_load_n(
		&repatch_dlc_naraku_ready_shared, __ATOMIC_ACQUIRE);
	const int kagura_ready = __atomic_load_n(
		&repatch_dlc_kagura_ready_shared, __ATOMIC_ACQUIRE);
	if (blen < 16 || plen < 16) return 0;
	const uint32_t bchars = repatch_rd32(base + 8);
	const uint32_t bmaster = repatch_rd32(base + 12);
	const uint32_t pchars = repatch_rd32(patch + 8);
	const uint32_t pmaster = repatch_rd32(patch + 12);
	if (!bchars || bchars > 64 || !bmaster || bmaster > 256 ||
	    !pchars || pchars > 64 || pmaster <= bmaster || pmaster > 256)
		return 0;
	/* ukuran entri chunk bisa ber-padding ekor (accoffset base
	 * 9664 = rumus 9656 + 8): terima padding <64, tolak kurang */
	if (blen < 16 + (size_t)bchars * 56 + (size_t)bmaster * 8 ||
	    blen >= 16 + (size_t)bchars * 56 + (size_t)bmaster * 8 + 64 ||
	    plen < 16 + (size_t)pchars * 56 + (size_t)pmaster * 8 ||
	    plen >= 16 + (size_t)pchars * 56 + (size_t)pmaster * 8 + 64)
		return 0;
	const size_t olen = 16 + (size_t)bchars * 56 + (size_t)pmaster * 8;
	uint8_t *out = calloc(1, olen);
	if (!out) return 0;
	memcpy(out, base, 16 + (size_t)bchars * 56 + (size_t)bmaster * 8);
	repatch_wr32(out + 12, pmaster);
	/* Ayame siap: record pl28 f2/f3 underwear normal/transform
	 * base placeholder 6/6 -> patch 124/124, HANYA bila f0/f1
	 * efektif+patch sama persis 1/69 dan f2/f3 efektif masih
	 * placeholder base (atau sudah 124/124). Record lain dan
	 * kustomisasi pengguna tidak disentuh. */
	if (ayame_ready && bchars > 28 && pchars > 28) {
		const size_t roff = 16 + 28 * 56;
		const uint32_t ef01 = repatch_rd32(base + roff);
		const uint32_t pf01 = repatch_rd32(patch + roff);
		const uint32_t ef23 = repatch_rd32(base + roff + 4);
		const uint32_t pf23 = repatch_rd32(patch + roff + 4);
		if (ef01 == pf01 && ef01 == (1u | 69u << 16) &&
		    pf23 == (124u | 124u << 16) &&
		    (ef23 == (6u | 6u << 16) || ef23 == pf23))
			repatch_wr32(out + roff + 4, pf23);
	}
	/* Naraku pl33/Kagura pl34 siap: record base kosong total
	 * (f0-f3=0, f4-f13=-1, f14-f23=2, rambut -1) -> salin
	 * record patch 56B UTUH (f0/f1/f2/f3 + f4 aksesori
	 * default Naraku 76 + f14 + rambut hr85/86; arti field
	 * tidak ditebak satu-satu). Guard sempit pola Ayame:
	 * hanya bila record efektif masih kosong persis base
	 * atau sudah sama patch, DAN record patch persis audit
	 * (pl33 24/164/122/122 hr85, pl34 25/166/123/123 hr86);
	 * kustomisasi pengguna tidak ditimpa. Master164-167
	 * patch {0,0}: hasil tahap B sama dengan/tanpa slot_ok,
	 * enumerasi dressing FreeCos90-93 tetap ditahan tahap C. */
	{
		static const struct { int pl, f0, f1, f2, hr; }
		nk[2] = { { 33, 24, 164, 122, 85 },
		          { 34, 25, 166, 123, 86 } };
		for (int i = 0; i < 2; i++) {
			const int ready = i == 0 ? naraku_ready
			                         : kagura_ready;
			const int pl = nk[i].pl;
			if (!ready || bchars <= (uint32_t)pl ||
			    pchars <= (uint32_t)pl)
				continue;
			const size_t roff = 16 + (size_t)pl * 56;
			const uint8_t *erec = base + roff;
			const uint8_t *prec = patch + roff;
			int empty = 1;
			for (int f = 0; f < 28; f++) {
				const uint32_t v = repatch_rd32(erec + f * 2) & 0xffffu;
				const uint32_t want = f < 4 ? 0u
					: f < 14 ? 0xffffu
					: f < 24 ? 2u
					: f < 27 ? 0xffffu : 0u;
				if (v != want) empty = 0;
			}
			const int patch_exact =
				(repatch_rd32(prec) & 0xffffu) == (uint32_t)nk[i].f0 &&
				(repatch_rd32(prec) >> 16) == (uint32_t)nk[i].f1 &&
				(repatch_rd32(prec + 4) & 0xffffu) == (uint32_t)nk[i].f2 &&
				(repatch_rd32(prec + 4) >> 16) == (uint32_t)nk[i].f2 &&
				(repatch_rd32(prec + 48) & 0xffffu) == (uint32_t)nk[i].hr &&
				(repatch_rd32(prec + 48) >> 16) == (uint32_t)nk[i].hr;
			if (patch_exact &&
			    (empty || !memcmp(erec, prec, 56)))
				memcpy(out + roff, prec, 56);
		}
	}
	/* Ryofu siap: master72 (Ninja30 normal+transform)
	 * record patch (4,0,0,0) vs base (0,0,0,0). Kata
	 * pertama master = tipe Bura part loader
	 * (Bura=2713+(style%20)+20*rec0), jadi tanpa ini
	 * daleman atas Ryofu Bura00_06, patch Bura04_06.
	 * Satu-satunya master kostum DLC pl25-34 yang
	 * berubah base->patch (audit daleman 2026-12-22).
	 * Hanya bila record efektif masih base persis dan
	 * patch persis audit; kustomisasi utuh. */
	if (ryofu_ready && bmaster > 72 && pmaster > 72) {
		uint8_t *orec = out + 16 + (size_t)bchars * 56 + 72 * 8;
		const uint8_t *prec = patch + 16 + (size_t)pchars * 56
			+ 72 * 8;
		if (!repatch_rd32(orec) && !repatch_rd32(orec + 4) &&
		    repatch_rd32(prec) == 4 && !repatch_rd32(prec + 4))
			memcpy(orec, prec, 8);
	}
	const uint8_t *ptail = patch + 16 + (size_t)pchars * 56;
	uint8_t *otail = out + 16 + (size_t)bchars * 56;
	for (uint32_t m = bmaster; m < pmaster; m++) {
		const int slot = (int)m - 74;   /* master = FreeCos slot+74 */
		if (slot >= 0 && slot < 100 && slot_ok[slot]) {
			memcpy(otail + (size_t)m * 8, ptail + (size_t)m * 8, 8);
			(*kept)++;
		} else (*zeroed)++;   /* {0,0}: tidak ter-enumerasi */
	}
	*out_len = olen;
	return out;
}
/* accoffset: 8B header (count,0), count x48B + sentinel nol 48B */
static uint8_t *repatch_dlc_synth_accoffset(const uint8_t *base, size_t blen,
                                            const uint8_t *patch, size_t plen,
                                            size_t *out_len) {
	*out_len = 0;
	if (blen < 8 || plen < 8) return 0;
	const uint32_t bcount = repatch_rd32(base);
	const uint32_t pcount = repatch_rd32(patch);
	if (!bcount || bcount > 512 || pcount <= bcount || pcount > 512)
		return 0;
	if (blen < 8 + ((size_t)bcount + 1) * 48 ||
	    blen >= 8 + ((size_t)bcount + 1) * 48 + 64 ||
	    plen < 8 + ((size_t)pcount + 1) * 48 ||
	    plen >= 8 + ((size_t)pcount + 1) * 48 + 64)
		return 0;
	const size_t olen = 8 + ((size_t)pcount + 1) * 48;
	uint8_t *out = calloc(1, olen);
	if (!out) return 0;
	memcpy(out, base, 8 + (size_t)bcount * 48);
	repatch_wr32(out, pcount);
	memcpy(out + 8 + (size_t)bcount * 48,
	       patch + 8 + (size_t)bcount * 48,
	       (size_t)(pcount - bcount) * 48);
	*out_len = olen;   /* sentinel nol dari calloc */
	return out;
}
/* plbodyscl: header 68B (u32 16 + 16 offset string nama bone),
 * record karakter 16 bone x 24B (offset vec3 + scale vec3 f32)
 * = 384B. Base v1.00 hanya 33 record (pl00-pl32, 12928B,
 * string @12740); patch 35 record (13696B, string @13508).
 * Tanpa record pl33/pl34 guest membaca skala nol -> cast
 * terbentuk + draw ter-submit tetapi model degenerate/tidak
 * terlihat (log+video vc212 2026-12-22; Ayame/Ryofu terlihat
 * karena record base mereka ada identitas 1,0). Sintesis:
 * record pl00-pl32 efektif utuh (tweak patch pl25/26/28-32
 * TIDAK diambil, karakter terbukti tidak berubah), append
 * record patch pl33 (root 0,93) / pl34 (identitas) hanya
 * bila karakter itu siap; yang tidak siap diisi identitas
 * 1,0 (bukan nol) supaya struktur 35 record utuh. Offset
 * string header digeser +768. Gagal validasi = lewati. */
static int repatch_dlc_bodyscl_record_ok(const uint8_t *rec,
                                         float root_scale) {
	for (int bone = 0; bone < 16; bone++) {
		const uint8_t *b = rec + bone * 24;
		for (int k = 0; k < 3; k++)
			if (repatch_rd32(b + k * 4)) return 0;
		const float want = bone == 0 ? root_scale : 1.0f;
		uint32_t want_bits;
		memcpy(&want_bits, &want, 4);
		for (int k = 0; k < 3; k++)
			if (repatch_rd32(b + 12 + k * 4) != want_bits)
				return 0;
	}
	return 1;
}
static uint8_t *repatch_dlc_synth_plbodyscl(const uint8_t *base,
                                            size_t blen,
                                            const uint8_t *patch,
                                            size_t plen,
                                            size_t *out_len) {
	*out_len = 0;
	const int naraku_ready = __atomic_load_n(
		&repatch_dlc_naraku_ready_shared, __ATOMIC_ACQUIRE);
	const int kagura_ready = __atomic_load_n(
		&repatch_dlc_kagura_ready_shared, __ATOMIC_ACQUIRE);
	if (!naraku_ready && !kagura_ready) return 0;
	if (blen != 12928 || plen != 13696) return 0;
	if (repatch_rd32(base) != 16 || repatch_rd32(patch) != 16)
		return 0;
	for (int i = 0; i < 16; i++) {
		const uint32_t bo = repatch_rd32(base + 4 + i * 4);
		const uint32_t po = repatch_rd32(patch + 4 + i * 4);
		if (bo < 12740 || bo >= blen || po != bo + 768)
			return 0;
		if (strcmp((const char *)base + bo,
		           (const char *)patch + po))
			return 0;
	}
	if (!repatch_dlc_bodyscl_record_ok(patch + 12740, 0.93f) ||
	    !repatch_dlc_bodyscl_record_ok(patch + 13124, 1.0f))
		return 0;
	uint8_t *out = calloc(1, plen);
	if (!out) return 0;
	memcpy(out, base, 12740);
	for (int i = 0; i < 16; i++)
		repatch_wr32(out + 4 + i * 4,
		             repatch_rd32(base + 4 + i * 4) + 768);
	for (int i = 0; i < 2; i++) {
		const int ready = i == 0 ? naraku_ready : kagura_ready;
		uint8_t *rec = out + 12740 + i * 384;
		if (ready) {
			memcpy(rec, patch + 12740 + i * 384, 384);
		} else {
			const float one = 1.0f;
			uint32_t bits;
			memcpy(&bits, &one, 4);
			for (int bone = 0; bone < 16; bone++)
				for (int k = 0; k < 3; k++)
					repatch_wr32(rec + bone * 24 + 12 +
					             k * 4, bits);
		}
	}
	memcpy(out + 13508, base + 12740, blen - 12740);
	*out_len = plen;
	return out;
}
/* weaponinfo: 79 record x 128B (8 string nama bone 16B).
 * Record pl28-pl34 base kosong; Ayame/Ryofu terbukti terlihat
 * begitu, jadi ini bukan akar badan tak terlihat. Hanya
 * record pl33/pl34 patch yang disalin gated siap (attach
 * senjata/efek), record lain efektif utuh. */
static uint8_t *repatch_dlc_synth_weaponinfo(const uint8_t *base,
                                             size_t blen,
                                             const uint8_t *patch,
                                             size_t plen,
                                             size_t *out_len) {
	*out_len = 0;
	const int naraku_ready = __atomic_load_n(
		&repatch_dlc_naraku_ready_shared, __ATOMIC_ACQUIRE);
	const int kagura_ready = __atomic_load_n(
		&repatch_dlc_kagura_ready_shared, __ATOMIC_ACQUIRE);
	if (!naraku_ready && !kagura_ready) return 0;
	if (blen != 10112 || plen != 10112) return 0;
	uint8_t *out = malloc(blen);
	if (!out) return 0;
	memcpy(out, base, blen);
	if (naraku_ready)
		memcpy(out + 33 * 128, patch + 33 * 128, 128);
	if (kagura_ready)
		memcpy(out + 34 * 128, patch + 34 * 128, 128);
	*out_len = blen;
	return out;
}
/* JP.cat section2: tabel string ber-id (indeks 12B: 0,id,offset) */
typedef struct { uint32_t id; const char *str; } RepatchTextEnt;
static int repatch_dlc_text_section(const uint8_t *d, size_t len, int want_sec,
                                    RepatchTextEnt **out_ents, int *out_n,
                                    const uint8_t **sec_base,
                                    size_t *sec_size, uint32_t *hdr_size,
                                    uint32_t *align) {
	*out_ents = 0; *out_n = 0;
	if (len < 64) return 0;
	const uint32_t hs = repatch_rd32(d + 12);
	const uint32_t sc = repatch_rd32(d + 24);
	if (hs < 32 || hs > 4096 || !sc || sc > 64 || want_sec >= (int)sc)
		return 0;
	if ((size_t)hs + 20 + (size_t)sc * 8 > len) return 0;
	const uint32_t al = repatch_rd32(d + hs + 12);
	if (al != 16 && al != 64) return 0;
	const uint32_t soff = repatch_rd32(d + hs + 20 + (size_t)want_sec * 4);
	const uint32_t ssz = repatch_rd32(d + hs + 20 + (size_t)sc * 4 +
	                                  (size_t)want_sec * 4);
	if ((size_t)hs + soff + ssz > len || ssz < 12) return 0;
	const uint8_t *sec = d + hs + soff;
	const uint32_t first = repatch_rd32(sec + 8);
	if (!first || first % 12 || first > ssz) return 0;
	const int n = (int)(first / 12);
	if (n > 8192) return 0;
	RepatchTextEnt *ents = calloc((size_t)n, sizeof *ents);
	if (!ents) return 0;
	for (int i = 0; i < n; i++) {
		const uint32_t id = repatch_rd32(sec + (size_t)i * 12 + 4);
		const uint32_t so = repatch_rd32(sec + (size_t)i * 12 + 8);
		if (so >= ssz || !memchr(sec + so, 0, ssz - so)) {
			free(ents); return 0;
		}
		ents[i].id = id;
		ents[i].str = (const char *)sec + so;
	}
	*out_ents = ents; *out_n = n;
	*sec_base = sec; *sec_size = ssz; *hdr_size = hs; *align = al;
	return 1;
}
static const char *repatch_dlc_text_find(const RepatchTextEnt *ents, int n,
                                         uint32_t id) {
	for (int i = 0; i < n; i++)
		if (ents[i].id == id) return ents[i].str;
	return 0;
}
static int repatch_dlc_name_id_stageb(uint32_t id) {
	return (id >= 212 && id <= 241) ||   /* FreeCos70-99: slot+142 */
	       (id >= 329 && id <= 343) ||   /* hr85-99: hr+244 */
	       (id >= 2124 && id <= 2161) || /* canbadge00-37 */
	       /* aksesori terbukti nama NU base -> patch (588+idx):
	        * idx34 Sakura Hairclip, 59/60 Sakura Earrings/
	        * Sunglasses, 76/77 Naraku Bag/Kagura, 100 Sakura
	        * Kodachi, 144 Asuka Cute Scarf */
	       id == 622 || id == 647 || id == 648 || id == 664 ||
	       id == 665 || id == 688 || id == 732;
}
/* JP.cat efektif + nama patch tahap B; 0 bila tidak ada isian */
static uint8_t *repatch_dlc_synth_jp(const uint8_t *eff, size_t elen,
                                     const uint8_t *base, size_t blen,
                                     const uint8_t *patch, size_t plen,
                                     size_t *out_len, int *filled) {
	*out_len = 0; *filled = 0;
	RepatchTextEnt *ee = 0, *be = 0, *pe = 0;
	int en = 0, bn = 0, pn = 0;
	const uint8_t *esec = 0, *bsec = 0, *psec = 0;
	size_t esz = 0, bsz = 0, psz = 0;
	uint32_t hs = 0, al = 0, ths = 0, tal = 0;
	uint8_t *out = 0;
	if (!repatch_dlc_text_section(eff, elen, 2, &ee, &en, &esec, &esz,
	                              &hs, &al)) goto done;
	if (!repatch_dlc_text_section(base, blen, 2, &be, &bn, &bsec, &bsz,
	                              &ths, &tal)) goto done;
	if (!repatch_dlc_text_section(patch, plen, 2, &pe, &pn, &psec, &psz,
	                              &ths, &tal)) goto done;
	/* section2 baru: indeks sama, blob string dibangun ulang */
	size_t blob = 0;
	for (int i = 0; i < en; i++) {
		const char *s = ee[i].str;
		if (repatch_dlc_name_id_stageb(ee[i].id)) {
			const char *ps = repatch_dlc_text_find(pe, pn, ee[i].id);
			const char *bs = repatch_dlc_text_find(be, bn, ee[i].id);
			if (ps && strcmp(ps, "NU") &&
			    (!strcmp(s, "NU") || (bs && !strcmp(s, bs))))
				s = ps;
		}
		blob += strlen(s) + 1;
	}
	{
		const uint32_t sc = repatch_rd32(eff + 24);
		const size_t newsec_sz = (size_t)en * 12 + blob;
		/* ukuran total: header + tabel + section align, sec2 diganti */
		size_t payload = (20 + (size_t)sc * 8 + al - 1) / al * al;
		size_t sec_off[64], sec_sz[64];
		for (uint32_t s = 0; s < sc; s++) {
			const uint32_t soff = repatch_rd32(eff + hs + 20 + (size_t)s * 4);
			const uint32_t ssz = repatch_rd32(eff + hs + 20 +
			                                  (size_t)sc * 4 + (size_t)s * 4);
			if ((size_t)hs + soff + ssz > elen) goto done;
			sec_off[s] = payload;
			sec_sz[s] = s == 2 ? newsec_sz : ssz;
			payload = (payload + sec_sz[s] + al - 1) / al * al;
		}
		out = calloc(1, (size_t)hs + payload);
		if (!out) goto done;
		memcpy(out, eff, hs);   /* header (X, section_count) utuh */
		repatch_wr32(out + 16, (uint32_t)payload);
		memcpy(out + hs, eff + hs, 20 + (size_t)sc * 8);
		for (uint32_t s = 0; s < sc; s++) {
			repatch_wr32(out + hs + 20 + (size_t)s * 4,
			             (uint32_t)sec_off[s]);
			repatch_wr32(out + hs + 20 + (size_t)sc * 4 + (size_t)s * 4,
			             (uint32_t)sec_sz[s]);
			if (s != 2)
				memcpy(out + hs + sec_off[s],
				       eff + hs + repatch_rd32(eff + hs + 20 +
				                               (size_t)s * 4),
				       sec_sz[s]);
		}
		uint8_t *ns = out + hs + sec_off[2];
		size_t at = (size_t)en * 12;
		for (int i = 0; i < en; i++) {
			const char *s = ee[i].str;
			if (repatch_dlc_name_id_stageb(ee[i].id)) {
				const char *ps = repatch_dlc_text_find(pe, pn, ee[i].id);
				const char *bs = repatch_dlc_text_find(be, bn, ee[i].id);
				if (ps && strcmp(ps, "NU") && strcmp(ps, s) &&
				    (!strcmp(s, "NU") || (bs && !strcmp(s, bs)))) {
					s = ps; (*filled)++;
				}
			}
			repatch_wr32(ns + (size_t)i * 12, 0);
			repatch_wr32(ns + (size_t)i * 12 + 4, ee[i].id);
			repatch_wr32(ns + (size_t)i * 12 + 8, (uint32_t)at);
			memcpy(ns + at, s, strlen(s) + 1);
			at += strlen(s) + 1;
		}
		if (!*filled) { free(out); out = 0; goto done; }
		*out_len = (size_t)hs + payload;
	}
done:
	free(ee); free(be); free(pe);
	return out;
}
/* satu tabel tahap B: sintesis -> cache -> kandidat atas slot base */
static void repatch_dlc_stageb_table(const char *fs_root,
                                     const RepatchSet *mods,
                                     const RepatchNameEntry *names,
                                     int n_names, RepatchWalk *w,
                                     int update_mod, const char *internal,
                                     const char *cache_leaf,
                                     const char *slot_ok) {
	const int first = repatch_name_find(names, n_names, internal);
	if (first < 0) {
		fprintf(stderr, "repatch dlc-stageb: %s tidak ada di filename base, dilewati\n",
		        internal);
		return;
	}
	size_t blen = 0, plen = 0;
	uint8_t *base = repatch_dlc_base_entry(fs_root, names, n_names,
	                                       internal, &blen);
	uint8_t *patch = repatch_dlc_patch_entry(fs_root, internal, &plen);
	if (!base || !patch) {
		fprintf(stderr, "repatch dlc-stageb: %s base/patch tidak terbaca (base %zu, patch %zu), dilewati\n",
		        internal, blen, plen);
		free(base); free(patch);
		return;
	}
	/* pemenang slot saat ini (mod pengguna prioritas tertinggi) */
	int winner_mod = -1;
	uint8_t *eff = 0; size_t elen = 0;
	for (int k = 0; k < w->n_cand; k++) {
		RepatchChunkCand *c = &w->cand[k];
		if (c->mod == update_mod || c->delta_synth) continue;
		if (c->chunk != names[first].chunk ||
		    c->index != names[first].index) continue;
		if (winner_mod >= 0 && c->mod >= winner_mod) continue;
		uint8_t *d = 0;
		if (c->file_size && c->file_size <= (8ull << 20) &&
		    rt_read_range(c->path, c->src_off, (size_t)c->file_size, &d)) {
			free(eff); eff = d; elen = (size_t)c->file_size;
			winner_mod = c->mod;
		}
	}
	if (!eff) { eff = base; elen = blen; base = 0; }
	size_t olen = 0; uint8_t *out = 0;
	int kept = 0, zeroed = 0, filled = 0;
	if (!strcmp(internal, "Binary/Param/Player/cosinfo.bin"))
		out = repatch_dlc_synth_cosinfo(eff, elen, patch, plen,
		                                slot_ok, &olen, &kept, &zeroed);
	else if (!strcmp(internal, "Binary/Param/Player/accoffset.bin"))
		out = repatch_dlc_synth_accoffset(eff, elen, patch, plen, &olen);
	else if (!strcmp(internal, "Binary/Param/Player/plbodyscl.bin"))
		out = repatch_dlc_synth_plbodyscl(eff, elen, patch, plen, &olen);
	else if (!strcmp(internal, "Binary/Param/Player/weaponinfo.bin"))
		out = repatch_dlc_synth_weaponinfo(eff, elen, patch, plen, &olen);
	else if (!strcmp(internal, "Binary/Text/JP.cat")) {
		size_t bblen = 0;
		uint8_t *bbase = base ? base
			: repatch_dlc_base_entry(fs_root, names, n_names,
			                         internal, &bblen);
		if (base) bblen = blen;
		out = repatch_dlc_synth_jp(eff, elen, bbase ? bbase : eff,
		                           bbase ? bblen : elen, patch, plen,
		                           &olen, &filled);
		if (bbase != base) free(bbase);
	}
	if (!out) {
		fprintf(stderr, "repatch dlc-stageb: %s sintesis gagal/format tidak cocok (efektif %zu, patch %zu), base/pemenang utuh\n",
		        internal, elen, plen);
		free(base); free(patch); free(eff == base ? 0 : eff);
		return;
	}
	char cache_path[1200];
	if (!repatch_dlc_write_cache(fs_root, cache_leaf, out, olen,
	                             cache_path, sizeof cache_path)) {
		fprintf(stderr, "repatch dlc-stageb: %s cache gagal ditulis, dilewati\n",
		        internal);
		free(base); free(patch); free(out);
		if (eff != base) free(eff);
		return;
	}
	free(out);
	const int cand_mod = winner_mod >= 0 ? winner_mod : update_mod;
	for (int i = first; i < n_names &&
	     !strcasecmp(names[i].name, internal); i++) {
		if (w->n_cand == w->cap_cand) {
			const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
			RepatchChunkCand *c = realloc(w->cand,
			                              (size_t)cap * sizeof *c);
			if (!c) break;
			w->cand = c; w->cap_cand = cap;
		}
		RepatchChunkCand *c = &w->cand[w->n_cand];
		c->mod = cand_mod; c->chunk = names[i].chunk;
		c->index = names[i].index; c->file_size = olen;
		c->src_off = 0; c->dynamic = 0; c->patch_entry = 1; c->acc_fill = 0;
		c->delta_synth = c->shirt_eligible = c->break_eligible = 0;
		c->path = strdup(cache_path);
		c->internal = strdup(names[i].name);
		if (!c->path || !c->internal) {
			free(c->path); free(c->internal); continue;
		}
		w->n_cand++;
	}
	fprintf(stderr, "repatch dlc-stageb: %s disintesis %zu bytes (efektif %zu dari %s, patch %zu; master-kept %d master-nol %d nama-diisi %d) -> kandidat mod \"%s\" atas Chunk%02d idx %d\n",
	        internal, olen, elen,
	        winner_mod >= 0 ? mods->name[winner_mod] : "base", plen,
	        kept, zeroed, filled, mods->name[cand_mod],
	        names[first].chunk, names[first].index);
	free(base); free(patch);
	if (eff != base) free(eff);
}
static void repatch_dlc_stageb(const char *fs_root, const RepatchSet *mods,
                               const RepatchNameEntry *names, int n_names,
                               RepatchWalk *w) {
	int update_mod = -1;
	for (int i = 0; i < mods->n; i++)
		if (!strcmp(mods->name[i], "00-update")) update_mod = i;
	if (update_mod < 0) return;
	char slot_ok[100] = {0};
	int freecos = 0;
	for (int i = 0; i < repatch_dlc_n; i++) {
		RepatchDlcEntry *de = &repatch_dlc_entries[i];
		if (!de->keep || de->cat != REPATCH_DLC_FREECOS) continue;
		const char *p = de->name + 22;   /* Model/Costume/FreeCos/NN */
		if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9') {
			const int slot = (p[0] - '0') * 10 + (p[1] - '0');
			if (!slot_ok[slot]) freecos++;
			slot_ok[slot] = 1;
		}
	}
	fprintf(stderr, "repatch dlc-stageb: mulai (FreeCos slot terdaftar %d; cosinfo/accoffset/JP.cat sempit, sound/action/Ui base)\n",
	        freecos);
	repatch_dlc_stageb_table(fs_root, mods, names, n_names, w, update_mod,
	                         "Binary/Param/Player/cosinfo.bin",
	                         ".dlc-stageb-cosinfo.bin", slot_ok);
	repatch_dlc_stageb_table(fs_root, mods, names, n_names, w, update_mod,
	                         "Binary/Param/Player/accoffset.bin",
	                         ".dlc-stageb-accoffset.bin", slot_ok);
	repatch_dlc_stageb_table(fs_root, mods, names, n_names, w, update_mod,
	                         "Binary/Text/JP.cat",
	                         ".dlc-stageb-jp.cat", slot_ok);
	/* plbodyscl/weaponinfo hanya bila Naraku/Kagura siap;
	 * fungsi sintesisnya sendiri gagal tertutup bila tidak. */
	if (__atomic_load_n(&repatch_dlc_naraku_ready_shared,
	                    __ATOMIC_ACQUIRE) ||
	    __atomic_load_n(&repatch_dlc_kagura_ready_shared,
	                    __ATOMIC_ACQUIRE)) {
		repatch_dlc_stageb_table(
			fs_root, mods, names, n_names, w, update_mod,
			"Binary/Param/Player/plbodyscl.bin",
			".dlc-stageb-plbodyscl.bin", slot_ok);
		repatch_dlc_stageb_table(
			fs_root, mods, names, n_names, w, update_mod,
			"Binary/Param/Player/weaponinfo.bin",
			".dlc-stageb-weaponinfo.bin", slot_ok);
	}
}
/* ---- Ayame pl28 + CE0002 validasi finalize (2026-12-21) ----
 * Ayame atomik 20/20: H/L hanya 10 CAT model/kostum, effect/
 * motion CAT parse, non-CAT header persis. Anim patch 452
 * TIDAK PERNAH diserve whole-file: 55 entri ekstra semua nol
 * di ekor tiap tabel (terbukti 26 karakter base+patch), jadi
 * konversi = potong 55 nol x3 tabel + N:=397 tanpa remap.
 * Tolak bila ekor nonzero/ones tidak cocok/flag bukan 0/1/
 * ukuran tidak cocok rumus (jangan tebak). */
static uint8_t *repatch_dlc_ayame_anim397(const uint8_t *d, size_t len,
                                          size_t *out_len) {
	*out_len = 0;
	if (!d || len < 20) return 0;
	const uint32_t v = repatch_rd32(d), n = repatch_rd32(d + 4),
		a = repatch_rd32(d + 8), b = repatch_rd32(d + 12),
		c = repatch_rd32(d + 16);
	if (v != 104 || n != 452 || a > 397 || b > 397 || c > 397)
		return 0;
	const size_t need = 20 + 452 * 4 + (size_t)a * 724 + 452 * 4 +
	                    (size_t)b * 772 + 452 * 4;
	if (len < need) return 0;
	const size_t t1 = 20, s1 = t1 + 452 * 4,
	             t2 = s1 + (size_t)a * 724, s2 = t2 + 452 * 4,
	             t3 = s2 + (size_t)b * 772, s3 = t3 + 452 * 4;
	for (int t = 0; t < 3; t++) {
		const size_t at = t == 0 ? t1 : t == 1 ? t2 : t3;
		uint32_t ones = 0;
		for (int i = 0; i < 452; i++) {
			const uint32_t f = repatch_rd32(d + at + (size_t)i * 4);
			if (f > 1) return 0;
			if (i >= 397 && f) return 0;   /* ekor 55 wajib nol */
			if (i < 397) ones += f;
		}
		if (ones != (t == 0 ? a : t == 1 ? b : c)) return 0;
	}
	*out_len = len - 3 * 55 * 4;
	uint8_t *out = malloc(*out_len);
	if (!out) { *out_len = 0; return 0; }
	uint8_t *w = out;
	memcpy(w, d, 20); repatch_wr32(w + 4, 397); w += 20;
	memcpy(w, d + t1, 397 * 4); w += 397 * 4;
	memcpy(w, d + s1, (size_t)a * 724); w += (size_t)a * 724;
	memcpy(w, d + t2, 397 * 4); w += 397 * 4;
	memcpy(w, d + s2, (size_t)b * 772); w += (size_t)b * 772;
	memcpy(w, d + t3, 397 * 4); w += 397 * 4;
	memcpy(w, d + s3, len - s3);
	return out;
}
static int repatch_mem_contains(const uint8_t *d, size_t len,
                                const char *needle) {
	const size_t nl = strlen(needle);
	if (!d || len < nl) return 0;
	for (size_t i = 0; i + nl <= len; i++)
		if (!memcmp(d + i, needle, nl)) return 1;
	return 0;
}
/* Rin pl26 heavy loop (laporan HP vc211 + video 2026-12-21):
 * cue act26_kurukuru adalah satu-satunya cue infinite di ACB
 * patch Rin (CueId 209, Length -1, waveform embedded Id0
 * LoopFlag 2, LoopStart 9891/LoopEnd 48673 @22050 = loop
 * 1,759 dtk). Anim patch memuat 5 event start (-2) cue ini di
 * script heavy yoran tetapi hanya 1 event stop (-3) di script
 * terakhir; log vc211 buta cue/action dan video membuktikan
 * loop tetap bunyi sesudah ninpo/idle, jadi stop tidak
 * tercapai/tertumpuk di jalur base eboot + data patch ini.
 * Perbaikan data sempit, ukuran file sama: cue dibuat finite
 * persis durasi waveform-nya (48673 sampel = 2207 ms) dan
 * LoopFlag 2->1 (nilai semua cue finite lain di ACB ini),
 * sehingga tiap start heavy bunyi sekali 2,2 dtk lalu berhenti
 * sendiri; start berikutnya di chain yang sama tetap bunyi.
 * Fingerprint persis ACB audit (1225984B, baris CueTable 200
 * CueId209/RefIndex200/Length-1 di offset 3534, baris
 * WaveformTable 200 Id0/streaming0/kanal1/LoopFlag2/22050/
 * 48673 sampel/ext0 di offset 11377, nama cue ada): versi
 * lain gagal tertutup ke ACB original (loop lama, karakter
 * tetap jalan), tidak ditebak. Mod pengguna pl26.acb tetap
 * menang lewat kandidat overlay mod sesudah kandidat ini. */
static int repatch_dlc_rin_acb_finite_kurukuru(uint8_t *d, size_t len) {
	static const uint8_t cue_row[10] = {
		0, 0, 0, 209, 0, 200, 0xff, 0xff, 0xff, 0xff };
	static const uint8_t wave_row[13] = {
		0, 0, 0, 1, 2, 0x56, 0x22, 0, 0, 0xbe, 0x21, 0, 0 };
	if (!d || len != 1225984 || memcmp(d, "@UTF", 4) ||
	    memcmp(d + 3534, cue_row, sizeof cue_row) ||
	    memcmp(d + 11377, wave_row, sizeof wave_row) ||
	    !repatch_mem_contains(d, len, "act26_kurukuru"))
		return 0;
	d[3540] = 0; d[3541] = 0; d[3542] = 0x08; d[3543] = 0x9f;
	d[11381] = 1;
	return 1;
}
/* Naraku pl33 ironball loop (audit 2026-12-22, pola persis Rin
 * di atas): cue act33_ironball_kaiten adalah satu-satunya cue
 * infinite di ACB patch Naraku (CueId 49, Length -1, waveform
 * embedded Id5 kanal2 LoopFlag 2, LoopStart 6140/LoopEnd 14353
 * @22050 = loop 0,372 dtk). Anim patch memuat 1 event start
 * (-2, frame 44) dan 0 event stop (-3), jadi sekali start cue
 * ini tidak punya penentu berhenti selain handle cue: risiko
 * loop selamanya sama seperti Rin. Perbaikan data sempit,
 * ukuran file sama: cue dibuat finite persis durasi
 * waveform-nya (14353 sampel = floor 650 ms, konvensi Length
 * 257 cue finite lain di ACB ini) dan LoopFlag 2->1, sehingga
 * tiap start bunyi sekali 0,65 dtk lalu berhenti sendiri;
 * start berikutnya tetap bunyi. Spin yang ditahan >0,65 dtk
 * tanpa start baru akan senyap: trade-off sama seperti Rin.
 * Fingerprint persis ACB audit (1439616B Chunk29 idx6, baris
 * CueTable 49 CueId49/RefIndex49/Length-1 di offset 2024,
 * baris WaveformTable 50 Id5/streaming0/kanal2/LoopFlag2/
 * 22050/14353 sampel/ext0 di offset 11539, nama cue ada):
 * versi lain gagal tertutup ke ACB original (loop lama,
 * karakter tetap jalan), tidak ditebak. Mod pengguna
 * pl33.acb tetap menang lewat kandidat overlay mod sesudah
 * kandidat ini. Simulasi: audit-naraku-ironball-loop-20261222. */
static int repatch_dlc_naraku_acb_finite_ironball(uint8_t *d,
                                                  size_t len) {
	static const uint8_t cue_row[10] = {
		0, 0, 0, 49, 0, 49, 0xff, 0xff, 0xff, 0xff };
	static const uint8_t wave_row[13] = {
		0, 5, 0, 2, 2, 0x56, 0x22, 0, 0, 0x38, 0x11, 0, 0 };
	if (!d || len != 1439616 || memcmp(d, "@UTF", 4) ||
	    memcmp(d + 2024, cue_row, sizeof cue_row) ||
	    memcmp(d + 11539, wave_row, sizeof wave_row) ||
	    !repatch_mem_contains(d, len, "act33_ironball_kaiten"))
		return 0;
	d[2030] = 0; d[2031] = 0; d[2032] = 0x02; d[2033] = 0x8a;
	d[11543] = 1;
	return 1;
}
/* Fingerprint CE0002 data audit: versi patch lain yang tidak
 * cocok gagal tertutup, bukan ditebak setara. */
static int repatch_dlc_ce0002_fingerprint(const RepatchDlcEntry *de) {
	if (!strcasecmp(de->name, "Placement/special/sp002.cat"))
		return !de->replace && de->chunk == 27 &&
		       de->index == 420 && de->size == 10560;
	if (!strcasecmp(de->name, "Placement/special/sp003.cat"))
		return !de->replace && de->chunk == 27 &&
		       de->index == 421 && de->size == 9920;
	if (!strcasecmp(de->name, "Binary/Mission/special.bin"))
		return de->replace && de->chunk == 27 &&
		       de->index == 339 && de->size == 5056;
	if (!strcasecmp(de->name, "Binary/Adv/AdvSpt_DLC01.cat"))
		return de->replace && de->chunk == 27 &&
		       de->index == 333 && de->size == 114304;
	return 0;
}
static int repatch_dlc_ce0002_descriptor_ok(const uint8_t *d,
                                            size_t len) {
	if (!d || len != 5056 || repatch_rd32(d) != 14) return 0;
	static const struct { int rec, stage, player; } want[2] = {
		{2, 23, 14}, {3, 5, 4},
	};
	for (int i = 0; i < 2; i++) {
		const uint8_t *r = d + 4 + (size_t)want[i].rec * 24;
		const uint32_t off_u = repatch_rd32(r);
		const uint32_t off_b = repatch_rd32(r + 4);
		const uint32_t off_f = repatch_rd32(r + 8);
		const uint32_t n_u = repatch_rd32(r + 12);
		const uint32_t n_b = repatch_rd32(r + 16);
		const uint32_t n_f = repatch_rd32(r + 20);
		if (n_u != 5 || n_f != 7 || n_b > 16) return 0;
		if ((uint64_t)off_u + (uint64_t)n_u * 92 > len ||
		    (uint64_t)off_b + (uint64_t)n_b * 4 > len ||
		    (uint64_t)off_f + (uint64_t)n_f * 8 > len)
			return 0;
		const uint8_t *unit0 = d + off_u;
		const int stage = (int16_t)(unit0[16] | unit0[17] << 8);
		const int player = (int16_t)(unit0[32] | unit0[33] << 8);
		if (stage != want[i].stage || player != want[i].player)
			return 0;
	}
	return 1;
}
/* vc211 overlay mod karakter DLC: registrasi core patch sudah
 * atomik di atas; file mod pengguna ON atas path karakter/gate
 * yang sama menang atas SLOT PATCH file itu (kandidat chunk/
 * index patch, pola kandidat anim397/Break Off DLC), bukan
 * membatalkan karakter. Visual (Model/effect/Ui) wajib CAT
 * parse; core non-visual (motion/attack/ai/param/acb) wajib
 * header/ukuran persis pola validasi patch; anim mod 452
 * dikonversi 397 seperti patch (raw 452 tidak pernah
 * diserve), anim 397 utuh boleh. File tidak aman/turunan
 * dummy universal = kandidat dilewati, byte patch core yang
 * diserve, roster tetap siap. Mod OFF/state_patch/005/
 * 00-update tidak ikut; toggle live memicu rescan+rebuild,
 * serve memeriksa .off per baca seperti kandidat lain. */
static void repatch_dlc_mod_overlay_candidates(
		const char *fs_root, const RepatchSet *mods,
		RepatchWalk *w) {
	int added = 0, skipped = 0;
	for (int i = 0; i < repatch_dlc_n; i++) {
		RepatchDlcEntry *de = &repatch_dlc_entries[i];
		if (!de->keep || !repatch_dlc_char_overlay_path(de->name))
			continue;
		for (int q = 0; q < mods->n; q++) {
			if (!mods->on[q] ||
			    !strcmp(mods->name[q], "00-update") ||
			    !strcmp(mods->name[q], "005-freebattle") ||
			    repatch_mod_is_state_patch(fs_root,
						       mods->name[q]))
				continue;
			/* nama patch menang atas nama alias slot
			 * base bila mod yang sama menyediakan dua */
			char path[1200] = "";
			struct stat st;
			const char *want_names[2] = {
				de->name, de->replace_name };
			for (int a = 0; a < 2 && !path[0]; a++) {
				if (!want_names[a]) continue;
				char up[1200];
				if (snprintf(up, sizeof up,
					     "%s/repatch/%s/%s", fs_root,
					     mods->name[q],
					     want_names[a]) <
				        (int)sizeof up &&
				    !stat(up, &st) &&
				    S_ISREG(st.st_mode) && st.st_size > 0)
					snprintf(path, sizeof path, "%s", up);
			}
			if (!path[0]) continue;
			int dup = 0;
			for (int k = 0; k < w->n_cand; k++)
				if (w->cand[k].mod == q &&
				    w->cand[k].chunk == de->chunk &&
				    w->cand[k].index == de->index)
					dup = 1;
			if (dup) continue;
			if (repatch_dlc_dummy_user_file(
				    path, (uint64_t)st.st_size,
				    de->name)) {
				skipped++;
				fprintf(stderr, "repatch dlc-mod-overlay: %s dari mod \"%s\" turunan dummy ninjacos08_00 dilewati, byte patch core diserve (registrasi/roster tetap)\n",
				        de->name, mods->name[q]);
				continue;
			}
			if ((uint64_t)st.st_size > (32ull << 20)) {
				skipped++;
				fprintf(stderr, "repatch dlc-mod-overlay: %s dari mod \"%s\" %lld bytes di luar cap, byte patch core diserve (registrasi/roster tetap)\n",
				        de->name, mods->name[q],
				        (long long)st.st_size);
				continue;
			}
			size_t len = 0;
			uint8_t *d = repatch_read_file(
				path, 32u << 20, &len);
			if (!d || len != (size_t)st.st_size) {
				free(d); skipped++;
				fprintf(stderr, "repatch dlc-mod-overlay: %s dari mod \"%s\" tidak terbaca utuh, byte patch core diserve (registrasi/roster tetap)\n",
				        de->name, mods->name[q]);
				continue;
			}
			const size_t nl = strlen(de->name);
			char cand_path[1200];
			snprintf(cand_path, sizeof cand_path, "%s", path);
			uint64_t cand_size = (uint64_t)len;
			const char *why = 0;
			if (nl > 9 &&
			    !strcasecmp(de->name + nl - 9, "_anim.bin")) {
				size_t olen = 0;
				uint8_t *conv =
					repatch_dlc_ayame_anim397(d, len,
								  &olen);
				if (conv) {
					char leaf[96];
					snprintf(leaf, sizeof leaf,
						 ".dlc-mod-overlay-%s-m%d-anim397.bin",
						 de->name + 14, q);
					/* leaf: plNN_anim.bin -> aman */
					for (char *c = leaf; *c; c++)
						if (*c == '/') *c = '-';
					if (repatch_dlc_write_cache(
						    fs_root, leaf, conv,
						    olen, cand_path,
						    sizeof cand_path))
						cand_size = olen;
					else
						why = "cache anim397 mod gagal";
					free(conv);
				} else if (!(len >= 20 &&
					     repatch_rd32(d) == 104 &&
					     repatch_rd32(d + 4) == 397))
					why = "anim bukan 452-terkonversi/397 utuh";
			} else if (nl > 4 &&
				   !strcasecmp(de->name + nl - 4, ".cat")) {
				RtCatNode *root = rt_cat_parse(d, len);
				if (!root) why = "CAT tidak parse";
				else {
					rt_cat_free(root);
					/* Ui NK salinan karakter lain
					 * (face32 di slot 33/34): lookup
					 * internal game gagal, portrait
					 * hilang. Patch core menang. */
					if (!repatch_dlc_nk_ui_internal_ok(
						    de->name, d, len))
						why = "internal Ui NK tidak cocok (salinan karakter lain)";
				}
			} else if (nl > 11 &&
				   !strcasecmp(de->name + nl - 11,
					       "_attack.bin")) {
				if (len < 4 || repatch_rd32(d) != 103)
					why = "attack header bukan 103";
			} else if (nl > 7 &&
				   !strcasecmp(de->name + nl - 7,
					       "_ai.bin")) {
				if (len < 4 || repatch_rd32(d) != 101)
					why = "ai header bukan 101";
			} else if (nl > 11 &&
				   !strcasecmp(de->name + nl - 11,
					       "_param1.bin")) {
				if (len != 1728)
					why = "param ukuran bukan 1728";
			} else if (nl > 4 &&
				   !strcasecmp(de->name + nl - 4, ".acb")) {
				if (len < 4 || memcmp(d, "@UTF", 4))
					why = "acb header bukan @UTF";
			} else why = "tipe file tidak dikenal";
			free(d);
			if (why) {
				skipped++;
				fprintf(stderr, "repatch dlc-mod-overlay: %s dari mod \"%s\" tidak aman (%s), byte patch core diserve (registrasi/roster tetap)\n",
				        de->name, mods->name[q], why);
				continue;
			}
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand
					? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(
					w->cand, (size_t)cap * sizeof *c);
				if (!c) { skipped++; continue; }
				w->cand = c; w->cap_cand = cap;
			}
			RepatchChunkCand *c = &w->cand[w->n_cand];
			c->mod = q; c->chunk = de->chunk;
			c->index = de->index; c->file_size = cand_size;
			c->src_off = 0; c->dynamic = 0;
			c->patch_entry = 1; c->acc_fill = 0;
			c->delta_synth = c->shirt_eligible =
				c->break_eligible = 0;
			c->path = strdup(cand_path);
			c->internal = strdup(de->name);
			if (!c->path || !c->internal) {
				free(c->path); free(c->internal);
				skipped++; continue;
			}
			w->n_cand++; added++;
			fprintf(stderr, "repatch dlc-mod-overlay: %s dari mod \"%s\" menang atas slot patch Chunk%02d idx%d (%s, %llu bytes; registrasi core+roster tetap)\n",
			        de->name, mods->name[q], de->chunk,
			        de->index,
			        !strncasecmp(de->name, "Model/", 6) ||
			        !strncasecmp(de->name, "effect/", 7) ||
			        !strncasecmp(de->name, "Ui/", 3)
					? "visual/UI" : "core aman",
			        (unsigned long long)cand_size);
		}
	}
	if (added || skipped)
		fprintf(stderr, "repatch dlc-mod-overlay: %d file mod karakter DLC menang atas slot patch, %d dilewati dummy/tidak aman (byte patch core; roster ikut registrasi patch)\n",
		        added, skipped);
}
static void repatch_dlc_stagea_finalize(const char *fs_root,
                                        repatch_fold_fn fold,
                                        const RepatchSet *mods,
                                        const RepatchNameEntry *names,
                                        int n_names, RepatchWalk *w) {
	repatch_dlc_ayame_reset_ready();   /* publikasi ulang hanya bila sukses */
	repatch_dlc_ce0002_reset_ids();
	__atomic_store_n(&repatch_dlc_merged_ok_shared, 0,
	                 __ATOMIC_RELEASE);
	if (!repatch_dlc_built_on) {
		if (repatch_dlc_toggle_raw(fs_root) &&
		    !repatch_update_data_installed(fs_root))
			fprintf(stderr, "repatch dlc-stagea: toggle ON tetapi update/patch TIDAK terpasang (00-update absen/kosong/tanpa filename+chunk patch): present Chunk06-21 tidak disetel, guest tidak membaca chunk patch saat boot/Free Battle, patch-only tidak diregistrasi, persis base-only\n");
		else
			fprintf(stderr, "repatch dlc-stagea: OFF (default; toggle dlc_patch_costume / RECOMP_DLC_PATCH_COSTUME=1, kill switch repatch/dlc-patch-costume.off): patch-only tidak diregistrasi, persis v188\n");
		return;
	}
	int kept_cat[REPATCH_DLC_NCAT] = {0}, skip_cat = 0, skip_pair = 0, logged = 0;
	uint8_t *ayame_anim = 0; size_t ayame_anim_len = 0;
	RepatchDlcEntry *ayame_anim_de = 0; int ayame_cand_ok = 0;
	uint8_t *ryofu_anim = 0; size_t ryofu_anim_len = 0;
	RepatchDlcEntry *ryofu_anim_de = 0; int ryofu_cand_ok = 0;
	/* Karakter baru: buffer anim397 TERPISAH per karakter
	 * (slot repatch_dlc_new_chars); tidak pernah menimpa buffer
	 * Ayame/Ryofu di atas. */
	uint8_t *new_anim[REPATCH_DLC_NEW_CHAR_N] = {0};
	size_t new_anim_len[REPATCH_DLC_NEW_CHAR_N] = {0};
	RepatchDlcEntry *new_anim_de[REPATCH_DLC_NEW_CHAR_N] = {0};
	int new_cand_ok[REPATCH_DLC_NEW_CHAR_N] = {0};
	uint8_t *rin_acb = 0; size_t rin_acb_len = 0;
	RepatchDlcEntry *rin_acb_de = 0;
	uint8_t *naraku_acb = 0; size_t naraku_acb_len = 0;
	RepatchDlcEntry *naraku_acb_de = 0;
	for (int i = 0; i < repatch_dlc_n; i++) {
		RepatchDlcEntry *de = &repatch_dlc_entries[i];
		/* pasangan H/L: FreeCos/Swim/Bura/hr + Ayame 10 CAT
		 * model/kostum (Model/...); canbadge/CE0002/effect/
		 * motion Ayame tanpa pasangan. */
		if (de->cat != REPATCH_DLC_CANBADGE &&
		    de->cat != REPATCH_DLC_CE0002 &&
		    !(repatch_dlc_char_cat(de->cat) &&
		      strncasecmp(de->name, "Model/", 6))) {
			/* pasangan H/L: nama sama, sufiks _H.cat <-> _L.cat */
			const size_t l = strlen(de->name);
			char mate[512];
			if (l >= sizeof mate || l < 6 ||
			    (de->name[l - 5] != 'H' && de->name[l - 5] != 'L') ||
			    de->name[l - 6] != '_') {
				de->keep = 0; skip_pair++;
				if (logged++ < 16)
					fprintf(stderr, "repatch dlc-stagea: skip %s (bukan pola _H/_L.cat)\n", de->name);
				continue;
			}
			memcpy(mate, de->name, l + 1);
			mate[l - 5] = de->name[l - 5] == 'H' ? 'L' : 'H';
			int found = 0;
			for (int q = 0; q < repatch_dlc_n; q++)
				if (!strcasecmp(repatch_dlc_entries[q].name, mate)) { found = 1; break; }
			if (!found) {
				de->keep = 0; skip_pair++;
				if (logged++ < 16)
					fprintf(stderr, "repatch dlc-stagea: skip %s (pasangan %s absen)\n",
					        de->name, mate);
				continue;
			}
		}
		if (!de->size || de->size > (32ull << 20)) {
			de->keep = 0; skip_cat++;
			if (logged++ < 16)
				fprintf(stderr, "repatch dlc-stagea: skip %s (ukuran %llu di luar cap CAT)\n",
				        de->name, (unsigned long long)de->size);
			continue;
		}
		char p[1200];
		snprintf(p, sizeof p, "%s/repatch/00-update/tpk/Chunk%02d.tpk",
		         fs_root, de->chunk);
		uint8_t *data = 0;
		RtCatNode *root = 0;
		const int have_data =
			rt_read_range(p, de->src_off, (size_t)de->size, &data);
		const int is_special_bin =
			!strcasecmp(de->name, "Binary/Mission/special.bin");
		const int is_ayame_noncat = repatch_dlc_char_cat(de->cat) &&
			strcasecmp(de->name + strlen(de->name) - 4, ".cat");
		if (have_data && !is_special_bin && !is_ayame_noncat)
			root = rt_cat_parse(data, (size_t)de->size);
		int valid = have_data &&
			(is_special_bin || is_ayame_noncat || root != 0);
		if (valid && de->cat == REPATCH_DLC_CE0002) {
			valid = repatch_dlc_ce0002_fingerprint(de);
			if (valid && is_special_bin)
				valid = repatch_dlc_ce0002_descriptor_ok(
					data, (size_t)de->size);
			if (valid &&
			    !strcasecmp(de->name,
			                "Binary/Adv/AdvSpt_DLC01.cat"))
				/* label script2=sp00/script3=sp01 data
				 * audit; fingerprint ukuran+index yang
				 * mengunci versi datanya */
				valid = repatch_mem_contains(
						data, (size_t)de->size,
						"sp00_dm_00100") &&
					repatch_mem_contains(
						data, (size_t)de->size,
						"sp01_dm_00100");
		}
		if (valid && is_ayame_noncat) {
			const size_t nl = strlen(de->name);
			if (nl > 9 && !strcasecmp(de->name + nl - 9, "_anim.bin")) {
				const int nslot =
					repatch_dlc_new_char_slot(de->cat);
				uint8_t **dst = de->cat == REPATCH_DLC_RYOFU ?
					&ryofu_anim : nslot >= 0 ?
					&new_anim[nslot] : &ayame_anim;
				size_t *dlen = de->cat == REPATCH_DLC_RYOFU ?
					&ryofu_anim_len : nslot >= 0 ?
					&new_anim_len[nslot] : &ayame_anim_len;
				free(*dst);
				*dst = repatch_dlc_ayame_anim397(
					data, (size_t)de->size, dlen);
				valid = *dst != 0;
				if (valid && de->cat == REPATCH_DLC_RYOFU)
					ryofu_anim_de = de;
				else if (valid && nslot >= 0)
					new_anim_de[nslot] = de;
				else if (valid) ayame_anim_de = de;
			} else if (nl > 11 &&
			           !strcasecmp(de->name + nl - 11, "_attack.bin"))
				valid = de->size >= 4 &&
					repatch_rd32(data) == 103;
			else if (nl > 7 &&
			         !strcasecmp(de->name + nl - 7, "_ai.bin"))
				valid = de->size >= 4 &&
					repatch_rd32(data) == 101;
			else if (nl > 11 &&
			         !strcasecmp(de->name + nl - 11, "_param1.bin"))
				valid = de->size == 1728;
			else if (nl > 4 && !strcasecmp(de->name + nl - 4, ".acb")) {
				valid = de->size >= 4 &&
					!memcmp(data, "@UTF", 4);
				if (valid && de->cat == REPATCH_DLC_RIN &&
				    !strcasecmp(de->name, "sound/pl26.acb")) {
					free(rin_acb); rin_acb = 0;
					rin_acb_len = 0; rin_acb_de = 0;
					uint8_t *copy = malloc((size_t)de->size);
					if (copy) {
						memcpy(copy, data, (size_t)de->size);
						if (repatch_dlc_rin_acb_finite_kurukuru(
							    copy, (size_t)de->size)) {
							rin_acb = copy;
							rin_acb_len = (size_t)de->size;
							rin_acb_de = de;
						} else {
							free(copy);
							if (de->size == 1225984)
								fprintf(stderr, "repatch dlc-rin: fingerprint ACB pl26 tidak cocok, act26_kurukuru finite TIDAK diterapkan, ACB patch original diserve (loop heavy mungkin tetap)\n");
						}
					}
				}
				if (valid && de->cat == REPATCH_DLC_NARAKU &&
				    !strcasecmp(de->name, "sound/pl33.acb")) {
					free(naraku_acb); naraku_acb = 0;
					naraku_acb_len = 0; naraku_acb_de = 0;
					uint8_t *copy = malloc((size_t)de->size);
					if (copy) {
						memcpy(copy, data, (size_t)de->size);
						if (repatch_dlc_naraku_acb_finite_ironball(
							    copy, (size_t)de->size)) {
							naraku_acb = copy;
							naraku_acb_len = (size_t)de->size;
							naraku_acb_de = de;
						} else {
							free(copy);
							if (de->size == 1439616)
								fprintf(stderr, "repatch dlc-naraku: fingerprint ACB pl33 tidak cocok, act33_ironball_kaiten finite TIDAK diterapkan, ACB patch original diserve (loop ironball mungkin tetap)\n");
						}
					}
				}
			}
			else valid = 0;
		}
		if (valid && repatch_dlc_char_cat(de->cat)) {
			const char *internal =
				repatch_dlc_char_override_internal(de->name);
			if (internal)
				/* kostum: replace+internal+BRK3+BRKS-H;
				 * Ui pl33/pl34: replace+internal saja
				 * (placeholder pl32 tidak lolos diam) */
				valid = de->replace &&
				        repatch_mem_contains(
					        data, (size_t)de->size,
					        internal) &&
				        (strncasecmp(de->name,
				                     "Model/Costume/", 14) ||
				         (repatch_mem_contains(
					          data, (size_t)de->size,
					          "BRK3") &&
				          (strstr(de->name, "_L.cat") ||
				           repatch_mem_contains(
					           data, (size_t)de->size,
					           "BRKS"))));
		}
		if (valid && de->cat == REPATCH_DLC_FREECOS) {
			const char *gate_internal =
				repatch_dlc_freecos_gate_internal(de->name);
			if (gate_internal)
				/* gate Naraku/Kagura: descriptor master
				 * FreeCos90-93 wajib replace+internal+
				 * BRK3+BRKS-H, bukan sekadar CAT parse */
				valid = de->replace &&
				        repatch_mem_contains(
					        data, (size_t)de->size,
					        gate_internal) &&
				        repatch_mem_contains(
					        data, (size_t)de->size, "BRK3") &&
				        (strstr(de->name, "_L.cat") ||
				         repatch_mem_contains(
					         data, (size_t)de->size, "BRKS"));
		}
		free(data);
		if (!valid) {
			de->keep = 0; skip_cat++;
			if (logged++ < 16)
				fprintf(stderr, "repatch dlc-stagea: skip %s (CAT/descriptor/fingerprint/header tidak valid)\n",
				        de->name);
			if (root) rt_cat_free(root);
			continue;
		}
		if (root) rt_cat_free(root);
	}
	/* pasangan yang satu sisi CAT-nya gagal: sisi lain ikut skip */
	for (int i = 0; i < repatch_dlc_n; i++) {
		RepatchDlcEntry *de = &repatch_dlc_entries[i];
		if (!de->keep || de->cat == REPATCH_DLC_CANBADGE ||
		    de->cat == REPATCH_DLC_CE0002 ||
		    (repatch_dlc_char_cat(de->cat) &&
		     strncasecmp(de->name, "Model/", 6))) continue;
		const size_t l = strlen(de->name);
		char mate[512];
		memcpy(mate, de->name, l + 1);
		mate[l - 5] = de->name[l - 5] == 'H' ? 'L' : 'H';
		for (int q = 0; q < repatch_dlc_n; q++)
			if (!strcasecmp(repatch_dlc_entries[q].name, mate) &&
			    !repatch_dlc_entries[q].keep) {
				de->keep = 0; skip_pair++;
				if (logged++ < 16)
					fprintf(stderr, "repatch dlc-stagea: skip %s (pasangan %s tidak valid)\n",
					        de->name, mate);
				break;
			}
	}
	/* Ayame/Ryofu atomik core patch + CE0002 all-or-none 4/4:
	 * satu file patch saja absen/gagal = grup itu batal semua
	 * (vc211 file mod pengguna bukan pembatal: overlay di
	 * atas slot patch), tahap A kostum jalan terus. */
	{
		int ayame_kept = 0, ryofu_kept = 0, ce_kept = 0;
		for (int i = 0; i < repatch_dlc_n; i++) {
			if (!repatch_dlc_entries[i].keep) continue;
			if (repatch_dlc_entries[i].cat == REPATCH_DLC_AYAME)
				ayame_kept++;
			if (repatch_dlc_entries[i].cat == REPATCH_DLC_RYOFU)
				ryofu_kept++;
			if (repatch_dlc_entries[i].cat == REPATCH_DLC_CE0002)
				ce_kept++;
		}
		if (ayame_kept != REPATCH_DLC_AYAME_N) {
			if (ayame_kept)
				fprintf(stderr, "repatch dlc-ayame: hanya %d/20 file valid; registrasi Ayame dibatalkan semua, roster tanpa pl28\n",
				        ayame_kept);
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat ==
				    REPATCH_DLC_AYAME)
					repatch_dlc_entries[i].keep = 0;
			free(ayame_anim); ayame_anim = 0;
			ayame_anim_len = 0; ayame_anim_de = 0;
		}
		if (ryofu_kept != REPATCH_DLC_RYOFU_N) {
			if (ryofu_kept)
				fprintf(stderr, "repatch dlc-ryofu: hanya %d/18 file valid; registrasi Ryofu dibatalkan semua, roster tanpa pl31\n",
				        ryofu_kept);
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat ==
				    REPATCH_DLC_RYOFU)
					repatch_dlc_entries[i].keep = 0;
			free(ryofu_anim); ryofu_anim = 0;
			ryofu_anim_len = 0; ryofu_anim_de = 0;
		} else {
			/* Param wajib replace slot base (alias param2
			 * atau nama sama); append param1 ke id baru
			 * tidak pernah dirujuk guest (vc206 Chunk16)
			 * = batal atomik, jangan spawn tanpa stat. */
			int param_replace = 0;
			for (int i = 0; i < repatch_dlc_n; i++) {
				RepatchDlcEntry *de =
					&repatch_dlc_entries[i];
				if (de->keep &&
				    de->cat == REPATCH_DLC_RYOFU &&
				    !strcasecmp(de->name,
				                "Binary/Param/Player/pl31_param1.bin"))
					param_replace = de->replace;
			}
			if (!param_replace) {
				fprintf(stderr, "repatch dlc-ryofu: slot base %s absen/bukan placeholder Chunk absen; param1 append tidak dirujuk guest, registrasi Ryofu dibatalkan semua, roster tanpa pl31\n",
				        REPATCH_DLC_RYOFU_PARAM_BASE);
				for (int i = 0; i < repatch_dlc_n; i++)
					if (repatch_dlc_entries[i].cat ==
					    REPATCH_DLC_RYOFU)
						repatch_dlc_entries[i].keep = 0;
				free(ryofu_anim); ryofu_anim = 0;
				ryofu_anim_len = 0; ryofu_anim_de = 0;
			}
		}
		/* Karakter baru atomik per karakter (Sonsaku/Ayane/
		 * Kan'u 18/18, Rin/Daidoji 20/20, Naraku 18/18 +
		 * gate6, Kagura 16/16 + gate8): satu file patch
		 * absen/gagal = karakter itu saja batal (vc211 mod
		 * pengguna overlay, bukan pembatal). Semua
		 * entri wajib replace nilai slot base (data asli
		 * nol append; param/face alias append tidak
		 * dirujuk guest, kostum append/overlay = dummy
		 * base tetap tampil) -- append apa pun = batal
		 * atomik. Gate hr/FreeCos patch yang gagal juga
		 * membatalkan ready karakter itu (entri gate tahap
		 * A sendiri tetap terdaftar seperti sebelumnya,
		 * kategori tidak dipindah). */
		for (int ns = 0; ns < REPATCH_DLC_NEW_CHAR_N; ns++) {
			const int cat = repatch_dlc_new_chars[ns].cat;
			int kept_n = 0, append_n = 0, gate_ok = 0;
			for (int i = 0; i < repatch_dlc_n; i++) {
				if (!repatch_dlc_entries[i].keep ||
				    repatch_dlc_entries[i].cat != cat)
					continue;
				kept_n++;
				if (!repatch_dlc_entries[i].replace)
					append_n++;
			}
			for (int g = 0; g < repatch_dlc_new_chars[ns].gate_n;
			     g++)
				for (int i = 0; i < repatch_dlc_n; i++)
					if (repatch_dlc_entries[i].keep &&
					    repatch_dlc_entries[i].replace &&
					    !strcasecmp(
						    repatch_dlc_entries[i].name,
						    repatch_dlc_new_chars[ns].gate[g]))
						gate_ok++;
			if (kept_n == repatch_dlc_new_chars[ns].n &&
			    !append_n &&
			    gate_ok == repatch_dlc_new_chars[ns].gate_n)
				continue;
			if (kept_n || gate_ok)
				fprintf(stderr, "repatch dlc-%s: hanya %d/%d file valid%s gate %d/%d; registrasi %s dibatalkan semua, roster tanpa pl%02d\n",
				        repatch_dlc_new_chars[ns].slug,
				        kept_n, repatch_dlc_new_chars[ns].n,
				        append_n ? " (append bukan replace slot base)" : "",
				        gate_ok,
				        repatch_dlc_new_chars[ns].gate_n,
				        repatch_dlc_new_chars[ns].name,
				        repatch_dlc_new_chars[ns].pl);
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat == cat)
					repatch_dlc_entries[i].keep = 0;
			free(new_anim[ns]); new_anim[ns] = 0;
			new_anim_len[ns] = 0; new_anim_de[ns] = 0;
		}
		if (ce_kept != 4) {
			if (ce_kept)
				fprintf(stderr, "repatch dlc-ce0002: hanya %d/4 file valid; registrasi CE0002 dibatalkan, flag/placement tidak diaktifkan\n",
				        ce_kept);
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat ==
				    REPATCH_DLC_CE0002)
					repatch_dlc_entries[i].keep = 0;
		}
	}
	/* Ayame 20/20: tulis anim397 ke cache + kandidat overlay
	 * sintetik atas slot patch anim (chunk/index patch; slot
	 * grup naik ke ukuran original 452 anti-truncate, ekor
	 * dipad nol; guest membaca descriptor patch tapi byte
	 * hasil konversi). Kandidat/cache gagal = batal SEMUA
	 * Ayame, jangan pernah serve 452. Flag siap hanya
	 * sesudah filename gabungan sukses di bawah. */
	if (ayame_anim && ayame_anim_de && ayame_anim_de->keep) {
		int update_mod = -1;
		for (int i = 0; i < mods->n; i++)
			if (!strcmp(mods->name[i], "00-update"))
				update_mod = i;
		char cache_path[1200];
		if (update_mod >= 0 &&
		    repatch_dlc_write_cache(
			    fs_root, ".dlc-ayame-pl28-anim397.bin",
			    ayame_anim, ayame_anim_len,
			    cache_path, sizeof cache_path)) {
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(
					w->cand, (size_t)cap * sizeof *c);
				if (c) { w->cand = c; w->cap_cand = cap; }
			}
			if (w->n_cand < w->cap_cand) {
				RepatchChunkCand *c = &w->cand[w->n_cand];
				c->mod = update_mod;
				c->chunk = ayame_anim_de->chunk;
				c->index = ayame_anim_de->index;
				c->file_size = ayame_anim_len;
				c->src_off = 0; c->dynamic = 0;
				c->patch_entry = 1; c->acc_fill = 0;
				c->delta_synth = c->shirt_eligible =
					c->break_eligible = 0;
				c->path = strdup(cache_path);
				c->internal = strdup(ayame_anim_de->name);
				if (c->path && c->internal) {
					w->n_cand++; ayame_cand_ok = 1;
				} else {
					free(c->path); free(c->internal);
				}
			}
		}
		if (!ayame_cand_ok) {
			fprintf(stderr, "repatch dlc-ayame: cache/kandidat anim397 gagal dibuat; registrasi Ayame dibatalkan semua (anim 452 tidak pernah diserve)\n");
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat ==
				    REPATCH_DLC_AYAME)
					repatch_dlc_entries[i].keep = 0;
		}
		free(ayame_anim); ayame_anim = 0; ayame_anim_len = 0;
	}
	/* Ryofu 18/18: tulis anim397 ke cache + kandidat overlay
	 * sintetik atas slot patch anim (chunk/index patch; slot
	 * grup naik ke ukuran original 452 anti-truncate, ekor
	 * dipad nol; guest membaca descriptor patch tapi byte
	 * hasil konversi). Kandidat/cache gagal = batal SEMUA
	 * Ryofu, jangan pernah serve 452. Flag siap hanya
	 * sesudah filename gabungan sukses di bawah. */
	if (ryofu_anim && ryofu_anim_de && ryofu_anim_de->keep) {
		int update_mod = -1;
		for (int i = 0; i < mods->n; i++)
			if (!strcmp(mods->name[i], "00-update"))
				update_mod = i;
		char cache_path[1200];
		if (update_mod >= 0 &&
		    repatch_dlc_write_cache(
			    fs_root, ".dlc-ryofu-pl31-anim397.bin",
			    ryofu_anim, ryofu_anim_len,
			    cache_path, sizeof cache_path)) {
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(
					w->cand, (size_t)cap * sizeof *c);
				if (c) { w->cand = c; w->cap_cand = cap; }
			}
			if (w->n_cand < w->cap_cand) {
				RepatchChunkCand *c = &w->cand[w->n_cand];
				c->mod = update_mod;
				c->chunk = ryofu_anim_de->chunk;
				c->index = ryofu_anim_de->index;
				c->file_size = ryofu_anim_len;
				c->src_off = 0; c->dynamic = 0;
				c->patch_entry = 1; c->acc_fill = 0;
				c->delta_synth = c->shirt_eligible =
					c->break_eligible = 0;
				c->path = strdup(cache_path);
				c->internal = strdup(ryofu_anim_de->name);
				if (c->path && c->internal) {
					w->n_cand++; ryofu_cand_ok = 1;
				} else {
					free(c->path); free(c->internal);
				}
			}
		}
		if (!ryofu_cand_ok) {
			fprintf(stderr, "repatch dlc-ryofu: cache/kandidat anim397 gagal dibuat; registrasi Ryofu dibatalkan semua (anim 452 tidak pernah diserve)\n");
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat ==
				    REPATCH_DLC_RYOFU)
					repatch_dlc_entries[i].keep = 0;
		}
		free(ryofu_anim); ryofu_anim = 0; ryofu_anim_len = 0;
	}
	/* Karakter baru: kandidat overlay anim397 per karakter,
	 * pola persis Ryofu di atas (cache sendiri, slot patch
	 * anim sendiri); gagal = batal karakter itu saja, anim
	 * 452 tidak pernah diserve. */
	for (int ns = 0; ns < REPATCH_DLC_NEW_CHAR_N; ns++) {
		if (!new_anim[ns] || !new_anim_de[ns] ||
		    !new_anim_de[ns]->keep)
			continue;
		int update_mod = -1;
		for (int i = 0; i < mods->n; i++)
			if (!strcmp(mods->name[i], "00-update"))
				update_mod = i;
		char cache_path[1200];
		if (update_mod >= 0 &&
		    repatch_dlc_write_cache(
			    fs_root, repatch_dlc_new_chars[ns].cache,
			    new_anim[ns], new_anim_len[ns],
			    cache_path, sizeof cache_path)) {
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(
					w->cand, (size_t)cap * sizeof *c);
				if (c) { w->cand = c; w->cap_cand = cap; }
			}
			if (w->n_cand < w->cap_cand) {
				RepatchChunkCand *c = &w->cand[w->n_cand];
				c->mod = update_mod;
				c->chunk = new_anim_de[ns]->chunk;
				c->index = new_anim_de[ns]->index;
				c->file_size = new_anim_len[ns];
				c->src_off = 0; c->dynamic = 0;
				c->patch_entry = 1; c->acc_fill = 0;
				c->delta_synth = c->shirt_eligible =
					c->break_eligible = 0;
				c->path = strdup(cache_path);
				c->internal = strdup(new_anim_de[ns]->name);
				if (c->path && c->internal) {
					w->n_cand++; new_cand_ok[ns] = 1;
				} else {
					free(c->path); free(c->internal);
				}
			}
		}
		if (!new_cand_ok[ns]) {
			fprintf(stderr, "repatch dlc-%s: cache/kandidat anim397 gagal dibuat; registrasi %s dibatalkan semua (anim 452 tidak pernah diserve)\n",
			        repatch_dlc_new_chars[ns].slug,
			        repatch_dlc_new_chars[ns].name);
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].cat ==
				    repatch_dlc_new_chars[ns].cat)
					repatch_dlc_entries[i].keep = 0;
		}
		free(new_anim[ns]); new_anim[ns] = 0;
		new_anim_len[ns] = 0;
	}
	/* Rin: kandidat overlay ACB finite-kurukuru atas slot
	 * patch sound/pl26.acb (ukuran sama, pola anim397).
	 * Gagal cache/kandidat = ACB patch original yang diserve
	 * (karakter tidak dibatalkan), dilog supaya log HP
	 * berikutnya membuktikan jalur mana yang jalan. */
	if (rin_acb && rin_acb_de && rin_acb_de->keep) {
		int update_mod = -1, cand_ok = 0;
		for (int i = 0; i < mods->n; i++)
			if (!strcmp(mods->name[i], "00-update"))
				update_mod = i;
		char cache_path[1200];
		if (update_mod >= 0 &&
		    repatch_dlc_write_cache(
			    fs_root, ".dlc-rin-pl26-acb-finite.acb",
			    rin_acb, rin_acb_len,
			    cache_path, sizeof cache_path)) {
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(
					w->cand, (size_t)cap * sizeof *c);
				if (c) { w->cand = c; w->cap_cand = cap; }
			}
			if (w->n_cand < w->cap_cand) {
				RepatchChunkCand *c = &w->cand[w->n_cand];
				c->mod = update_mod;
				c->chunk = rin_acb_de->chunk;
				c->index = rin_acb_de->index;
				c->file_size = rin_acb_len;
				c->src_off = 0; c->dynamic = 0;
				c->patch_entry = 1; c->acc_fill = 0;
				c->delta_synth = c->shirt_eligible =
					c->break_eligible = 0;
				c->path = strdup(cache_path);
				c->internal = strdup(rin_acb_de->name);
				if (c->path && c->internal) {
					w->n_cand++; cand_ok = 1;
				} else {
					free(c->path); free(c->internal);
				}
			}
		}
		fprintf(stderr, "repatch dlc-rin: act26_kurukuru loop finite %s (CueId209 Length -1->2207ms, LoopFlag 2->1, kandidat overlay cache .dlc-rin-pl26-acb-finite.acb slot Chunk%02d idx %d; stop event anim tidak lagi satu-satunya penentu berhenti)\n",
		        cand_ok ? "TERDAFTAR" :
		        "GAGAL kandidat, ACB original diserve",
		        rin_acb_de->chunk, rin_acb_de->index);
	}
	free(rin_acb); rin_acb = 0; rin_acb_len = 0;
	/* Naraku: kandidat overlay ACB finite-ironball atas slot
	 * patch sound/pl33.acb (ukuran sama, pola Rin di atas,
	 * sebelum kandidat overlay mod pengguna sehingga mod
	 * pl33.acb tetap menang). Gagal cache/kandidat = ACB patch
	 * original yang diserve (karakter tidak dibatalkan),
	 * dilog supaya log HP berikutnya membuktikan jalur mana
	 * yang jalan. */
	if (naraku_acb && naraku_acb_de && naraku_acb_de->keep) {
		int update_mod = -1, cand_ok = 0;
		for (int i = 0; i < mods->n; i++)
			if (!strcmp(mods->name[i], "00-update"))
				update_mod = i;
		char cache_path[1200];
		if (update_mod >= 0 &&
		    repatch_dlc_write_cache(
			    fs_root, ".dlc-naraku-pl33-acb-finite.acb",
			    naraku_acb, naraku_acb_len,
			    cache_path, sizeof cache_path)) {
			if (w->n_cand == w->cap_cand) {
				const int cap = w->cap_cand ? w->cap_cand * 2 : 64;
				RepatchChunkCand *c = realloc(
					w->cand, (size_t)cap * sizeof *c);
				if (c) { w->cand = c; w->cap_cand = cap; }
			}
			if (w->n_cand < w->cap_cand) {
				RepatchChunkCand *c = &w->cand[w->n_cand];
				c->mod = update_mod;
				c->chunk = naraku_acb_de->chunk;
				c->index = naraku_acb_de->index;
				c->file_size = naraku_acb_len;
				c->src_off = 0; c->dynamic = 0;
				c->patch_entry = 1; c->acc_fill = 0;
				c->delta_synth = c->shirt_eligible =
					c->break_eligible = 0;
				c->path = strdup(cache_path);
				c->internal = strdup(naraku_acb_de->name);
				if (c->path && c->internal) {
					w->n_cand++; cand_ok = 1;
				} else {
					free(c->path); free(c->internal);
				}
			}
		}
		fprintf(stderr, "repatch dlc-naraku: act33_ironball_kaiten loop finite %s (CueId49 Length -1->650ms, LoopFlag 2->1, kandidat overlay cache .dlc-naraku-pl33-acb-finite.acb slot Chunk%02d idx %d; anim 1 start/0 stop tidak lagi menentukan berhenti)\n",
		        cand_ok ? "TERDAFTAR" :
		        "GAGAL kandidat, ACB original diserve",
		        naraku_acb_de->chunk, naraku_acb_de->index);
	}
	free(naraku_acb); naraku_acb = 0; naraku_acb_len = 0;
	/* vc211: overlay mod karakter di atas registrasi core
	 * yang sudah atomik (keep final sesudah anim397). */
	repatch_dlc_mod_overlay_candidates(fs_root, mods, w);
	int kept = 0;
	for (int i = 0; i < repatch_dlc_n; i++)
		if (repatch_dlc_entries[i].keep) {
			kept++; kept_cat[repatch_dlc_entries[i].cat]++;
		}
	fprintf(stderr, "repatch dlc-stagea: valid FreeCos=%d Swim/Bura=%d canbadge=%d hr85-94=%d ayame=%d ryofu=%d sonsaku=%d ayane=%d rin=%d daidoji=%d kanu=%d naraku=%d kagura=%d ce0002=%d total=%d, skip CAT=%d pasangan=%d (sound/action/Ui/Binary/cosinfo/accoffset base selain allowlist karakter/CE0002; tag-team DITUNDA eksplisit; tampil dressing tidak dijanjikan)\n",
	        kept_cat[REPATCH_DLC_FREECOS], kept_cat[REPATCH_DLC_SWIMBURA],
	        kept_cat[REPATCH_DLC_CANBADGE], kept_cat[REPATCH_DLC_HR],
	        kept_cat[REPATCH_DLC_AYAME], kept_cat[REPATCH_DLC_RYOFU],
	        kept_cat[REPATCH_DLC_SONSAKU], kept_cat[REPATCH_DLC_AYANE],
	        kept_cat[REPATCH_DLC_RIN], kept_cat[REPATCH_DLC_DAIDOJI],
	        kept_cat[REPATCH_DLC_KANU], kept_cat[REPATCH_DLC_NARAKU],
	        kept_cat[REPATCH_DLC_KAGURA], kept_cat[REPATCH_DLC_CE0002],
	        kept, skip_cat, skip_pair);
	if (!kept) return;
	/* filename base efektif: mod pengguna yang menyediakan
	 * filename.bin menang; registrasi batal supaya tidak
	 * melawan indeks pengguna. */
	char bp[1200];
	snprintf(bp, sizeof bp, "%s/app0/Fnames/filename.bin", fs_root);
	char resolved[1200];
	snprintf(resolved, sizeof resolved, "%s", bp);
	repatch_apply(resolved, sizeof resolved, fs_root, fold);
	if (strcmp(resolved, bp)) {
		fprintf(stderr, "repatch dlc-stagea: filename.bin efektif dari mod pengguna (%s): registrasi dibatalkan, indeks pengguna utuh\n",
		        resolved);
		return;
	}
	size_t blen; uint8_t *base = repatch_read_file(bp, 16u << 20, &blen);
	if (!base) {
		fprintf(stderr, "repatch dlc-stagea: filename base tidak terbaca: registrasi dibatalkan\n");
		return;
	}
	const uint32_t bcount = blen >= 8 ? repatch_rd32(base + 4) : 0;
	if (blen < 8 || bcount > REPATCH_CHUNK_MAX_INDEX ||
	    8 + (uint64_t)bcount * 8 > blen) {
		fprintf(stderr, "repatch dlc-stagea: filename base malformed (count %u, %zu bytes): registrasi dibatalkan\n",
		        bcount, blen);
		free(base); return;
	}
	for (uint32_t i = 0; i < bcount; i++) {
		const uint32_t noff = repatch_rd32(base + 8 + (size_t)i * 8);
		if (noff >= blen || !memchr(base + noff, 0, blen - noff)) {
			fprintf(stderr, "repatch dlc-stagea: filename base entri %u rusak: registrasi dibatalkan\n", i);
			free(base); return;
		}
	}
	int appended = 0, replaced = 0;
	size_t names_len = 0;
	for (int i = 0; i < repatch_dlc_n; i++)
		if (repatch_dlc_entries[i].keep) {
			if (repatch_dlc_entries[i].replace) replaced++;
			else {
				appended++;
				names_len += strlen(repatch_dlc_entries[i].name) + 1;
			}
		}
	/* v197 remap chunk patch -> slot guest bebas 6-21
	 * (lewati 8 typo Chunk08tpk, lewati 16 placeholder slot
	 * ditahan); urutan deterministik chunk patch naik. Slot
	 * tidak cukup = registrasi batal, base persis. */
	int guest_of_patch[256];
	for (int ch = 0; ch < 256; ch++) guest_of_patch[ch] = -1;
	{
		int slot_guest = 6;
		for (int ch = 0; ch < 256; ch++) {
			int used = 0;
			for (int i = 0; i < repatch_dlc_n; i++)
				if (repatch_dlc_entries[i].keep &&
				    repatch_dlc_entries[i].chunk == ch)
					used = 1;
			if (!used) continue;
			while (slot_guest <= 21 &&
			       (slot_guest == 8 || slot_guest == 16))
				slot_guest++;
			if (slot_guest > 21) {
				fprintf(stderr, "repatch dlc-remap: slot guest 6-21 tidak cukup untuk chunk patch %d: registrasi dibatalkan, base persis\n", ch);
				free(base); return;
			}
			guest_of_patch[ch] = slot_guest++;
		}
	}
	const size_t strings_off = 8 + (size_t)(bcount + appended) * 8;
	const size_t base_strings = 8 + (size_t)bcount * 8;
	const size_t total = strings_off + (blen - base_strings) + names_len;
	uint8_t *out = calloc(1, total ? total : 1);
	if (!out) { free(base); return; }
	memcpy(out, base, 8);   /* header base (versi) dipertahankan */
	repatch_wr32(out + 4, bcount + (uint32_t)appended);
	for (uint32_t i = 0; i < bcount; i++) {
		repatch_wr32(out + 8 + (size_t)i * 8,
		             repatch_rd32(base + 8 + (size_t)i * 8) +
		             (uint32_t)appended * 8);
		uint32_t val = repatch_rd32(base + 12 + (size_t)i * 8);
		/* entri base Chunk16-absen (FreeCos70+/hr85-94):
		 * nilai diganti chunk/index/flag patch */
		const char *bname = (const char *)base +
			repatch_rd32(base + 8 + (size_t)i * 8);
		for (int q = 0; q < repatch_dlc_n; q++) {
			RepatchDlcEntry *de = &repatch_dlc_entries[q];
			if (de->keep && de->replace &&
			    !strcasecmp(de->replace_name
			                    ? de->replace_name : de->name,
			                bname)) {
				val = ((uint32_t)de->index << 16) |
				      ((uint32_t)guest_of_patch[de->chunk] << 8) |
				      de->flag;
				repatch_dlc_chunk_registered[de->chunk] = 1;
				break;
			}
		}
		repatch_wr32(out + 12 + (size_t)i * 8, val);
	}
	memcpy(out + strings_off, base + base_strings, blen - base_strings);
	size_t at = strings_off + (blen - base_strings);
	int slot = 0;
	int ce0002_guest_id[2] = {-1, -1};
	for (int i = 0; i < repatch_dlc_n; i++) {
		RepatchDlcEntry *de = &repatch_dlc_entries[i];
		if (!de->keep || de->replace) continue;
		const size_t l = strlen(de->name) + 1;
		repatch_wr32(out + 8 + (size_t)(bcount + slot) * 8, (uint32_t)at);
		repatch_wr32(out + 12 + (size_t)(bcount + slot) * 8,
		             ((uint32_t)de->index << 16) |
		             ((uint32_t)guest_of_patch[de->chunk] << 8) |
		             de->flag);
		memcpy(out + at, de->name, l);
		if (!strcasecmp(de->name, "Placement/special/sp002.cat"))
			ce0002_guest_id[0] = (int)bcount + slot;
		else if (!strcasecmp(de->name, "Placement/special/sp003.cat"))
			ce0002_guest_id[1] = (int)bcount + slot;
		at += l; slot++;
		repatch_dlc_chunk_registered[de->chunk] = 1;
	}
	free(base);
	char tmp[1240];
	snprintf(repatch_dlc_merged_path, sizeof repatch_dlc_merged_path,
	         "%s/repatch/.dlc-stagea-filename.bin", fs_root);
	snprintf(tmp, sizeof tmp, "%s.tmp", repatch_dlc_merged_path);
	FILE *f = fopen(tmp, "wb");
	const int wrote = f && fwrite(out, 1, total, f) == total;
	if (f) fclose(f);
	free(out);
	if (!wrote || rename(tmp, repatch_dlc_merged_path)) {
		fprintf(stderr, "repatch dlc-stagea: cache filename gabungan gagal ditulis (%s): registrasi dibatalkan, base persis v188\n",
		        tmp);
		unlink(tmp);
		repatch_dlc_ayame_reset_ready();
		repatch_dlc_ce0002_reset_ids();
		memset(repatch_dlc_chunk_registered, 0,
		       sizeof repatch_dlc_chunk_registered);
		for (int g = 0; g < 22; g++)
			__atomic_store_n(&repatch_dlc_guest_map_shared[g],
			                 0, __ATOMIC_RELEASE);
		return;
	}
	repatch_dlc_merged_ok = 1;
	__atomic_store_n(&repatch_dlc_merged_ok_shared, 1,
	                 __ATOMIC_RELEASE);
	for (int g = 0; g < 22; g++)
		__atomic_store_n(&repatch_dlc_guest_map_shared[g], 0,
		                 __ATOMIC_RELEASE);
	for (int ch = 0; ch < 256; ch++)
		if (guest_of_patch[ch] >= 0)
			__atomic_store_n(
				&repatch_dlc_guest_map_shared[guest_of_patch[ch]],
				ch + 1, __ATOMIC_RELEASE);
	/* publikasi karakter DLC/CE0002 hanya sesudah filename
	 * gabungan sukses: flag roster + id guest placement */
	if (kept_cat[REPATCH_DLC_AYAME] == REPATCH_DLC_AYAME_N &&
	    ayame_cand_ok) {
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-ayame: TERDAFTAR 20/20 pl28 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-ayame-pl28-anim397.bin), remap chunk [24->%d,26->%d,27->%d,28->%d], Ninja27_00 replace placeholder base (internal ninjacos28_00), roster Free Battle Ayame siap; voice pl28.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2; vstr base utuh, Tenshin belum dites)\n",
		        ayame_anim_de ? ayame_anim_de->chunk : -1,
		        ayame_anim_de ? ayame_anim_de->index : -1,
		        guest_of_patch[24], guest_of_patch[26],
		        guest_of_patch[27], guest_of_patch[28]);
	}
	if (kept_cat[REPATCH_DLC_RYOFU] == REPATCH_DLC_RYOFU_N &&
	    ryofu_cand_ok) {
		__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-ryofu: TERDAFTAR 18/18 pl31 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-ryofu-pl31-anim397.bin), remap chunk [24->%d,27->%d,29->%d,33->%d], Ninja30_00 replace placeholder base (internal ninjacos31_00), param1 replace slot base pl31_param2.bin (id filename sama, bukan append), roster Free Battle Ryofu siap; voice pl31.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2; pl31_vstr_system patch TIDAK diserve, cue system mungkin senyap; tanpa Tenshin)\n",
		        ryofu_anim_de ? ryofu_anim_de->chunk : -1,
		        ryofu_anim_de ? ryofu_anim_de->index : -1,
		        guest_of_patch[24], guest_of_patch[27],
		        guest_of_patch[29], guest_of_patch[33]);
	}
	/* Karakter baru: publikasi hanya sesudah filename
	 * gabungan sukses, pola Ayame/Ryofu (peta remap penuh di
	 * log dlc-stagea TERDAFTAR di bawah). Daidoji/Kan'u/
	 * Naraku/Kagura tidak menambah chunk patch baru. */
	if (kept_cat[REPATCH_DLC_SONSAKU] == REPATCH_DLC_SONSAKU_N &&
	    new_cand_ok[0]) {
		__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-sonsaku: TERDAFTAR 18/18 pl30 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-sonsaku-pl30-anim397.bin), remap chunk [27->%d,30->%d,33->%d], Ninja29_00 replace placeholder base (internal ninjacos30_00), param1 replace slot base nama sama Chunk30 (bukan append), roster Free Battle Sonsaku siap; voice pl30.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2, prediksi 49/929296; pl30_vstr_system patch TIDAK diserve, cue system mungkin senyap; tanpa Tenshin)\n",
		        new_anim_de[0] ? new_anim_de[0]->chunk : -1,
		        new_anim_de[0] ? new_anim_de[0]->index : -1,
		        guest_of_patch[27], guest_of_patch[30],
		        guest_of_patch[33]);
	}
	if (kept_cat[REPATCH_DLC_AYANE] == REPATCH_DLC_AYANE_N &&
	    new_cand_ok[1]) {
		__atomic_store_n(&repatch_dlc_ayane29_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-ayane: TERDAFTAR 18/18 pl29 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-ayane-pl29-anim397.bin), remap chunk [26->%d,27->%d,30->%d], Ninja28_00 replace placeholder base (internal ninjacos29_00), param1 replace slot base nama sama Chunk30 (bukan append), roster Free Battle Ayane siap; voice pl29.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2, prediksi 49/845712; pl29_vstr_system patch TIDAK diserve, cue system mungkin senyap; tanpa Tenshin)\n",
		        new_anim_de[1] ? new_anim_de[1]->chunk : -1,
		        new_anim_de[1] ? new_anim_de[1]->index : -1,
		        guest_of_patch[26], guest_of_patch[27],
		        guest_of_patch[30]);
	}
	if (kept_cat[REPATCH_DLC_RIN] == REPATCH_DLC_RIN_N &&
	    new_cand_ok[2]) {
		__atomic_store_n(&repatch_dlc_rin_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-rin: TERDAFTAR 20/20 pl26 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-rin-pl26-anim397.bin), remap chunk [22->%d,24->%d,30->%d], Uniform26_00 dummy-base override-replace (internal unicos26_00) + Ninja26_00 replace placeholder base (internal ninjacos26_00), param1 replace slot base nama sama Chunk30 (bukan append), roster Free Battle Rin siap; voice pl26.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2, prediksi 89/1736368; vstr pasangan base utuh); Tenshin/Frantic ada di data, equip Frantic f2=121 TIDAK disintesis (file absen lokal, bukti log HP dulu)\n",
		        new_anim_de[2] ? new_anim_de[2]->chunk : -1,
		        new_anim_de[2] ? new_anim_de[2]->index : -1,
		        guest_of_patch[22], guest_of_patch[24],
		        guest_of_patch[30]);
	}
	if (kept_cat[REPATCH_DLC_DAIDOJI] == REPATCH_DLC_DAIDOJI_N &&
	    new_cand_ok[3]) {
		__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-daidoji: TERDAFTAR 20/20 pl25 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-daidoji-pl25-anim397.bin), remap chunk [22->%d,24->%d,27->%d,28->%d,30->%d], Uniform25_00 dummy-base override-replace (internal unicos25_00) + Ninja25_00 replace placeholder base (internal ninjacos25_00), param1 replace slot base nama sama Chunk30 (bukan append), roster Free Battle Daidoji siap; voice pl25.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2, prediksi 96/1936464; vstr pasangan base utuh); Tenshin/Frantic ada di data, equip f2/f3=160 TIDAK disintesis (file FreeCos86 absen lokal, bukti log HP dulu)\n",
		        new_anim_de[3] ? new_anim_de[3]->chunk : -1,
		        new_anim_de[3] ? new_anim_de[3]->index : -1,
		        guest_of_patch[22], guest_of_patch[24],
		        guest_of_patch[27], guest_of_patch[28],
		        guest_of_patch[30]);
	}
	if (kept_cat[REPATCH_DLC_KANU] == REPATCH_DLC_KANU_N &&
	    new_cand_ok[4]) {
		__atomic_store_n(&repatch_dlc_kanu_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-kanu: TERDAFTAR 18/18 pl32 _00, anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-kanu-pl32-anim397.bin), remap chunk [24->%d,27->%d,33->%d], Ninja31_00 replace placeholder base (internal ninjacos32_00), alias face/param id385/560/6359 replace slot base (bukan append), roster Free Battle Kan'u siap; voice pl32.awb loose 00-update diserve sempit saat diminta (dlc-voice, AFS2, prediksi 49/875568; pl32_vstr_system patch TIDAK diserve, cue system mungkin senyap; tanpa Tenshin)\n",
		        new_anim_de[4] ? new_anim_de[4]->chunk : -1,
		        new_anim_de[4] ? new_anim_de[4]->index : -1,
		        guest_of_patch[24], guest_of_patch[27],
		        guest_of_patch[33]);
	}
	if (kept_cat[REPATCH_DLC_NARAKU] == REPATCH_DLC_NARAKU_N &&
	    new_cand_ok[5]) {
		__atomic_store_n(&repatch_dlc_naraku_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-naraku: TERDAFTAR 24/24 pl33 _00 (18 karakter incl Uniform27 normal master24 + gate hr85/FreeCos90/91 tahap A), anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-naraku-pl33-anim397.bin), remap chunk [24->%d,28->%d,29->%d], alias face/param id386/561/6360 replace slot base (bukan append), Ui pl33 override placeholder pl32, cosinfo record patch disintesis gated siap, roster Free Battle Naraku siap; equip sesi placeholder/sync-lama -> tuple patch 24/164/122/122 normal Uniform27 Tenshin FreeCos90, record patch persis read-only, lain Mulai ditolak (hooks); voice pl33.awb loose diserve sempit (dlc-voice, AFS2, prediksi 113/1683292; vstr patch TIDAK diserve, cue system mungkin senyap); Tenshin/Frantic ada di data, style f2/f3=122 Swim/Bura\n",
		        new_anim_de[5] ? new_anim_de[5]->chunk : -1,
		        new_anim_de[5] ? new_anim_de[5]->index : -1,
		        guest_of_patch[24], guest_of_patch[28],
		        guest_of_patch[29]);
	}
	/* Uniform28 normal Kagura terdaftar kategori Ayame:
	 * gate finalize sudah mensyaratkan kept+replace, cek
	 * ulang di publikasi (entri Ayame bisa gugur sesudah
	 * gate, mis. cache anim397 Ayame gagal) supaya Kagura
	 * tidak siap tanpa kostum normalnya. */
	int kagura_uniform28_ok = 0;
	for (int i = 0; i < repatch_dlc_n; i++)
		if (repatch_dlc_entries[i].keep &&
		    repatch_dlc_entries[i].replace &&
		    (!strcasecmp(repatch_dlc_entries[i].name,
		                 "Model/Costume/Uniform/28_00_H.cat") ||
		     !strcasecmp(repatch_dlc_entries[i].name,
		                 "Model/Costume/Uniform/28_00_L.cat")))
			kagura_uniform28_ok++;
	if (kept_cat[REPATCH_DLC_KAGURA] == REPATCH_DLC_KAGURA_N &&
	    new_cand_ok[6] && kagura_uniform28_ok == 2) {
		__atomic_store_n(&repatch_dlc_kagura_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-kagura: TERDAFTAR 24/24 pl34 _00 (16 karakter + gate hr86/FreeCos92/93 tahap A + Uniform28 normal master25), anim 452->397 (slot patch Chunk%02d idx %d, kandidat overlay cache .dlc-kagura-pl34-anim397.bin), remap chunk [24->%d,28->%d,29->%d], alias face/param id387/562/6361 replace slot base (bukan append), Ui pl34 override placeholder pl32, cosinfo record patch disintesis gated siap, roster Free Battle True Kagura siap; equip sesi placeholder/sync-lama -> tuple patch 25/166/123/123 normal Uniform28 Tenshin FreeCos92, record patch persis read-only, lain Mulai ditolak (hooks); voice pl34.awb loose diserve sempit (dlc-voice, AFS2, prediksi 96/1612344; vstr patch TIDAK diserve, cue system mungkin senyap); Tenshin/Frantic ada di data, style f2/f3=123 Swim/Bura\n",
		        new_anim_de[6] ? new_anim_de[6]->chunk : -1,
		        new_anim_de[6] ? new_anim_de[6]->index : -1,
		        guest_of_patch[24], guest_of_patch[28],
		        guest_of_patch[29]);
	}
	if (kept_cat[REPATCH_DLC_CE0002] == 4 &&
	    ce0002_guest_id[0] >= 0 && ce0002_guest_id[1] >= 0) {
		__atomic_store_n(&repatch_dlc_ce0002_ids_shared[0],
		                 ce0002_guest_id[0] + 1, __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_ce0002_ids_shared[1],
		                 ce0002_guest_id[1] + 1, __ATOMIC_RELEASE);
		fprintf(stderr, "repatch dlc-ce0002: TERDAFTAR descriptor id6562 + AdvSpt id6472 replace Chunk27->guest%d, sp002 guest-id=%d sp003 guest-id=%d (id patch 7782/7783 tidak dipakai hook; flag6571/6572 + placement global250/251 siap, teks/sound/reward belum terbukti)\n",
		        guest_of_patch[27], ce0002_guest_id[0],
		        ce0002_guest_id[1]);
	}
	{
		char chunks[256] = ""; size_t co = 0;
		for (int ch = 0; ch < 256; ch++)
			if (repatch_dlc_chunk_registered[ch])
				co += (size_t)snprintf(chunks + co, sizeof chunks - co,
				                       "%s%02d", co ? "," : "", ch);
		char remap[512] = ""; size_t ro = 0;
		for (int ch = 0; ch < 256; ch++)
			if (guest_of_patch[ch] >= 0)
				ro += (size_t)snprintf(remap + ro,
					sizeof remap - ro, "%s%d->%d",
					ro ? "," : "", ch, guest_of_patch[ch]);
		fprintf(stderr, "repatch dlc-stagea: TERDAFTAR %d entri (%d append patch-only + %d replace entri base), filename gabungan %zu bytes (%u base + %d append) chunk patch [%s] remap guest [%s] -> %s (berlaku baca filename berikutnya/restart)\n",
		        kept, appended, replaced, total, bcount, appended,
		        chunks, remap, repatch_dlc_merged_path);
	}
	repatch_dlc_stageb(fs_root, mods, names, n_names, w);   /* tahap B: tabel dressing */
}
/* build the entry map once: enabled mods (priority order) x filename.bin, size-checked against ChunkXX.bin */
static void repatch_chunk_build(const char *fs_root, repatch_fold_fn fold) {
	repatch_dlc_ayame_reset_ready();   /* jangan pakai flag/id build lama */
	repatch_dlc_ce0002_reset_ids();
	for (int i = 0; i < 256; i++) repatch_ctx_orig_fd[i] = -1;   /* v120: static 0 would be stdin */
	__atomic_store_n(&repatch_ctx_dressing, 0, __ATOMIC_RELEASE);
	const RepatchSet *mods = repatch_mods(fs_root);
	repatch_dlc_built_on = repatch_dlc_stagea_enabled(fs_root);
	if (!mods->n) return;   /* no mods (or RECOMP_REPATCH=0): nothing to overlay, no log noise */
	int n_names; RepatchNameEntry *names = repatch_chunk_names(fs_root, fold, &n_names);
	if (!names) return;
	RepatchWalk w = {fs_root, 0, 0, names, n_names, 0, 0, 0, 0, 0};
	for (int i = 0; i < mods->n; i++) {
		/* v194: 00-update OFF tidak di-walk (kandidat patch nol,
		 * OFF identik tanpa 00-update; ON rescan live reload) */
		if (!strcmp(mods->name[i], "00-update") && !mods->on[i]) continue;
		w.mod_name = mods->name[i]; w.mod = i; w.walked = 0; w.truncated = 0;
		repatch_walk_dir(&w, "", 0);
		if (w.truncated) fprintf(stderr, "repatch chunk: mod \"%s\": over %d files, the rest not scanned for internal paths\n",
		                         mods->name[i], REPATCH_CHUNK_MAX_FILES);
	}
	repatch_patch_candidates(fs_root, mods, names, n_names, &w);   /* v168 */
	repatch_dlc_stagea_finalize(fs_root, fold, mods, names, n_names, &w);   /* DLC tahap A+B (OFF=v190) */
	/* Free Battle dynamic slots + wireless-lobby watch (see header comment):
	 * candidates for arcade + every arena placement the panel/launcher may
	 * write mid-run, file_size = the original entry size (the patch is
	 * same-size), so the slot exists before the file does. A real walked
	 * 005 file for the same entry is already dynamic and is not duplicated. */
	{
		const char *fb_env = getenv("RECOMP_FREEBATTLE");
		int fb_mod = -1;
		for (int i = 0; i < mods->n; i++) if (!strcmp(mods->name[i], "005-freebattle")) fb_mod = i;
		if (fb_mod >= 0 && !(fb_env && !strcmp(fb_env, "0"))) {
			RepatchBinEntry *bins[256] = {0}; int bin_ns[256] = {0};
			uint64_t tpk_sizes[256]; char bin_tried[256] = {0};
			int fb_synth = 0;
			char paths[26][64];
			snprintf(paths[0], sizeof paths[0], "Binary/Mission/arcade.bin");
			for (int i = 0; i < 25; i++)
				snprintf(paths[i + 1], sizeof paths[i + 1], "Placement/pl%02d/ac000.cat", i);
			for (int pi = 0; pi < 26; pi++) {
				const int first = repatch_name_find(names, n_names, paths[pi]);
				if (first < 0) continue;
				for (int i = first; i < n_names && !strcasecmp(names[i].name, paths[pi]); i++) {
					const int ch = names[i].chunk, idx = names[i].index;
					int covered = 0;
					for (int k = 0; k < w.n_cand; k++)
						if (w.cand[k].mod == fb_mod && w.cand[k].chunk == ch && w.cand[k].index == idx) { covered = 1; break; }
					if (covered) continue;
					RepatchBinEntry *bin = repatch_bin_cached(fs_root, fold, ch, bins, bin_ns, tpk_sizes, bin_tried);
					if (!bin || idx < 0 || idx >= bin_ns[ch]) continue;
					const uint64_t want = bin[idx].size, off = bin[idx].off;
					if (!want || off > UINT64_MAX - want || off + want > tpk_sizes[ch]) continue;
					if (w.n_cand == w.cap_cand) {
						const int cap = w.cap_cand ? w.cap_cand * 2 : 64;
						RepatchChunkCand *c = realloc(w.cand, (size_t)cap * sizeof *c); if (!c) break;
						w.cand = c; w.cap_cand = cap;
					}
					char p[1200];
					if (snprintf(p, sizeof p, "%s/repatch/005-freebattle/%s", fs_root, paths[pi]) >= (int)sizeof p) continue;
					RepatchChunkCand *c = &w.cand[w.n_cand];
					c->mod = fb_mod; c->chunk = ch; c->index = idx; c->file_size = want; c->src_off = 0; c->dynamic = 1; c->patch_entry = 0; c->acc_fill = 0; c->delta_synth = c->shirt_eligible = c->break_eligible = 0;
					c->path = strdup(p); c->internal = strdup(names[i].name);
					if (!c->path || !c->internal) { free(c->path); free(c->internal); continue; }
					w.n_cand++; fb_synth++;
				}
			}
			/* wireless lobby watch: one range, resolved like the context signals */
			repatch_net_lobby_chunk = -1;
			const int li = repatch_name_find(names, n_names, "Ui/net_lobby.cat");
			if (li >= 0) {
				const int ch = names[li].chunk, idx = names[li].index;
				RepatchBinEntry *bin = repatch_bin_cached(fs_root, fold, ch, bins, bin_ns, tpk_sizes, bin_tried);
				if (bin && idx >= 0 && idx < bin_ns[ch] && bin[idx].size
				    && bin[idx].off <= UINT64_MAX - bin[idx].size
				    && bin[idx].off + bin[idx].size <= tpk_sizes[ch]) {
					repatch_net_lobby_chunk = ch;
					repatch_net_lobby_off = bin[idx].off;
					repatch_net_lobby_size = bin[idx].size;
				}
			}
			for (int i = 0; i < 256; i++) free(bins[i]);
			int fb_dyn = 0;
			for (int k = 0; k < w.n_cand; k++) if (w.cand[k].dynamic) fb_dyn++;
			fprintf(stderr, "repatch freebattle: %d dynamic slot(s) (%d synthesized, arcade + placement arena pl00..pl24; panel Game > FREE BATTLE / wireless lobby; absent file or .off serves original/fallback, present file read fresh per serve, applies at next mission load); wireless lobby watch %s\n",
			        fb_dyn, fb_synth,
			        repatch_net_lobby_chunk >= 0 ? "Ui/net_lobby.cat resolved (panel auto-open on read)"
			                                      : "Ui/net_lobby.cat NOT resolved (panel manual only)");
			if (repatch_net_lobby_chunk >= 0)
				fprintf(stderr, "repatch freebattle: wireless lobby Ui/net_lobby.cat Chunk%02d+%llu (%llu bytes)\n",
				        repatch_net_lobby_chunk, (unsigned long long)repatch_net_lobby_off,
				        (unsigned long long)repatch_net_lobby_size);
		}
	}
	/* v120: names stay alive until the context watchlist is resolved from them below */
	RepatchCtxRule *ctx_rules = 0; int n_ctx_rules = 0, cap_ctx_rules = 0;
	int ctx_rules_per_mod[REPATCH_MAX] = {0};
	int state_per_mod[REPATCH_MAX] = {0};   /* v138: old state_patch mod, ignored whole */
	const char *ctx_env = getenv("RECOMP_CONTEXT_OVERLAY");
	const int ctx_off = ctx_env && !strcmp(ctx_env, "0");
	for (int i = 0; i < mods->n; i++) {
		state_per_mod[i] = repatch_mod_is_state_patch(fs_root, mods->name[i]);
		if (state_per_mod[i]) {
			fprintf(stderr, "repatch v138: mod \"%s\" declares state_patch -- IGNORED (no built-in transform/Frantic patch in APK; use a plain overlay mod)\n",
			        mods->name[i]);
			continue;   /* its declarations are not parsed either */
		}
		if (ctx_off) continue;
		/* v187 regresi rambut Miyabi dressing: ruled mod OFF (Kurumi
		 * terpasang tapi OFF sejak rollback v168) ikut klasifikasi
		 * body 44/22 + marked 132, padahal era rambut tampil
		 * v140-v145 hanya Miyabi 34/12 + marked 88. OFF harus
		 * benar-benar original: rules ruled mod OFF tidak diparse,
		 * tidak menandai entry, tidak masuk watchlist. Toggle ON
		 * memicu rescan+rebuild live reload, rules masuk saat itu. */
		if (!mods->on[i]) {
			char jp[1200];
			snprintf(jp, sizeof jp, "%s/repatch/%s/mod.json", fs_root, mods->name[i]);
			FILE *jf = fopen(jp, "rb");
			if (jf) {
				char jb[4096]; size_t jn = fread(jb, 1, sizeof jb - 1, jf); fclose(jf); jb[jn] = 0;
				if (strstr(jb, "context_overlay"))
					fprintf(stderr, "repatch context: ruled mod \"%s\" OFF: rules/body/marked dilewati, OFF=original (v187; ON memicu rescan live reload)\n", mods->name[i]);
			}
			continue;
		}
		int got = repatch_ctx_rules_of(fs_root, mods->name[i], i, &ctx_rules, &n_ctx_rules, &cap_ctx_rules);
		ctx_rules_per_mod[i] = got > 0 ? got : 0;
		if (ctx_rules_per_mod[i])
			fprintf(stderr, "repatch context: mod \"%s\" is a ruled body mod (context_overlay; dressing original + body options, v122 baseline)\n",
			        mods->name[i]);
	}
	/* v138: drop every per-entry candidate of an old state_patch mod, so the entry
	 * map is exactly the plain-overlay map. The mod stays listed in MODS; turning
	 * it on does nothing. Plain overlay mods (incl. the new transform/Frantic
	 * clothes mod, which must not declare state_patch) serve normally. */
	{
		int kept = 0, dropped = 0, ignored = 0;
		for (int i = 0; i < mods->n; i++) ignored += state_per_mod[i] != 0;
		for (int k = 0; k < w.n_cand; k++) {
			if (state_per_mod[w.cand[k].mod]) { free(w.cand[k].path); free(w.cand[k].internal); dropped++; }
			else w.cand[kept++] = w.cand[k];
		}
		w.n_cand = kept;
		if (ignored)
			fprintf(stderr, "repatch v138: %d state_patch mod(s) ignored, %d candidate(s) dropped; plain overlay mods/features unchanged\n",
			        ignored, dropped);
	}
	/* v182 delta runtime_patch: declarations; v194 first ON per
	 * kind wins (a first declaration that is OFF no longer blocks
	 * a later ON one; kaos position = the ON mod's priority, so
	 * enabled mods above it still win whole), all OFF = first
	 * declaration (slot/slack stay for the live toggle, which
	 * rescans anyway). state_patch mods already dropped above,
	 * 00-update/005 cannot declare. Then synthetic slot
	 * candidates for every present costume entry. */
	{
		int shirt_mod = -1, break_mod = -1; char *shirt_payload = 0;
		int shirt_decl[REPATCH_MAX], break_decl[REPATCH_MAX];
		char *shirt_payloads[REPATCH_MAX] = {0};
		int n_shirt_decl = 0, n_break_decl = 0;
		for (int i = 0; i < mods->n; i++) {
			if (state_per_mod[i] || !strcmp(mods->name[i], "00-update")
			    || !strcmp(mods->name[i], "005-freebattle")) continue;
			int kind = 0; char *payload = 0;
			const int rc = repatch_rt_declaration(fs_root, mods->name[i], &kind, &payload);
			if (rc < 0) {
				fprintf(stderr, "repatch runtime_patch: mod \"%s\" mod.json runtime_patch malformed/unknown: declaration ignored, its plain files still serve\n",
				        mods->name[i]);
				continue;
			}
			if (!rc) continue;
			if (kind == 1) {
				shirt_decl[n_shirt_decl] = i;
				shirt_payloads[n_shirt_decl++] = payload;
			} else break_decl[n_break_decl++] = i;
		}
		shirt_mod = repatch_rt_choose_decl(mods->on, shirt_decl, n_shirt_decl);
		break_mod = repatch_rt_choose_decl(mods->on, break_decl, n_break_decl);
		for (int k = 0; k < n_shirt_decl; k++) {
			if (shirt_decl[k] == shirt_mod) shirt_payload = shirt_payloads[k];
			else {
				fprintf(stderr, "repatch runtime_patch: mod \"%s\" also declares uzaki_shirt (%s): ignored, %s kaos mod \"%s\" (%s) wins\n",
				        mods->name[shirt_decl[k]],
				        mods->on[shirt_decl[k]] ? "ON" : "OFF",
				        mods->on[shirt_mod] ? "first ON" : "first (all OFF)",
				        mods->name[shirt_mod],
				        mods->on[shirt_mod] ? "ON" : "OFF");
				free(shirt_payloads[k]);
			}
		}
		for (int k = 0; k < n_break_decl; k++)
			if (break_decl[k] != break_mod)
				fprintf(stderr, "repatch runtime_patch: mod \"%s\" also declares break_off (%s): ignored, %s Break Off mod \"%s\" (%s) wins\n",
				        mods->name[break_decl[k]],
				        mods->on[break_decl[k]] ? "ON" : "OFF",
				        mods->on[break_mod] ? "first ON" : "first (all OFF)",
				        mods->name[break_mod],
				        mods->on[break_mod] ? "ON" : "OFF");
		if (shirt_mod >= 0 && !repatch_rt_load_shirt(fs_root, fold, names, n_names,
		                                             mods->name[shirt_mod], shirt_payload))
			shirt_mod = -1;   /* donor/payload invalid: kaos inactive, logged in loader */
		free(shirt_payload);
		repatch_rt_shirt_mod = shirt_mod;
		repatch_rt_break_mod = break_mod;
		if (shirt_mod >= 0 || break_mod >= 0) {
			RepatchBinEntry *bins[256] = {0}; int bin_ns[256] = {0};
			uint64_t tpk_sizes[256]; char bin_tried[256] = {0};
			int synth = 0, shirt_slots = 0, break_slots = 0, break_skip01 = 0, dlc_break_slots = 0;
			for (int i = 0; i < n_names; i++) {
				int is_h = 0, excluded = 0, break_excluded = 0;
				if (!repatch_rt_costume_path(names[i].name, &is_h, &excluded,
				                             &break_excluded)) continue;
				const int shirt_elig = shirt_mod >= 0 && !excluded;
				const int break_elig = break_mod >= 0 && !break_excluded;
				const int ch = names[i].chunk, idx = names[i].index;
				RepatchBinEntry *bin = repatch_bin_cached(fs_root, fold, ch, bins, bin_ns, tpk_sizes, bin_tried);
				if (!bin || idx < 0 || idx >= bin_ns[ch] || !bin[idx].size
				    || bin[idx].off > UINT64_MAX - bin[idx].size
				    || bin[idx].off + bin[idx].size > tpk_sizes[ch]) continue;   /* absent entry: no slot */
				if (break_mod >= 0 && break_excluded) break_skip01++;
				if (!shirt_elig && !break_elig) continue;   /* v192: 01_xx tanpa kandidat/slack Break Off */
				if (w.n_cand == w.cap_cand) {
					const int cap = w.cap_cand ? w.cap_cand * 2 : 64;
					RepatchChunkCand *c = realloc(w.cand, (size_t)cap * sizeof *c);
					if (!c) break;
					w.cand = c; w.cap_cand = cap;
				}
				char p[1200];
				snprintf(p, sizeof p, "%s/repatch/%s/mod.json", fs_root,
				         mods->name[shirt_mod >= 0 ? shirt_mod : break_mod]);
				RepatchChunkCand *c = &w.cand[w.n_cand];
				c->mod = shirt_mod >= 0 ? shirt_mod : break_mod;
				c->chunk = ch; c->index = idx; c->file_size = bin[idx].size;
				c->src_off = 0; c->dynamic = 0; c->patch_entry = 0; c->acc_fill = 0;
				c->delta_synth = 1; c->shirt_eligible = shirt_elig; c->break_eligible = break_elig;
				c->path = strdup(p); c->internal = strdup(names[i].name);
				if (!c->path || !c->internal) { free(c->path); free(c->internal); continue; }
				w.n_cand++; synth++; shirt_slots += shirt_elig; break_slots += break_elig;
			}
			/* v194 DLC patch-only FreeCos terdaftar tahap A ikut
			 * retag Break Off: kandidat sintetik di chunk/index
			 * patch (slot virtual-append sesudah tpk patch, bin
			 * patch di-overlay, original dibaca dari tpk patch
			 * via repatch_apply; src_mod 00-update > mod delta).
			 * Kaos tidak ikut (scope Break Off saja), Swim/Bura/
			 * canbadge/hr bukan pola kostum delta. Toggle DLC OFF
			 * / registrasi gagal = nol kandidat ini. */
			if (break_mod >= 0 && repatch_dlc_built_on &&
			    repatch_dlc_merged_ok) {
				for (int i = 0; i < repatch_dlc_n; i++) {
					RepatchDlcEntry *de = &repatch_dlc_entries[i];
					int is_h = 0, excluded = 0, break_excluded = 0;
					if (!de->keep || de->cat != REPATCH_DLC_FREECOS ||
					    !repatch_rt_costume_path(de->name, &is_h,
					                             &excluded,
					                             &break_excluded) ||
					    break_excluded) continue;
					int dup = 0;
					for (int k = 0; k < w.n_cand; k++)
						if (w.cand[k].delta_synth &&
						    w.cand[k].chunk == de->chunk &&
						    w.cand[k].index == de->index) { dup = 1; break; }
					if (dup) continue;
					RepatchBinEntry *bin = repatch_bin_cached(
					    fs_root, fold, de->chunk, bins, bin_ns,
					    tpk_sizes, bin_tried);
					if (!bin || de->index < 0 ||
					    de->index >= bin_ns[de->chunk] ||
					    bin[de->index].size != de->size ||
					    bin[de->index].off != de->src_off) continue;
					if (w.n_cand == w.cap_cand) {
						const int cap = w.cap_cand ? w.cap_cand * 2 : 64;
						RepatchChunkCand *c = realloc(w.cand, (size_t)cap * sizeof *c);
						if (!c) break;
						w.cand = c; w.cap_cand = cap;
					}
					char p[1200];
					snprintf(p, sizeof p, "%s/repatch/%s/mod.json",
					         fs_root, mods->name[break_mod]);
					RepatchChunkCand *c = &w.cand[w.n_cand];
					c->mod = break_mod; c->chunk = de->chunk;
					c->index = de->index; c->file_size = de->size;
					c->src_off = 0; c->dynamic = 0; c->patch_entry = 0; c->acc_fill = 0;
					c->delta_synth = 1; c->shirt_eligible = 0;
					c->break_eligible = 1;
					c->path = strdup(p); c->internal = strdup(de->name);
					if (!c->path || !c->internal) { free(c->path); free(c->internal); continue; }
					w.n_cand++; synth++; break_slots++; dlc_break_slots++;
				}
			}
			for (int i = 0; i < 256; i++) free(bins[i]);
			fprintf(stderr, "repatch runtime_patch: kaos SUGOI DEKAI %s, Break Off %s; %d costume slot(s) synthesized (%d kaos-eligible, %d break-eligible incl dlc-break=%d, break-skip-01=%d; 01_00/07_00 kaos-excluded, Ninja01 break-excluded Miyabi bawaan, Uniform/FreeCos01 winner-aware, Uniform20_00 synthesis fails to original; slot slack kaos H+512KiB/L+192KiB, break-only +4KiB; toggle live via .off)\n",
			        shirt_mod >= 0 ? mods->name[shirt_mod] : "(none/inactive)",
			        break_mod >= 0 ? mods->name[break_mod] : "(none)",
			        synth, shirt_slots, break_slots, dlc_break_slots, break_skip01);
		}
	}
	if (w.n_cand > 1) qsort(w.cand, (size_t)w.n_cand, sizeof *w.cand, repatch_cand_cmp);
	RepatchChunkEntry *entries = 0; int n = 0, cap = 0, refused = 0, logged = 0;
	RepatchBinEntry *bin = 0; int bin_chunk = -1, bin_n = 0; uint64_t tpk_size = UINT64_MAX;
	uint64_t virt_cursor[256];   /* v119: per-build virtual-append cursor (a reload starts at EOF again) */
	for (int q = 0; q < 256; q++) virt_cursor[q] = UINT64_MAX;
	for (int i = 0; i < w.n_cand;) {
		int j = i;   /* one entry (chunk, index): candidates in priority order, first same-size wins */
		while (j < w.n_cand && w.cand[j].chunk == w.cand[i].chunk && w.cand[j].index == w.cand[i].index) j++;
		if (w.cand[i].chunk != bin_chunk) {
			free(bin); bin_chunk = w.cand[i].chunk;
			bin = repatch_chunk_bin(fs_root, fold, bin_chunk, &bin_n, &tpk_size);
		}
		int done = 0; uint64_t slot_off = 0, slot_size = 0;   /* v122: top candidate's slot; fallbacks share it */
		if (bin && w.cand[i].chunk >= 0 && w.cand[i].chunk < 256 && virt_cursor[w.cand[i].chunk] == UINT64_MAX)
			virt_cursor[w.cand[i].chunk] = tpk_size == UINT64_MAX ? 0 : (tpk_size + 63) & ~63ull;
		/* v194 slot grup: max(original, SEMUA kandidat grup) +
		 * slack delta tetap (di bawah). Kandidat bawah yang lebih
		 * besar dari kandidat teratas (mis. Miyabi ON di bawah
		 * kaos OFF kecil) tidak lagi ke-skip file>slot diam-diam;
		 * byte lebih kecil di-pad nol seperti v119/v122. */
		uint64_t group_max = 0;
		for (int k = i; k < j; k++)
			if (w.cand[k].file_size > group_max) group_max = w.cand[k].file_size;
		for (int k = i; k < j; k++) {
			RepatchChunkCand *c = &w.cand[k];
			const char *why = 0; uint64_t want = 0, off = 0;
			if (!c->file_size) why = "candidate size 0 refused";
			else if (!bin) why = "no tpk/Chunk bin for its chunk (update/DLC chunk not imported?)";
			else if (c->index < 0 || c->index >= bin_n) why = "index outside its Chunk bin";
			else {
				want = bin[c->index].size; off = bin[c->index].off;
				/* fill-size0 DLC (acc/FreeCos14-29,34): descriptor base size0 memang
				 * slot kosong yang diisi patch (toggle ON,
				 * repatch_dlc_acc_fill); slot virtual-append
				 * di bawah, bin dipatch ke slot itu. Selain
				 * itu size0 tetap refused. */
				if ((!want && !c->acc_fill) ||
				    off > UINT64_MAX - want) why = "entry size 0 / range malformed in its Chunk bin (refused)";
				else if (off + want > tpk_size) why = "entry range past the end of its .tpk (index/.tpk mismatch)";
				/* v119: any mod size is allowed; a different size gets a virtual-append offset and
				 * the ChunkXX.bin table the game reads is patched to point at it (below) */
			}
			if (why) {
				refused++;
				if (logged++ < REPATCH_CHUNK_LOG_MAX) {
					if (want) fprintf(stderr, "repatch chunk: refused %s from mod \"%s\" (Chunk%02d index %d at +%llu, mod file %llu bytes, original entry %llu bytes): %s\n",
					        c->internal, mods->name[c->mod], c->chunk, c->index, (unsigned long long)off,
					        (unsigned long long)c->file_size, (unsigned long long)want, why);
					else fprintf(stderr, "repatch chunk: refused %s from mod \"%s\" (Chunk%02d index %d, mod file %llu bytes): %s\n",
					        c->internal, mods->name[c->mod], c->chunk, c->index,
					        (unsigned long long)c->file_size, why);
				}
				continue;   /* a lower-priority mod's same-size file may still win this entry */
			}
			if (n == cap) {
				const int ncap = cap ? cap * 2 : 64;
				RepatchChunkEntry *e = realloc(entries, (size_t)ncap * sizeof *e);
				if (!e) continue;
				entries = e; cap = ncap;
			}
			RepatchChunkEntry *e = &entries[n++];
			e->chunk = c->chunk; e->mod = c->mod; e->index = c->index;
			e->orig_off = off; e->orig_size = want; e->file_size = c->file_size; e->src_off = c->src_off; e->max_end = 0;
			if (!done) {   /* v194: slot grup, bukan kandidat teratas */
				slot_size = group_max;
				if (want > slot_size) slot_size = want;   /* v168 anti-truncate */
				/* slack delta tetap: kaos H+512KiB/L+192KiB
				 * (growth teramati H +429760 / L +135232), Break
				 * Off +4KiB (retag max +192); keduanya dijumlah
				 * supaya retag hasil kaos tetap muat. */
				uint64_t slack = 0;
				for (int q = i; q < j; q++) if (w.cand[q].delta_synth) {
					int is_h = 0, excluded = 0, break_excluded = 0;
					repatch_rt_costume_path(w.cand[q].internal, &is_h,
					                        &excluded, &break_excluded);
					if (w.cand[q].shirt_eligible)
						slack = is_h ? (512ull << 10) : (192ull << 10);
					if (w.cand[q].break_eligible) slack += 4ull << 10;
				}
				if (slack && slot_size <= UINT64_MAX - slack)
					slot_size += slack;
				if (slot_size == want) slot_off = off;
				else { slot_off = virt_cursor[c->chunk]; virt_cursor[c->chunk] += (slot_size + 63) & ~63ull; }
			}
			e->off = slot_off; e->size = slot_size;
			e->path = c->path; e->internal = c->internal; c->path = c->internal = 0;
			e->fd = -1; e->warned = 0; e->hit_logged = 0;
			e->ctx_original = 0; e->ctx_logged = 0; e->ctx_warned = 0;
			e->body_class = 0; e->last_decision = -1;
			e->delta_synth = c->delta_synth; e->shirt_eligible = c->shirt_eligible;
			e->break_eligible = c->break_eligible; e->last_delta = -1;
			e->dynamic = c->dynamic;
			e->serve_hash = 0; e->serve_hash_size = 0;
			e->serve_hash_mtime_s = 0; e->serve_hash_mtime_ns = 0;
			e->serve_hash_ok = 0;
			e->slot_skip_logged = 0;
			e->dressing_logged_enter = 0; e->dressing_logged_decision = -999;
			e->dyn_ino = e->dyn_last_ino = 0;
			e->dyn_mtime_s = e->dyn_last_mtime_s = 0;
			e->dyn_mtime_ns = e->dyn_last_mtime_ns = 0;
			if (!done && logged++ < REPATCH_CHUNK_LOG_MAX)
				fprintf(stderr, "repatch chunk: %s from mod \"%s\" overlays Chunk%02d+%llu (%llu bytes%s%s%s)\n",
				        e->internal, mods->name[e->mod], e->chunk,
				        (unsigned long long)e->off, (unsigned long long)e->size,
				        e->size == e->orig_size ? "" : ", v119 virtual-append, Chunk bin patched",
				        e->file_size < e->orig_size && e->size == e->orig_size
				            ? ", slot raised to original size anti-truncate" : "",
				        mods->on[e->mod] ? "" : ", mod OFF at start, v122 live slot");
			done = 1;
		}
		i = j;
	}
	free(bin);
	for (int i = 0; i < w.n_cand; i++) { free(w.cand[i].path); free(w.cand[i].internal); }
	free(w.cand);
	if (n > 1) qsort(entries, (size_t)n, sizeof *entries, repatch_entry_cmp);
	for (int i = 0; i < n; i++) {
		const uint64_t end = entries[i].off + entries[i].size;
		entries[i].max_end = end;
		if (i && entries[i - 1].chunk == entries[i].chunk && entries[i - 1].max_end > end)
			entries[i].max_end = entries[i - 1].max_end;
	}
	/* v120: mark winning entries whose OWN mod carries a dressing_room rule (a losing mod's rule
	 * never marks the winner), then resolve the signal watchlist from filename.bin names.
	 * v121: also mark every Model/Costume/ and weapon entry of a ruled mod (see header: dressing
	 * loads the whole costume batch, and the unruled Ninja entry crashed it on the phone). */
	int ctx_marked = 0, ctx_auto = 0, body_normal_n = 0, body_transform_n = 0;
	if (n_ctx_rules) for (int i = 0; i < n; i++) {
		if (ctx_rules_per_mod[entries[i].mod]) {   /* v122 body class, ruled mods only */
			const char *bp = entries[i].internal;
			if (!strncasecmp(bp, "Model/Costume/Uniform/", 22) || !strncasecmp(bp, "Model/Costume/FreeCos/", 22)) { entries[i].body_class = 1; body_normal_n++; }
			else if (!strncasecmp(bp, "Model/Costume/Ninja/", 20)) { entries[i].body_class = 2; body_transform_n++; }
		}
		for (int r = 0; r < n_ctx_rules; r++)
			if (ctx_rules[r].mod == entries[i].mod && !strcasecmp(ctx_rules[r].path, entries[i].internal)) {
				entries[i].ctx_original = 1; ctx_marked++; break;
			}
		if (!entries[i].ctx_original && ctx_rules_per_mod[entries[i].mod]) {
			const char *p = entries[i].internal;
			int weapon = 0;
			for (const char *s = p; s[0] && s[1] && s[2] && s[3] && s[4]; s++)
				if (s[0] == '/' && !strncasecmp(s + 1, "wpn", 3) && s[4] >= '0' && s[4] <= '9') { weapon = 1; break; }
			if (!strncasecmp(p, "Model/Costume/", 14) || weapon) {
				entries[i].ctx_original = 1; ctx_marked++; ctx_auto++;
			}
		}
	}
	/* Watchlist dressing SELALU dibangun (log ENTER/dressing-part
	 * tiap masuk/ganti, termasuk sweater saja tanpa ruled mod:
	 * Miyabi botak served=0 tidak terbaca tanpa ini). Serve
	 * original tetap hanya entri ctx_original ruled mod; tanpa
	 * rules flag dressing tidak mengubah byte yang diserve. */
	if (!ctx_off) {
		RepatchCtxWatch *watch = 0; int n_watch = 0, cap_watch = 0, n_enter = 0, n_leave = 0;
		RepatchBinEntry *bins[256] = {0}; int bin_ns[256] = {0}; char bin_tried[256] = {0};
		for (int i = 0; i < n_names && n_watch < 8192; i++) {
			int sig = repatch_ctx_signal_of(names[i].name);
			if (!sig || names[i].chunk < 0 || names[i].chunk > 255) continue;
			int ch = names[i].chunk;
			if (!bin_tried[ch]) { uint64_t tpk_size; bin_tried[ch] = 1;
				bins[ch] = repatch_chunk_bin(fs_root, fold, ch, &bin_ns[ch], &tpk_size); }
			if (!bins[ch] || names[i].index < 0 || names[i].index >= bin_ns[ch]) continue;
			uint64_t size = bins[ch][names[i].index].size, off = bins[ch][names[i].index].off;
			if (!size || off > UINT64_MAX - size) continue;
			if (n_watch == cap_watch) { int cap = cap_watch ? cap_watch * 2 : 64;
				RepatchCtxWatch *nw = realloc(watch, (size_t)cap * sizeof *nw);
				if (!nw) break;
				watch = nw; cap_watch = cap; }
			watch[n_watch].chunk = ch; watch[n_watch].enter = sig > 0;
			watch[n_watch].off = off; watch[n_watch].size = size;
			watch[n_watch].name = strdup(names[i].name);
			if (!watch[n_watch].name) continue;
			if (sig > 0) n_enter++; else n_leave++;
			n_watch++;
		}
		for (int i = 0; i < 256; i++) free(bins[i]);
		if (n_watch > 1) qsort(watch, (size_t)n_watch, sizeof *watch, repatch_ctx_watch_cmp);
		repatch_ctx_watch = watch; repatch_ctx_watch_n = n_watch;
		for (int i = 0; i < mods->n; i++) if (ctx_rules_per_mod[i])
			fprintf(stderr, "repatch context: dressing_room rules %d from mod \"%s\" marked %d entries (v121 auto costume+weapon %d) watch enter %d exit %d ranges\n",
			        ctx_rules_per_mod[i], mods->name[i], ctx_marked, ctx_auto, n_enter, n_leave);
		if (!ctx_marked)
			fprintf(stderr, "repatch context: dressing watchlist log-only (marked %d, rules %d) watch enter %d exit %d ranges; serve original hanya ruled mod\n",
			        ctx_marked, n_ctx_rules, n_enter, n_leave);
		if (!n_watch) fprintf(stderr, "repatch context: no signal ranges resolved: dressing log inactive\n");
	} else if (ctx_off) {
		fprintf(stderr, "repatch context: RECOMP_CONTEXT_OVERLAY=0, context overlay + body options off (v119 behaviour)\n");
	}
	if (body_normal_n || body_transform_n) {
		int bn, bt; repatch_body_values(&bn, &bt);
		fprintf(stderr, "repatch body: normal=%s transform=%s classified normal %d transform %d candidate entries (ruled mods only; Ikaruga=original bytes in the mod slot, Miyabi=mod bytes; dressing always original costume+weapon)\n",
		        bn ? "Miyabi" : "Ikaruga", bt ? "Miyabi" : "Ikaruga", body_normal_n, body_transform_n);
	}
	for (int r = 0; r < n_ctx_rules; r++) free(ctx_rules[r].path);
	free(ctx_rules);
	for (int i = 0; i < n_names; i++) free(names[i].name);
	free(names);
	repatch_chunk_entries = entries; repatch_chunk_n = n;
	{ int slots = 0; for (int i = 0; i < n; i++) if (!i || entries[i].chunk != entries[i - 1].chunk || entries[i].index != entries[i - 1].index) slots++;
	fprintf(stderr, "repatch chunk: %d per-entry overlay slot(s), %d candidate(s) incl. fallbacks/off mods, %d refused (%d mod(s) installed, priority order, 00-update last, v122 live toggle, plain overlay only)\n",
	        slots, n, refused, mods->n); }
}
static void repatch_chunk_ensure(const char *fs_root, repatch_fold_fn fold) {
	if (__atomic_load_n(&repatch_chunk_have, __ATOMIC_ACQUIRE)) return;
	pthread_mutex_lock(&repatch_chunk_lock);
	if (!repatch_chunk_have) {
		repatch_in_overlay = 1;   /* v142: build reads indexes via repatch_apply; no reload re-entry under the lock */
		repatch_chunk_build(fs_root, fold);
		repatch_in_overlay = 0;
		__atomic_store_n(&repatch_chunk_have, 1, __ATOMIC_RELEASE);
	}
	pthread_mutex_unlock(&repatch_chunk_lock);
}
/* host_path is a Chunk .tpk the game opened: its chunk number, and in *src_mod whose whole file it is
 * (the mod index, or the mod count for the game's own app0 file). -1 when it is not a Chunk .tpk under
 * app0/repatch, or mods are off. Builds the entry map on first use. */
static inline int repatch_chunk_of_path(const char *fs_root, const char *host_path, repatch_fold_fn fold, int *src_mod) {
	const size_t rl = strlen(fs_root);
	if (strncmp(host_path, fs_root, rl)) return -1;
	const char *p = host_path + rl; while (*p == '/') p++;
	int src = -2;   /* -2: not yet known to be app0 or a mod */
	const RepatchSet *mods = 0;
	if (!strncasecmp(p, "app0/", 5)) { p += 5; }
	else if (!strncasecmp(p, "repatch/", 8)) {
		p += 8;
		const char *sl = strchr(p, '/'); if (!sl || sl == p || (size_t)(sl - p) >= 72) return -1;
		char name[72]; memcpy(name, p, (size_t)(sl - p)); name[sl - p] = 0;
		mods = repatch_mods(fs_root); src = -1;   /* an unknown/disabled mod's whole file: nothing overlays it */
		for (int i = 0; i < mods->n; i++) if (!strcmp(mods->name[i], name)) { src = i; break; }
		p = sl + 1;
	} else return -1;
	while (*p == '/') p++;
	if (strncasecmp(p, "tpk/Chunk", 9)) return -1;
	p += 9;
	if (*p < '0' || *p > '9') return -1;
	int chunk = 0, digits = 0;
	while (*p >= '0' && *p <= '9' && digits < 4) { chunk = chunk * 10 + (*p++ - '0'); digits++; }
	if (digits > 3 || chunk > 255 || strcasecmp(p, ".tpk")) return -1;
	const char *e = getenv("RECOMP_REPATCH");
	if (e && !strcmp(e, "0")) {
		static int said; if (!__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED))
			fprintf(stderr, "repatch chunk: RECOMP_REPATCH=0, per-entry overlay off\n");
		return -1;
	}
	if (!mods) mods = repatch_mods(fs_root);
	if (src == -2) src = mods->n;   /* the game's own file: every mod's entry may overlay it */
	if (!mods->n) return -1;
	repatch_chunk_ensure(fs_root, fold);
	if (!repatch_chunk_n) return -1;
	if (src_mod) *src_mod = src;
	return chunk;
}
/* overlay the mod bytes over buf[0..n_read), which the game just read from Chunk<chunk>.tpk at read_off
 * (src_mod as repatch_chunk_of_path reported). Returns how many entries contributed. Only the bytes
 * actually read are touched; a short/EOF read overlays just its part. */
/* v175 snapshot gate: dynamic 005 hanya serve pilihan yang
 * dibekukan saat Mulai. Panel hanya menyimpan setting; fb_apply
 * sekali saat Mulai menulis freebattle.json yang sama. Bila file
 * berubah tengah battle, serve kembali original untuk slot
 * dinamis, bukan mencampur pilihan baru ke sesi berjalan. */
static int repatch_fb_snapshot_matches(const char *fs_root) {
	if (!fb_session_active()) return 0;
	char path[1200];
	snprintf(path, sizeof path, "%s/repatch/005-freebattle/freebattle.json", fs_root);
	struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode)) return 0;
	static uint64_t c_ino; static int64_t c_ms; static long c_mn;
	static int64_t c_size; static int c_player, c_enemy, c_stage, c_have;
	static pthread_mutex_t c_lock = PTHREAD_MUTEX_INITIALIZER;
	pthread_mutex_lock(&c_lock);
	if (!c_have || c_ino != (uint64_t)st.st_ino ||
	    c_ms != (int64_t)st.st_mtim.tv_sec || c_mn != st.st_mtim.tv_nsec ||
	    c_size != (int64_t)st.st_size) {
		char buf[256] = "";
		FILE *f = fopen(path, "rb");
		if (f) { size_t got = fread(buf, 1, sizeof buf - 1, f); buf[got] = 0; fclose(f); }
		int player = -999, enemy = -999, stage = -999;
		const char *q;
		if ((q = strstr(buf, "\"player\"")) != NULL) player = atoi(q + 8 + strspn(q + 8, " :"));
		if ((q = strstr(buf, "\"enemy\"")) != NULL) enemy = atoi(q + 7 + strspn(q + 7, " :"));
		if ((q = strstr(buf, "\"stage\"")) != NULL) stage = atoi(q + 7 + strspn(q + 7, " :"));
		c_ino = (uint64_t)st.st_ino; c_ms = (int64_t)st.st_mtim.tv_sec;
		c_mn = st.st_mtim.tv_nsec; c_size = (int64_t)st.st_size;
		c_player = player; c_enemy = enemy; c_stage = stage; c_have = 1;
	}
	const int ok = fb_session_overlay_matches(c_player, c_enemy, c_stage);
	pthread_mutex_unlock(&c_lock);
	return ok;
}
/* v194: fd tpk original efektif per chunk (cache). Saat serve
 * repatch_in_overlay=1 sehingga repatch_apply tidak me-resolve
 * chunk DLC terdaftar (app0 tidak punya Chunk patch): fallback
 * langsung ke 00-update/tpk bila chunk terdaftar stage A dan
 * toggle DLC built ON. Base chunk tetap app0. */
static int repatch_orig_tpk_fd(const char *fs_root, repatch_fold_fn fold,
                               int chunk) {
	int ofd = __atomic_load_n(&repatch_ctx_orig_fd[chunk], __ATOMIC_ACQUIRE);
	if (ofd >= 0) return ofd;
	char op[1200];
	snprintf(op, sizeof op, "%s/app0/tpk/Chunk%02d.tpk", fs_root, chunk);
	repatch_apply(op, sizeof op, fs_root, fold);
	ofd = open(op, O_RDONLY);
	if (ofd < 0 && repatch_dlc_built_on &&
	    chunk >= 0 && chunk < 256 && repatch_dlc_chunk_registered[chunk]) {
		snprintf(op, sizeof op, "%s/repatch/00-update/tpk/Chunk%02d.tpk",
		         fs_root, chunk);
		ofd = open(op, O_RDONLY);
	}
	if (ofd >= 0) {
		int want_fd = -1;
		if (!__atomic_compare_exchange_n(&repatch_ctx_orig_fd[chunk],
		                                 &want_fd, ofd, 0, __ATOMIC_ACQ_REL,
		                                 __ATOMIC_ACQUIRE)) {
			close(ofd); ofd = want_fd;
		}
	}
	return ofd;
}
/* v182 delta: whole original entry bytes / whole winner file bytes, for the
 * transform input. 0 = unreadable (caller falls back to the plain serve). */
static int repatch_rt_read_original(const char *fs_root, repatch_fold_fn fold,
                                    RepatchChunkEntry *e, uint8_t **out, size_t *out_len) {
	*out = 0; *out_len = 0;
	if (e->orig_size > (64ull << 20)) return 0;
	int ofd = repatch_orig_tpk_fd(fs_root, fold, e->chunk);
	if (ofd < 0) return 0;
	*out = malloc(e->orig_size ? (size_t)e->orig_size : 1);
	if (!*out) return 0;
	size_t got = 0;
	while (got < e->orig_size) {
		const ssize_t r = pread(ofd, *out + got, (size_t)e->orig_size - got,
		                        (off_t)(e->orig_off + got));
		if (r <= 0) break;
		got += (size_t)r;
	}
	if (got != e->orig_size) { free(*out); *out = 0; return 0; }
	*out_len = (size_t)e->orig_size;
	return 1;
}
static int repatch_rt_read_winner(RepatchChunkEntry *sel, uint8_t **out, size_t *out_len) {
	*out = 0; *out_len = 0;
	if (sel->file_size > (64ull << 20)) return 0;
	int fd = sel->dynamic ? open(sel->path, O_RDONLY)
	                       : __atomic_load_n(&sel->fd, __ATOMIC_ACQUIRE);
	if (fd < 0 && !sel->dynamic) {
		fd = open(sel->path, O_RDONLY);
		if (fd >= 0) {
			int want = -1;
			if (!__atomic_compare_exchange_n(&sel->fd, &want, fd, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
				close(fd); fd = want;
			}
		}
	}
	if (fd < 0) return 0;
	*out = malloc(sel->file_size ? (size_t)sel->file_size : 1);
	if (!*out) { if (sel->dynamic) close(fd); return 0; }
	size_t got = 0;
	while (got < sel->file_size) {
		const ssize_t r = pread(fd, *out + got, (size_t)sel->file_size - got,
		                        (off_t)(sel->src_off + got));
		if (r <= 0) break;
		got += (size_t)r;
	}
	if (sel->dynamic) close(fd);
	if (got != sel->file_size) { free(*out); *out = 0; return 0; }
	*out_len = (size_t)sel->file_size;
	return 1;
}
/* Log serve/dressing: part + slot kostum C1/C2 + hash isi. */
static const char *repatch_part_of(const char *p) {
	if (strstr(p, "/hr") && !strncasecmp(p, "Model/Playable/hr", 17))
		return "hair";
	if (!strncasecmp(p, "Model/Costume/", 14)) return "costume";
	if (!strncasecmp(p, "Model/Acc/", 10)) return "accessory";
	if (!strncasecmp(p, "Model/Playable/pl", 17)) return "face/body";
	for (const char *s = p; s[0] && s[1] && s[2] && s[3] && s[4]; s++)
		if (s[0] == '/' && !strncasecmp(s + 1, "wpn", 3) &&
		    s[4] >= '0' && s[4] <= '9') return "weapon";
	if (!strncasecmp(p, "Ui/", 3)) return "ui";
	return "other";
}
/* NN_VV_[HL].cat kostum: VV 00=C1, 01=C2, dst; -1 bukan pola. */
static int repatch_costume_slot_of(const char *p) {
	if (strncasecmp(p, "Model/Costume/", 14)) return -1;
	const char *b = strrchr(p, '/'); b = b ? b + 1 : p;
	if (!(b[0] >= '0' && b[0] <= '9' && b[1] >= '0' && b[1] <= '9' &&
	      b[2] == '_' && b[3] >= '0' && b[3] <= '9' &&
	      b[4] >= '0' && b[4] <= '9' && b[5] == '_'))
		return -1;
	return (b[3] - '0') * 10 + (b[4] - '0') + 1;
}
static uint64_t repatch_entry_hash(RepatchChunkEntry *e) {
	struct stat st;
	if (!e->path || stat(e->path, &st)) return 0;
	if (e->serve_hash_ok && e->serve_hash_size == e->file_size &&
	    e->serve_hash_mtime_s == (int64_t)st.st_mtim.tv_sec &&
	    e->serve_hash_mtime_ns == st.st_mtim.tv_nsec)
		return e->serve_hash;
	uint64_t h = 1469598103934665603ULL;
	h = repatch_fnv1a64(&e->file_size, sizeof e->file_size, h);
	const int fd = open(e->path, O_RDONLY);
	if (fd < 0) return 0;
	uint64_t left = e->file_size < (16ull << 20) ? e->file_size
	                                             : (16ull << 20);
	uint64_t off = e->src_off;
	uint8_t buf[65536];
	while (left) {
		const size_t want = left < sizeof buf ? (size_t)left : sizeof buf;
		const ssize_t r = pread(fd, buf, want, (off_t)off);
		if (r <= 0) break;
		h = repatch_fnv1a64(buf, (size_t)r, h);
		off += (uint64_t)r; left -= (uint64_t)r;
	}
	close(fd);
	e->serve_hash = h; e->serve_hash_size = e->file_size;
	e->serve_hash_mtime_s = (int64_t)st.st_mtim.tv_sec;
	e->serve_hash_mtime_ns = st.st_mtim.tv_nsec;
	e->serve_hash_ok = 1;
	return h;
}
static uint64_t repatch_original_hash(const char *fs_root,
                                      repatch_fold_fn fold,
                                      RepatchChunkEntry *e) {
	uint8_t *data = 0; size_t len = 0;
	if (!repatch_rt_read_original(fs_root, fold, e, &data, &len))
		return 0;
	uint64_t h = 1469598103934665603ULL;
	const uint64_t sz = e->orig_size;
	h = repatch_fnv1a64(&sz, sizeof sz, h);
	h = repatch_fnv1a64(data, len < (16u << 20) ? len : (16u << 20), h);
	free(data);
	return h;
}
/* Sekali per entri per ENTER dressing + tiap keputusan berubah
 * di dalam dressing yang sama. decision: 0 original, >0 mod+1,
 * <0 delta. */
static void repatch_dressing_part_log(RepatchChunkEntry *e, int dressing,
                                      int decision, const char *serve,
                                      const char *winner, const char *why,
                                      uint64_t hash) {
	if (!dressing) return;
	const int enter = __atomic_load_n(&repatch_ctx_enter_n,
	                                  __ATOMIC_RELAXED);
	if (e->dressing_logged_enter == enter &&
	    e->dressing_logged_decision == decision)
		return;
	e->dressing_logged_enter = enter;
	e->dressing_logged_decision = decision;
	const int slot = repatch_costume_slot_of(e->internal);
	char slot_s[16] = "-";
	if (slot > 0) snprintf(slot_s, sizeof slot_s, "C%d", slot);
	fprintf(stderr,
	        "repatch dressing-part: enter#%d part=%s slot=%s path=%s "
	        "serve=%s winner=%s why=%s hash=fnv1a64:%016llx\n",
	        enter, repatch_part_of(e->internal), slot_s, e->internal,
	        serve, winner, why, (unsigned long long)hash);
}
static inline int repatch_chunk_overlay(const char *fs_root, repatch_fold_fn fold, int chunk, int src_mod,
                                        uint64_t read_off, void *buf, size_t n_read) {
	if (chunk < 0 || !n_read || !buf) return 0;
	repatch_check_dir_changed(fs_root);   /* v142 live reload */
	repatch_chunk_ensure(fs_root, fold);
	/* v142: hold the chunk lock for the whole serve so a live-reload
	 * rebuild (repatch_chunk_reset) can never free entries mid-read */
	pthread_mutex_lock(&repatch_chunk_lock);
	repatch_in_overlay = 1;
	RepatchChunkEntry *entries = repatch_chunk_entries; const int n = repatch_chunk_n;
	if (!n) { repatch_in_overlay = 0; pthread_mutex_unlock(&repatch_chunk_lock); return 0; }
	const uint64_t read_end = read_off + n_read;
	/* v149: Ui/net_lobby.cat read TIDAK membuka panel (file itu ter-preload saat Shinobi Dojo dibuka, bug Nelliel). Panel mode Free Battle hanya dari sceNetCheckDialogInit saat menu Nirkabel dipilih. */
	/* v120: a read overlapping a signal entry range enters/leaves dressing_room before any
	 * entry in this same read is served. Enter wins a (not expected) mixed read. */
	if (repatch_ctx_watch_n) {
		const RepatchCtxWatch *hit_enter = 0, *hit_leave = 0;
		for (int i = 0; i < repatch_ctx_watch_n; i++) {
			const RepatchCtxWatch *w = &repatch_ctx_watch[i];
			if (w->chunk < chunk) continue;
			if (w->chunk > chunk || w->off >= read_end) break;
			if (w->off + w->size <= read_off) continue;
			if (w->enter) { if (!hit_enter) hit_enter = w; }
			else if (!hit_leave) hit_leave = w;
		}
		const RepatchCtxWatch *hit = hit_enter ? hit_enter : hit_leave;
		if (hit) {
			int seq = __atomic_add_fetch(&repatch_ctx_seq, 1, __ATOMIC_RELAXED);
			int was = __atomic_exchange_n(&repatch_ctx_dressing, hit->enter ? 1 : 0, __ATOMIC_ACQ_REL);
			if (hit->enter && !was) {
				__atomic_store_n(&repatch_ctx_orig_served, 0, __ATOMIC_RELAXED);
				__atomic_store_n(&repatch_ctx_mod_served, 0, __ATOMIC_RELAXED);
				fprintf(stderr, "repatch context: dressing_room ENTER via %s seq=%d enter#%d served-reset=0 (dressing-part per entri menyusul)\n",
				        hit->name, seq, __atomic_add_fetch(&repatch_ctx_enter_n, 1, __ATOMIC_RELAXED));
			} else if (!hit->enter && was) {
				const int orig = __atomic_load_n(&repatch_ctx_orig_served, __ATOMIC_RELAXED);
				const int mod = __atomic_load_n(&repatch_ctx_mod_served, __ATOMIC_RELAXED);
				fprintf(stderr, "repatch context: dressing_room EXIT via %s seq=%d exit#%d orig_served=%d mod_served=%d served=%d%s\n",
				        hit->name, seq, __atomic_add_fetch(&repatch_ctx_exit_n, 1, __ATOMIC_RELAXED),
				        orig, mod, orig + mod,
				        orig + mod == 0 ? " (nol dressing-part ter-serve ENTER ini)" : "");
			}
		}
	}
	/* entries are sorted by (chunk, off): scan back from the last starting before read_end, stopping
	 * when no earlier entry in this chunk can reach read_off (max_end) */
	int lo = 0, hi = n;
	while (lo < hi) { const int mid = (lo + hi) / 2;
		if (entries[mid].chunk < chunk || (entries[mid].chunk == chunk && entries[mid].off < read_end)) lo = mid + 1; else hi = mid; }
	RepatchChunkEntry *hits[64]; int n_hits = 0;
	RepatchChunkEntry **big = 0;
	for (int i = lo - 1; i >= 0 && entries[i].chunk == chunk && entries[i].max_end > read_off; i--) {
		RepatchChunkEntry *e = &entries[i];
		if (e->off + e->size <= read_off || e->mod > src_mod) continue;
		if (n_hits < 64) hits[n_hits++] = e;
		else {
			if (!big) { big = malloc((size_t)n * sizeof *big); if (!big) break;
				memcpy(big, hits, sizeof hits); }
			big[n_hits++] = e;
		}
	}
	RepatchChunkEntry **list = big ? big : hits;
	/* lowest priority first, so the highest-priority mod's bytes land last in any overlap */
	for (int i = 1; i < n_hits; i++) {
		RepatchChunkEntry *e = list[i]; int j = i - 1;
		while (j >= 0 && list[j]->mod < e->mod) { list[j + 1] = list[j]; j--; }
		list[j + 1] = e;
	}
	int applied = 0;
	/* v122: hits may hold several candidates of one slot (same chunk+index, priority order in
	 * the map). Each slot is served once: highest-priority candidate whose mod is live-ON and
	 * whose file fits the slot, unless dressing (v121) or the body choice (v122) says original;
	 * no candidate on = original. list is lowest-priority first, so distinct overlapping slots
	 * still land highest-priority last. */
	for (int i = 0; i < n_hits; i++) {
		RepatchChunkEntry *rep = list[i];   /* representative: highest-priority candidate of the slot */
		for (int k = 0; k < n_hits; k++)
			if (list[k]->chunk == rep->chunk && list[k]->index == rep->index && list[k]->mod < rep->mod) rep = list[k];
		if (list[i] != rep) continue;   /* slot handled at its representative */
		RepatchChunkEntry *e = rep;
		const uint64_t from = e->off > read_off ? e->off : read_off;
		const uint64_t to = e->off + e->size < read_end ? e->off + e->size : read_end;
		if (to <= from) continue;
		const size_t len = (size_t)(to - from);
		uint8_t *tmp = malloc(len); if (!tmp) continue;
		const RepatchSet *mods = repatch_mods(fs_root);
		RepatchChunkEntry *sel = 0;
		for (int k = 0; k < n_hits; k++) {
			RepatchChunkEntry *c = list[k];
			if (c->chunk != e->chunk || c->index != e->index) continue;
			if (c->delta_synth) continue;   /* v182: slot marker, not a file winner */
			if (sel && c->mod >= sel->mod) continue;
			if (c->dynamic) {   /* Free Battle: the file may not exist yet / may have changed */
				struct stat st;
				if (!c->path || stat(c->path, &st) || !S_ISREG(st.st_mode)
				    || st.st_size < 0) continue;
				if ((uint64_t)st.st_size > c->size) {
					/* v194: file>slot di-log sekali per entry */
					if (!__atomic_exchange_n(&c->slot_skip_logged, 1, __ATOMIC_RELAXED))
						fprintf(stderr, "repatch serve: skip %s dari mod \"%s\" file=%llu > slot=%llu (dinamis tumbuh sesudah build; tidak terpotong, kandidat lain/original diserve)\n",
						        c->internal, mods->name[c->mod],
						        (unsigned long long)st.st_size,
						        (unsigned long long)c->size);
						{ char extra[512], src[128];
						  snprintf(extra, sizeof extra, "chunk=%d index=%d file=%llu slot=%llu why=file-over-slot-dynamic",
						           c->chunk, c->index, (unsigned long long)st.st_size, (unsigned long long)c->size);
						  fulllog_miss("chunk-entry", c->internal, repatch_fl_source(mods->name[c->mod], c->src_off != 0, src, sizeof src), extra); }
					continue;
				}
				__atomic_store_n(&c->file_size, (uint64_t)st.st_size, __ATOMIC_RELAXED);
				c->dyn_ino = (uint64_t)st.st_ino;
				c->dyn_mtime_s = (int64_t)st.st_mtim.tv_sec;
				c->dyn_mtime_ns = st.st_mtim.tv_nsec;
			}
			if (c->file_size > c->size) {   /* larger than the slot: never truncated */
				if (!__atomic_exchange_n(&c->slot_skip_logged, 1, __ATOMIC_RELAXED))
					fprintf(stderr, "repatch serve: skip %s dari mod \"%s\" file=%llu > slot=%llu (file berubah sesudah build; tidak terpotong, kandidat lain/original diserve)\n",
					        c->internal, mods->name[c->mod],
					        (unsigned long long)c->file_size,
					        (unsigned long long)c->size);
					{ char extra[512], src[128];
					  snprintf(extra, sizeof extra, "chunk=%d index=%d file=%llu slot=%llu why=file-over-slot",
					           c->chunk, c->index, (unsigned long long)c->file_size, (unsigned long long)c->size);
					  fulllog_miss("chunk-entry", c->internal, repatch_fl_source(mods->name[c->mod], c->src_off != 0, src, sizeof src), extra); }
				continue;
			}
			if (!repatch_mod_enabled(fs_root, c->mod, mods->name[c->mod])) continue;
		if (c->dynamic && !repatch_fb_snapshot_matches(fs_root)) {
			static int said153;
			if (__atomic_fetch_add(&said153, 1, __ATOMIC_RELAXED) < 16) {
				fprintf(stderr, "freebattle serve: %s skipped, %s; original/manual mission bytes (v153/v175 snapshot Mulai)\n", c->internal,
					        fb_session_active() ? "freebattle.json tidak cocok snapshot Mulai" : "no Mulai session");
				char extra[512], src[128];
				snprintf(extra, sizeof extra, "chunk=%d index=%d why=freebattle-snapshot-mismatch", c->chunk, c->index);
				fulllog_miss("chunk-entry", c->internal, repatch_fl_source(mods->name[c->mod], 0, src, sizeof src), extra);
			}
			continue;
		}
			sel = c;
		}
		const int dressing = repatch_ctx_watch_n && __atomic_load_n(&repatch_ctx_dressing, __ATOMIC_ACQUIRE);
		int bn = 0, bt = 1; repatch_body_values(&bn, &bt);
		const int yoruichi_body = repatch_yoruichi_body;
		const int ryofu_dress = sel && repatch_is_ryofu_dress(sel->internal);
		/* Gate daleman _06 (komentar repatch_yoruichi_daleman_decide):
		 * dummy mod Yoruichi hanya untuk konteks pl31+body Yoruichi,
		 * karakter style6 lain original. Log dedupe per keputusan+
		 * konteks-pl31/bukan supaya log HP membuktikan engage dan
		 * membedakan cache descriptor guest. */
		const int daleman_ctx = repatch_daleman_context_pl();
		const int daleman = sel ? repatch_yoruichi_daleman_decide(
			mods->name[sel->mod], sel->internal,
			daleman_ctx, yoruichi_body) : -1;
		if (daleman >= 0) {
			static unsigned daleman_logged[2][2];
			const int bucket = daleman_ctx == 31;
			if (__atomic_fetch_add(&daleman_logged[daleman][bucket], 1,
			                       __ATOMIC_RELAXED) < 8)
				fprintf(stderr, "repatch daleman-gate: %s konteks pl%d body=%s -> %s (dummy _06 hanya Ryofu/Yoruichi, style6 lain original; paket wajib Yoruichi ber-dummy)\n",
				        sel->internal, daleman_ctx,
				        yoruichi_body ? "Yoruichi" : "Ryofu",
				        daleman ? "dummy mod" : "original");
		}
		const char *why = "mod on";
		int serve_original = 0;
		if (!sel) { serve_original = 1; why = "mod off / no enabled candidate"; }
		else if (daleman == 0) { serve_original = 1; why = "daleman _06 bukan konteks Ryofu/Yoruichi"; }
		else if (daleman == 1) why = "daleman _06 dummy Ryofu/Yoruichi";
		else if (ryofu_dress && !yoruichi_body) { serve_original = 1; why = "body Ryofu/Yoruichi=Ryofu"; }
		else if (dressing && sel->ctx_original && !ryofu_dress) { serve_original = 1; why = "dressing_room"; }
		else if (sel->body_class == 1 && !bn) { serve_original = 1; why = "body normal=Ikaruga"; }
		else if (sel->body_class == 2 && !bt) { serve_original = 1; why = "body transform=Ikaruga"; }
		else if (sel->body_class == 1) why = "body normal=Miyabi";
		else if (ryofu_dress) why = "body Ryofu/Yoruichi=Yoruichi";
		else if (sel->body_class == 2) why = "body transform=Miyabi";
		const int seq = (e->ctx_original || e->body_class)
			? __atomic_add_fetch(&repatch_ctx_seq, 1, __ATOMIC_RELAXED) : 0;

		/* v182 delta runtime_patch: winner chosen above first; kaos only
		 * when no enabled mod above it won this path (Miyabi/sweater above
		 * the kaos keep their CAT whole) and not dressing/body original;
		 * Break Off retags whatever won (kaos result included). Any
		 * transform failure serves the untransformed bytes + log. */
		{
			int shirt_elig = 0, break_elig = 0;
			for (int k = 0; k < n_hits; k++) {
				RepatchChunkEntry *c = list[k];
				if (c->chunk == e->chunk && c->index == e->index && c->delta_synth) {
					shirt_elig |= c->shirt_eligible;
					break_elig |= c->break_eligible;
				}
			}
			/* v192/v195 defense: Ninja/01 tidak pernah di-retag;
			 * Uniform/FreeCos/01 (Hanzo 2/School Bloomers) di-retag
			 * kecuali pemenang yang diserve CAT ruled Miyabi
			 * (body_class, bukan serve_original) -- bawaan dia utuh,
			 * karakter lain pakai Hanzo 2 ikut Break Off. */
			{
				int is_h01 = 0, shirt_ex01 = 0, break_ex01 = 0;
				const int miyabi_winner = sel && sel->body_class && !serve_original
				    && (!strncasecmp(e->internal, "Model/Costume/Uniform/01", 24)
				        || !strncasecmp(e->internal, "Model/Costume/FreeCos/01", 24));
				if (break_elig && ((repatch_rt_costume_path(e->internal, &is_h01,
				                                          &shirt_ex01, &break_ex01)
				    && break_ex01) || miyabi_winner)) {
					break_elig = 0;
					static int said_break_skip01;
					const int nskip = __atomic_add_fetch(&said_break_skip01, 1,
					                                     __ATOMIC_RELAXED);
					if (nskip <= 16)
						fprintf(stderr, "repatch runtime_patch: Break Off skip-01 %s (bawaan Miyabi/Ikaruga, tidak ditimpa) counter=%d\n",
						        e->internal, nskip);
				}
			}
			const int shirt_on = shirt_elig && repatch_rt_shirt_mod >= 0
				&& repatch_mod_enabled(fs_root, repatch_rt_shirt_mod, mods->name[repatch_rt_shirt_mod]);
			const int break_on = break_elig && repatch_rt_break_mod >= 0
				&& repatch_mod_enabled(fs_root, repatch_rt_break_mod, mods->name[repatch_rt_break_mod]);
			const int do_shirt = shirt_on && !serve_original
				&& (!sel || sel->mod > repatch_rt_shirt_mod);
			const int do_break = break_on;
			if (do_shirt || do_break) {
				const int sel_mod_key = sel ? sel->mod : -1;
				/* winner identity for the cache: dynamic fields, else stat
				 * (an in-place edited winner file must not serve stale) */
				uint64_t sel_ino = sel ? sel->dyn_ino : 0;
				int64_t sel_mtime_s = sel ? sel->dyn_mtime_s : 0;
				long sel_mtime_ns = sel ? sel->dyn_mtime_ns : 0;
				if (sel && !sel->dynamic) {
					struct stat st;
					if (!stat(sel->path, &st)) {
						sel_ino = (uint64_t)st.st_ino;
						sel_mtime_s = (int64_t)st.st_mtim.tv_sec;
						sel_mtime_ns = st.st_mtim.tv_nsec;
					}
				}
				const int cache_hit = repatch_rt_cache.data
					&& repatch_rt_cache.chunk == e->chunk && repatch_rt_cache.index == e->index
					&& repatch_rt_cache.sel_mod == sel_mod_key
					&& repatch_rt_cache.serve_original == serve_original
					&& repatch_rt_cache.shirt == do_shirt && repatch_rt_cache.brk == do_break
					&& repatch_rt_cache.shirt_mod == repatch_rt_shirt_mod
					&& repatch_rt_cache.break_mod == repatch_rt_break_mod
					&& repatch_rt_cache.sel_size == (sel ? sel->file_size : 0)
					&& repatch_rt_cache.sel_src_off == (sel ? sel->src_off : 0)
					&& repatch_rt_cache.dyn_ino == sel_ino
					&& repatch_rt_cache.dyn_mtime_s == sel_mtime_s
					&& repatch_rt_cache.dyn_mtime_ns == sel_mtime_ns;
				int delta_done = cache_hit;
				if (!cache_hit) {
					uint8_t *base = 0; size_t base_len = 0;
					const int base_ok = (do_shirt || serve_original || !sel)
						? repatch_rt_read_original(fs_root, fold, e, &base, &base_len)
						: repatch_rt_read_winner(sel, &base, &base_len);
					if (!base_ok) {
						static int said_rt_base;
						if (__atomic_fetch_add(&said_rt_base, 1, __ATOMIC_RELAXED) < 16)
							fprintf(stderr, "repatch runtime_patch: %s base bytes unreadable: plain serve fallback\n", e->internal);
					} else {
						int shirt_failed = 0, break_failed = 0;
						if (do_shirt) {
							int is_h = 0, excluded = 0, break_excluded = 0;
							repatch_rt_costume_path(e->internal, &is_h, &excluded,
							                        &break_excluded);
							uint8_t *outb = 0; size_t out_len = 0; const char *why = "?";
							if (repatch_rt_shirt(base, base_len,
							                     repatch_rt_donor[is_h ? 0 : 1],
							                     repatch_rt_donor_len[is_h ? 0 : 1],
							                     repatch_rt_payload, repatch_rt_payload_len,
							                     is_h, &outb, &out_len, &why)
							    && out_len <= e->size) {
								free(base); base = outb; base_len = out_len;
							} else {
								free(outb); shirt_failed = 1;
								fprintf(stderr, "repatch runtime_patch: kaos synthesis %s failed (%s%s): original bytes served, no crash\n",
								        e->internal, why,
								        out_len > e->size ? ", result over slot" : "");
							}
						}
						if (do_break) {
							uint8_t *outb = 0; size_t out_len = 0; const char *why = "?";
							if (repatch_rt_breakoff(base, base_len, &outb, &out_len, &why)
							    && out_len <= e->size) {
								free(base); base = outb; base_len = out_len;
							} else {
								free(outb); break_failed = 1;
								fprintf(stderr, "repatch runtime_patch: Break Off retag %s failed (%s%s): untransformed bytes served, no crash\n",
								        e->internal, why,
								        out_len > e->size ? ", result over slot" : "");
							}
						}
						free(repatch_rt_cache.data);
						repatch_rt_cache.chunk = e->chunk; repatch_rt_cache.index = e->index;
						repatch_rt_cache.sel_mod = sel_mod_key;
						repatch_rt_cache.serve_original = serve_original;
						repatch_rt_cache.shirt = do_shirt; repatch_rt_cache.brk = do_break;
						repatch_rt_cache.shirt_mod = repatch_rt_shirt_mod;
						repatch_rt_cache.break_mod = repatch_rt_break_mod;
						repatch_rt_cache.sel_size = sel ? sel->file_size : 0;
						repatch_rt_cache.sel_src_off = sel ? sel->src_off : 0;
						repatch_rt_cache.dyn_ino = sel_ino;
						repatch_rt_cache.dyn_mtime_s = sel_mtime_s;
						repatch_rt_cache.dyn_mtime_ns = sel_mtime_ns;
						repatch_rt_cache.data = base; repatch_rt_cache.len = base_len;
						repatch_rt_cache.shirt_failed = shirt_failed;
						repatch_rt_cache.break_failed = break_failed;
						delta_done = 1;
					}
				}
				if (delta_done) {
					memset(tmp, 0, len);
					const uint64_t in_entry = from - e->off;
					if (in_entry < repatch_rt_cache.len) {
						size_t avail = repatch_rt_cache.len - (size_t)in_entry;
						memcpy(tmp, repatch_rt_cache.data + in_entry, avail < len ? avail : len);
					}
					memcpy((uint8_t *)buf + (from - read_off), tmp, len);
					applied++;
					{ char extra[768], src[128];
					  snprintf(extra, sizeof extra, "chunk=%d index=%d slot=%llu why=%s delta=%s%s%s",
					           e->chunk, e->index, (unsigned long long)e->size, why,
					           do_shirt ? "kaos" : "", do_shirt && do_break ? "+" : "", do_break ? "breakoff" : "");
					  fulllog_serve("chunk-entry", e->internal,
					                sel && !serve_original ? repatch_fl_source(mods->name[sel->mod], sel->src_off != 0, src, sizeof src) : "original",
					                repatch_rt_cache.len, len, extra); }
					if (sel && !serve_original)
						repatch_yoruichi_gate_note(
							mods->name[sel->mod],
							e->internal, 1,
							sel->file_size);
					const int code = do_shirt | do_break << 1
						| repatch_rt_cache.shirt_failed << 2
						| repatch_rt_cache.break_failed << 3
						| serve_original << 4 | (sel_mod_key + 1) << 5;
					{
						const int changed =
							__atomic_exchange_n(&e->last_delta, code, __ATOMIC_RELAXED) != code;
						const int dress_log = dressing &&
							(e->dressing_logged_enter !=
							     __atomic_load_n(&repatch_ctx_enter_n, __ATOMIC_RELAXED) ||
							 e->dressing_logged_decision != -1 - code);
						uint64_t dh = 0;
						if (changed || dress_log) {
							dh = 1469598103934665603ULL;
							const uint64_t dsz = repatch_rt_cache.len;
							dh = repatch_fnv1a64(&dsz, sizeof dsz, dh);
							dh = repatch_fnv1a64(repatch_rt_cache.data,
							                     repatch_rt_cache.len < (16u << 20)
							                         ? repatch_rt_cache.len : (16u << 20), dh);
						}
						if (dressing)
							__atomic_add_fetch(&repatch_ctx_mod_served, 1, __ATOMIC_RELAXED);
						repatch_dressing_part_log(
							e, dressing, -1 - code,
							do_shirt ? "kaos-runtime" : "breakoff-runtime",
							sel ? mods->name[sel->mod] : "original",
							why, dh);
						if (changed)
							fprintf(stderr, "repatch runtime_patch: %s <- %s%s%s winner=%s (%s) size=%zu slot=%llu seq=%d part=%s slot-c=%d hash=fnv1a64:%016llx\n",
							        e->internal,
							        do_shirt ? (repatch_rt_cache.shirt_failed ? "kaos FAILED->original" : "kaos SUGOI DEKAI") : "",
							        do_shirt && do_break ? " + " : "",
							        do_break ? (repatch_rt_cache.break_failed ? "Break Off FAILED" : "Break Off") : "",
							        sel ? mods->name[sel->mod] : "original", why,
							        repatch_rt_cache.len, (unsigned long long)e->size, seq,
							        repatch_part_of(e->internal),
							        repatch_costume_slot_of(e->internal),
							        (unsigned long long)dh);
					}
					free(tmp);
					continue;
				}
			}
		}

		if (serve_original) {
			/* original bytes zero-padded to the slot (v120 mechanism). Failure falls through
			 * to the selected mod's bytes when there is one (never zeros as a CAT); with no
			 * candidate on and no original readable, the host bytes stay as read. */
			memset(tmp, 0, len);
			const uint64_t in_entry = from - e->off;
			size_t want_orig = 0;
			if (in_entry < e->orig_size) {
				uint64_t avail = e->orig_size - in_entry;
				want_orig = avail < len ? (size_t)avail : len;
			}
			size_t got_orig = 0;
			int ofd = -1;
			if (want_orig) {
				ofd = repatch_orig_tpk_fd(fs_root, fold, e->chunk);
				if (ofd >= 0) while (got_orig < want_orig) {
					const ssize_t r = pread(ofd, tmp + got_orig, want_orig - got_orig,
					                        (off_t)(e->orig_off + in_entry + got_orig));
					if (r <= 0) break;
					got_orig += (size_t)r;
				}
			}
			if (got_orig == want_orig) {
				memcpy((uint8_t *)buf + (from - read_off), tmp, len);
				applied++;
				{ char extra[768];
				  snprintf(extra, sizeof extra, "chunk=%d index=%d slot=%llu orig_size=%llu why=%s",
				           e->chunk, e->index, (unsigned long long)e->size,
				           (unsigned long long)e->orig_size, why);
				  fulllog_serve("chunk-entry", e->internal, "original", e->orig_size, len, extra); }
				if (dressing)
					__atomic_add_fetch(&repatch_ctx_orig_served, 1, __ATOMIC_RELAXED);
				{
					const int changed =
						__atomic_exchange_n(&e->last_decision, 0, __ATOMIC_RELAXED) != 0;
					const int dress_log = dressing &&
						(e->dressing_logged_enter !=
						     __atomic_load_n(&repatch_ctx_enter_n, __ATOMIC_RELAXED) ||
						 e->dressing_logged_decision != 0);
					const uint64_t oh = (changed || dress_log)
						? repatch_original_hash(fs_root, fold, e) : 0;
					repatch_dressing_part_log(e, dressing, 0, "original",
					                          "original", why, oh);
					if (changed)
						fprintf(stderr, "repatch serve: %s <- original (%s, orig %llu padded to %llu) seq=%d part=%s slot-c=%d hash=fnv1a64:%016llx\n",
						        e->internal, why, (unsigned long long)e->orig_size,
						        (unsigned long long)e->size, seq,
						        repatch_part_of(e->internal),
						        repatch_costume_slot_of(e->internal),
						        (unsigned long long)oh);
				}
				if (dressing && sel && sel->ctx_original
				    && !__atomic_exchange_n(&sel->ctx_logged, 1, __ATOMIC_RELAXED))
					fprintf(stderr, "repatch context: dressing_room serving original %s (orig %llu padded to %llu) seq=%d\n",
					        sel->internal, (unsigned long long)sel->orig_size,
					        (unsigned long long)sel->size, seq);
				free(tmp); continue;
			}
			if (!__atomic_exchange_n(&e->ctx_warned, 1, __ATOMIC_RELAXED))
				fprintf(stderr, "repatch serve: original %s could not be read (%zu/%zu bytes)%s\n",
				        e->internal, got_orig, want_orig, sel ? ": mod bytes served" : ": host bytes kept");
				{ char extra[512];
				  snprintf(extra, sizeof extra, "chunk=%d index=%d got=%zu want=%zu why=original-unreadable fallback=%s",
				           e->chunk, e->index, got_orig, want_orig, sel ? "mod" : "host-bytes");
				  fulllog_miss("chunk-entry", e->internal, "original", extra); }
			if (!sel) { free(tmp); continue; }
			why = "original unreadable, mod fallback";
		}
		/* selected mod's bytes, zero-padded past its own file size up to the slot */
		memset(tmp, 0, len);
		const uint64_t in_entry = from - sel->off;
		size_t want_mod = 0;
		if (in_entry < sel->file_size) {
			uint64_t avail = sel->file_size - in_entry;
			want_mod = avail < len ? (size_t)avail : len;
		}
		/* Free Battle dynamic: fresh open per serve (the panel replaces the
		 * file by rename; a cached fd would keep serving the old choice) */
		int fd = sel->dynamic ? open(sel->path, O_RDONLY)
		                      : __atomic_load_n(&sel->fd, __ATOMIC_ACQUIRE);
		if (fd < 0 && !sel->dynamic) {
			fd = open(sel->path, O_RDONLY);
			if (fd >= 0) {
				int want = -1;
				if (!__atomic_compare_exchange_n(&sel->fd, &want, fd, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
					close(fd); fd = want;
				}
			}
		}
		size_t got = 0;
		if (fd >= 0) while (got < want_mod) {
			const ssize_t r = pread(fd, tmp + got, want_mod - got, (off_t)(sel->src_off + in_entry + got));   /* v168 patch src_off */
			if (r <= 0) break;
			got += (size_t)r;
		}
		if (sel->dynamic && fd >= 0) close(fd);
		if (got == want_mod) {
			memcpy((uint8_t *)buf + (from - read_off), tmp, len);
			applied++;
			{ char extra[1500], qq[1000], src[128];
			  snprintf(extra, sizeof extra, "chunk=%d index=%d slot=%llu src_off=%llu dynamic=%d why=%s host=\"%s\"",
			           e->chunk, e->index, (unsigned long long)e->size,
			           (unsigned long long)sel->src_off, sel->dynamic, why,
			           fulllog_hostq(sel->path, qq, sizeof qq));
			  fulllog_serve("chunk-entry", e->internal,
			                repatch_fl_source(mods->name[sel->mod], sel->src_off != 0, src, sizeof src),
			                sel->file_size, len, extra); }
			/* pemenang per-entry yang benar-benar ter-serve
			 * (sel = kandidat ON prioritas tertinggi): gate
			 * Yoruichi khusus effect/pl31.cat + pl31_anim */
			repatch_yoruichi_gate_note(mods->name[sel->mod],
			                           e->internal, 1,
			                           sel->file_size);
			if (dressing)
				__atomic_add_fetch(&repatch_ctx_mod_served, 1, __ATOMIC_RELAXED);
			{
				const int changed =
					__atomic_exchange_n(&e->last_decision, sel->mod + 1, __ATOMIC_RELAXED) != sel->mod + 1;
				const uint64_t mh = (changed || dressing)
					? repatch_entry_hash(sel) : 0;
				repatch_dressing_part_log(e, dressing, sel->mod + 1, "mod",
				                          mods->name[sel->mod], why, mh);
				if (changed)
					fprintf(stderr, "repatch serve: %s <- mod \"%s\" (%s) file=%llu slot=%llu seq=%d part=%s slot-c=%d hash=fnv1a64:%016llx src=%s\n",
					        e->internal, mods->name[sel->mod], why,
					        (unsigned long long)sel->file_size,
					        (unsigned long long)sel->size, seq,
					        repatch_part_of(e->internal),
					        repatch_costume_slot_of(e->internal),
					        (unsigned long long)mh, sel->path);
			}
			if (!__atomic_exchange_n(&sel->hit_logged, 1, __ATOMIC_RELAXED))
				fprintf(stderr, "repatch chunk: overlaying %s (Chunk%02d+%llu) from %s, first read %llu+%zu\n",
				        sel->internal, sel->chunk, (unsigned long long)sel->off, sel->path,
				        (unsigned long long)read_off, n_read);
			if (sel->dynamic && (sel->dyn_ino != sel->dyn_last_ino
			    || sel->dyn_mtime_s != sel->dyn_last_mtime_s
			    || sel->dyn_mtime_ns != sel->dyn_last_mtime_ns)) {
				sel->dyn_last_ino = sel->dyn_ino;
				sel->dyn_last_mtime_s = sel->dyn_mtime_s;
				sel->dyn_last_mtime_ns = sel->dyn_mtime_ns;
				fprintf(stderr, "freebattle serve: %s <- mod \"005-freebattle\" (dynamic file refreshed, %llu bytes; Mulai session generation uses panel choice, v153)\n",
				        sel->internal, (unsigned long long)sel->file_size);
			}
		} else {
			if (!__atomic_exchange_n(&sel->warned, 1, __ATOMIC_RELAXED))
			fprintf(stderr, "repatch chunk: %s from %s could not be read (%zu/%zu bytes): original Chunk bytes kept\n",
			        sel->internal, sel->path, got, want_mod);
			char extra[1500], qq[1000], src[128];
			snprintf(extra, sizeof extra, "chunk=%d index=%d got=%zu want=%zu why=mod-unreadable host=\"%s\"",
			         e->chunk, e->index, got, want_mod, fulllog_hostq(sel->path, qq, sizeof qq));
			fulllog_miss("chunk-entry", sel->internal,
			             repatch_fl_source(mods->name[sel->mod], sel->src_off != 0, src, sizeof src), extra);
		}
		free(tmp);
	}
	free(big);
	repatch_in_overlay = 0;
	pthread_mutex_unlock(&repatch_chunk_lock);
	return applied;
}

/* ---- v119: larger-than-entry virtual Chunk overlay ----
 * A mod entry whose size differs from the original lives at a virtual-append offset past the
 * .tpk's real end. The ChunkXX.bin table the game reads is patched (size+offset fields) to
 * point at it, .tpk reads there are filled from the mod file even past host EOF, and stat /
 * lseek-END report the virtual size. Same-size entries keep the v118 in-place path. */
static inline int repatch_chunk_bin_of_path(const char *fs_root, const char *host_path, repatch_fold_fn fold, int *src_mod) {
	char tmp[1200]; const size_t l = strlen(host_path);
	if (l >= sizeof tmp - 1) return -1;
	memcpy(tmp, host_path, l + 1);
	if (l < 4 || strcasecmp(tmp + l - 4, ".bin")) return -1;
	memcpy(tmp + l - 4, ".tpk", 5);
	return repatch_chunk_of_path(fs_root, tmp, fold, src_mod);
}
static void repatch_wr64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
/* patch ChunkXX.bin bytes just read: entry size/offset fields for virtual entries */
static inline int repatch_chunk_bin_overlay(const char *fs_root, repatch_fold_fn fold, int chunk, int src_mod,
                                            uint64_t read_off, void *buf, size_t n_read) {
	if (chunk < 0 || !n_read || !buf) return 0;
	repatch_check_dir_changed(fs_root);
	repatch_chunk_ensure(fs_root, fold);
	pthread_mutex_lock(&repatch_chunk_lock);
	int applied = 0;
	for (int i = 0; i < repatch_chunk_n; i++) {
		RepatchChunkEntry *e = &repatch_chunk_entries[i];
		if (e->chunk != chunk || e->mod > src_mod || e->size == e->orig_size) continue;
		uint8_t field[16]; repatch_wr64(field, e->size); repatch_wr64(field + 8, e->off);
		const uint64_t fo = 16 + (uint64_t)e->index * 16;
		const uint64_t from = fo > read_off ? fo : read_off;
		const uint64_t to = fo + 16 < read_off + n_read ? fo + 16 : read_off + n_read;
		if (to > from) { memcpy((uint8_t *)buf + (from - read_off), field + (from - fo), (size_t)(to - from)); applied++;
			char extra[512], src[128]; const RepatchSet *mods = repatch_mods(fs_root);
			snprintf(extra, sizeof extra, "chunk=%d index=%d off=%llu orig_size=%llu why=virtual-entry-table",
			         e->chunk, e->index, (unsigned long long)e->off, (unsigned long long)e->orig_size);
			fulllog_serve("chunk-bin-entry", e->internal,
			              e->mod < mods->n ? repatch_fl_source(mods->name[e->mod], e->src_off != 0, src, sizeof src) : "original",
			              e->size, (uint64_t)(to - from), extra); }
	}
	pthread_mutex_unlock(&repatch_chunk_lock);
	return applied;
}
/* virtual .tpk size (real size extended by appended entries), or 0 when none */
static inline uint64_t repatch_chunk_virtual_size(const char *fs_root, repatch_fold_fn fold, int chunk, int src_mod, uint64_t real_size) {
	if (chunk < 0) return 0;
	repatch_check_dir_changed(fs_root);
	repatch_chunk_ensure(fs_root, fold);
	pthread_mutex_lock(&repatch_chunk_lock);
	uint64_t end = real_size;
	for (int i = 0; i < repatch_chunk_n; i++) {
		RepatchChunkEntry *e = &repatch_chunk_entries[i];
		if (e->chunk == chunk && e->mod <= src_mod && e->off + e->size > end) end = e->off + e->size;
	}
	pthread_mutex_unlock(&repatch_chunk_lock);
	return end > real_size ? end : 0;
}
/* fill buf[have..want) of a .tpk read at read_off from virtual entries past host EOF;
 * returns the new byte count (have when nothing virtual covers the gap) */
static inline size_t repatch_chunk_fill(const char *fs_root, repatch_fold_fn fold, int chunk, int src_mod,
                                        uint64_t read_off, void *buf, size_t have, size_t want) {
	if (chunk < 0 || have >= want) return have;
	/* zero the gap first (alignment padding between appended entries reads as zeros),
	 * then overlay entry bytes over the whole requested range */
	memset((uint8_t *)buf + have, 0, want - have);
	repatch_chunk_overlay(fs_root, fold, chunk, src_mod, read_off, buf, want);
	/* only extend when a virtual entry actually covers part of the gap */
	repatch_chunk_ensure(fs_root, fold);
	pthread_mutex_lock(&repatch_chunk_lock);
	for (int i = 0; i < repatch_chunk_n; i++) {
		RepatchChunkEntry *e = &repatch_chunk_entries[i];
		if (e->chunk != chunk || e->mod > src_mod || e->size == e->orig_size) continue;
		if (e->off < read_off + want && e->off + e->size > read_off + have) {
			const uint64_t end = e->off + e->size < read_off + want ? e->off + e->size : read_off + want;
			pthread_mutex_unlock(&repatch_chunk_lock);
			return (size_t)(end - read_off);
		}
	}
	pthread_mutex_unlock(&repatch_chunk_lock);
	return have;
}
#endif
