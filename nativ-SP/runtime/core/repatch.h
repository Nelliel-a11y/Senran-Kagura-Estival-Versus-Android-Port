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
 * tidak disentuh, berlaku juga di atas Miyabi/sweater/kaos. Slot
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
 */
#ifndef REPATCH_H
#define REPATCH_H
#include "freebattle_session.h" /* v153 session-only 005 serve */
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
	const int seq = __atomic_add_fetch(&repatch_net_lobby_seq_shared, 1, __ATOMIC_ACQ_REL);
	fprintf(stderr, "freebattle mode: wireless menu selected, net check dialog intercepted seq=%d, CPU panel signalled (v148, adhoc check skipped)\n", seq);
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
}

/* the mods, scanned once per run (repatch_reload: again, for tests) */
static RepatchSet repatch_set; static int repatch_have; static pthread_mutex_t repatch_lock = PTHREAD_MUTEX_INITIALIZER;
static void repatch_chunk_reset(void);   /* v118, below: the per-entry Chunk overlay's cache */
static inline void repatch_reload(void) { repatch_chunk_reset(); pthread_mutex_lock(&repatch_lock); repatch_have = 0; pthread_mutex_unlock(&repatch_lock); }
static int repatch_mod_last[REPATCH_MAX];   /* v122: last live on/off seen per mod index (-1 = unseen), for flip logs */
static inline const RepatchSet *repatch_mods(const char *fs_root) {
	pthread_mutex_lock(&repatch_lock);
	if (!repatch_have) {
		repatch_scan(fs_root, &repatch_set); repatch_have = 1;
		for (int i = 0; i < REPATCH_MAX; i++) repatch_mod_last[i] = -1;
		for (int i = 0; i < repatch_set.n; i++) fprintf(stderr, "repatch: mod %d/%d \"%s\" %s (priority order, its files over app0:%s; v122 live toggle via .off)\n", i + 1, repatch_set.n, repatch_set.name[i], repatch_set.on[i] ? "on" : "off", !strcmp(repatch_set.name[i], "00-update") ? ", update data layer, user mods win over it" : "");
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
typedef void (*repatch_fold_fn)(char *buf, size_t root_len);
/* v168 patch-as-overlay: indeks patch tidak pernah whole-file */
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
	if (!strncasecmp(rel, "Model/Obj/", 10) && rel[10]) return "asset-base";
	if (!strncasecmp(rel, "Model/Field/", 12) && rel[12]) return "asset-base";
	if (!strncasecmp(rel, "effect/", 7) && rel[7]) return "asset-base";
	return 0;
}
static int repatch_fb_snapshot_matches(const char *fs_root);
static inline int repatch_apply(char *buf, size_t n, const char *fs_root, repatch_fold_fn fold) {
	const size_t rl = strlen(fs_root);
	if (strncmp(buf, fs_root, rl) || strncmp(buf + rl, "/app0/", 6)) return 0;
	const char *rel = buf + rl + 6; while (*rel == '/') rel++;
	if (!*rel) return 0;
	repatch_check_dir_changed(fs_root);   /* v142 live reload */
	const RepatchSet *s = repatch_mods(fs_root);
	if (!s->n) return 0;
	const int blocked = repatch_blocked(rel);
	for (int i = 0; i < s->n; i++) {
		char p[1200]; struct stat st;
		const int w = snprintf(p, sizeof p, "%s/repatch/%s/%s", fs_root, s->name[i], rel);
		if (w < 0 || (size_t)w >= sizeof p) continue;
		if (fold) fold(p, strlen(fs_root) + 9 + strlen(s->name[i]));
		if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
		if (repatch_mod_is_state_patch(fs_root, s->name[i])) {   /* v138: old state_patch mod ignored */
			static int said138; if (__atomic_fetch_add(&said138, 1, __ATOMIC_RELAXED) < 16)
				fprintf(stderr, "repatch v138: state_patch mod \"%s\" ignored (no built-in transform/Frantic patch in APK; use a plain overlay mod), other bytes served\n", s->name[i]);
			continue;
		}
		if (!repatch_mod_enabled(fs_root, i, s->name[i])) continue;   /* v122: live off = skipped, next mod wins */
		if (!strcmp(s->name[i], "005-freebattle") && !repatch_fb_snapshot_matches(fs_root)) continue; /* v175 snapshot Mulai saja; manual/mismatch original */
		if (!strcmp(s->name[i], "00-update") && repatch_is_index_rel(rel)) {
			static int said_idx; if (__atomic_fetch_add(&said_idx, 1, __ATOMIC_RELAXED) < 16)
				fprintf(stderr, "repatch patch-as-overlay: 00-update %s not served whole-file (base filename.bin/Chunk stay effective, patch entries overlay base slots)\n", rel);
			continue;
		}
		if (!strcmp(s->name[i], "00-update")) {
			const char *kind = repatch_update_excluded_kind(rel);
			if (kind) {
				static int said_excl; if (__atomic_fetch_add(&said_excl, 1, __ATOMIC_RELAXED) < 24)
					fprintf(stderr, "repatch %s: 00-update %s not served whole-file (base v1.00 coherent set excluded from patch overlay, v170)\n", kind, rel);
				continue;
			}
		}
		if (blocked) {
			static int said; if (__atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < 16) fprintf(stderr, "repatch: mod \"%s\" has %s: refused -- a mod can't change the game's program (eboot.bin, sce_module/, .self/.suprx/.elf); the game's own is used\n", s->name[i], rel);
			return -1;
		}
		if ((size_t)w >= n) return 0;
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
} RepatchChunkEntry;
/* v120 context watchlist: entry ranges (chunk, off, size) whose read enters/leaves dressing_room */
typedef struct { int chunk, enter; uint64_t off, size; char *name; } RepatchCtxWatch;
static RepatchCtxWatch *repatch_ctx_watch; static int repatch_ctx_watch_n;
static int repatch_ctx_dressing;                 /* atomic state: 1 = dressing_room */
static int repatch_ctx_seq, repatch_ctx_enter_n, repatch_ctx_exit_n;
static int repatch_ctx_orig_served, repatch_ctx_mod_served;
static int repatch_ctx_orig_fd[256];             /* cached effective .tpk fd per chunk, -1 = none */
static RepatchChunkEntry *repatch_chunk_entries;
static int repatch_chunk_n, repatch_chunk_have;   /* have: published with release, read with acquire */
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
	snprintf(p, sizeof p, "%s/app0/tpk/Chunk%02d.tpk", fs_root, chunk);
	repatch_apply(p, sizeof p, fs_root, fold);
	struct stat st; if (!stat(p, &st) && S_ISREG(st.st_mode) && st.st_size >= 0) *tpk_size = (uint64_t)st.st_size;
	*out_n = (int)count; return e;
}
/* a mod file claiming an internal path, before the size check */
typedef struct { int mod, chunk, index; uint64_t file_size, src_off; char *path, *internal; int dynamic; int patch_entry; int delta_synth, shirt_eligible, break_eligible; } RepatchChunkCand;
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
		c->dynamic = !strcmp(w->mod_name, "005-freebattle") && repatch_fb_internal_of(rel); c->patch_entry = 0;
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
 * saves). Declared here, not included, so repatch_test can stub them. Env wins for host tests. */
int settings_int(const char *key, int def);
unsigned settings_gen(void);
static unsigned repatch_body_gen; static int repatch_body_valid, repatch_body_normal, repatch_body_transform;
static void repatch_body_values(int *normal_miyabi, int *transform_miyabi) {
	const unsigned g = settings_gen();
	if (!repatch_body_valid || g != repatch_body_gen) {
		repatch_body_gen = g; repatch_body_valid = 1;
		repatch_body_normal = settings_int("miyabi_body_normal", 0) != 0;
		repatch_body_transform = settings_int("miyabi_body_transform", 1) != 0;
		const char *e;
		if ((e = getenv("RECOMP_MIYABI_BODY_NORMAL"))) repatch_body_normal = strcmp(e, "0") != 0;
		if ((e = getenv("RECOMP_MIYABI_BODY_TRANSFORM"))) repatch_body_transform = strcmp(e, "0") != 0;
	}
	*normal_miyabi = repatch_body_normal; *transform_miyabi = repatch_body_transform;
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

/* v168 patch-as-overlay candidate builder (core v165, tanpa DLC).
 * Parse repatch/00-update/Fnames/filename.bin + ChunkXX.bin/.tpk by
 * direct host path (never repatch_apply: base index effective). Each
 * patch entry with a base slot becomes a 00-update candidate over
 * that base chunk/index, src_off into the patch .tpk. Patch-only
 * entries counted unavailable; sound/ files skipped; size 0 invalid;
 * malformed patch index/bin/range skips, base continues. */
static void repatch_patch_candidates(const char *fs_root,
                                     const RepatchSet *mods,
                                     const RepatchNameEntry *names,
                                     int n_names, RepatchWalk *w) {
	int update_mod = -1;
	for (int i = 0; i < mods->n; i++)
		if (!strcmp(mods->name[i], "00-update")) update_mod = i;
	if (update_mod < 0) return;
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
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t noff = repatch_rd32(d + 8 + (size_t)i * 8);
		const uint32_t val = repatch_rd32(d + 12 + (size_t)i * 8);
		if (noff >= len || !memchr(d + noff, 0, len - noff)) { invalid++; continue; }
		const char *name = (const char *)d + noff;
		const int pchunk = (int)(val >> 8) & 0xff;
		const int pindex = (int)(val >> 16);
		{
			const char *kind = repatch_update_excluded_kind(name);
			if (kind) {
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
		if (first < 0) { patch_only++; continue; }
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
			c->src_off = poff; c->dynamic = 0; c->patch_entry = 1; c->delta_synth = c->shirt_eligible = c->break_eligible = 0;
			c->path = strdup(p); c->internal = strdup(names[k].name);
			if (!c->path || !c->internal) {
				free(c->path); free(c->internal); invalid++; continue;
			}
			w->n_cand++; candidates++;
		}
	}
	for (int i = 0; i < 256; i++) free(bins[i]);
	free(d);
	fprintf(stderr, "repatch patch-as-overlay: patch filename %u entries -> %d candidate(s) over base slots (00-update last, user mods win), %d patch-only unavailable (no base slot, not registered), %d sound/ files excluded (base coherent), %d action/id-ui/arcade/table base-coherent excluded (v170), %d invalid/skipped (incl. size0), %d loose-file duplicate(s); base filename.bin/Chunk effective, patch Chunk never served whole-file\n",
	        count, candidates, patch_only, sound_skip, base_skip, invalid, loose_dup);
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
 * (sweater) -- those mods win those paths, the shirt never grafts there. */
static int repatch_rt_costume_path(const char *p, int *is_h, int *shirt_excluded) {
	*is_h = 0; *shirt_excluded = 0;
	if (strncasecmp(p, "Model/Costume/", 14)) return 0;
	p += 14;
	int uniform = 0;
	if (!strncasecmp(p, "Uniform/", 8)) { uniform = 1; p += 8; }
	else if (!strncasecmp(p, "FreeCos/", 8)) p += 8;
	else if (!strncasecmp(p, "Ninja/", 6)) p += 6;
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
	return 1;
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

/* build the entry map once: enabled mods (priority order) x filename.bin, size-checked against ChunkXX.bin */
static void repatch_chunk_build(const char *fs_root, repatch_fold_fn fold) {
	for (int i = 0; i < 256; i++) repatch_ctx_orig_fd[i] = -1;   /* v120: static 0 would be stdin */
	__atomic_store_n(&repatch_ctx_dressing, 0, __ATOMIC_RELEASE);
	const RepatchSet *mods = repatch_mods(fs_root);
	if (!mods->n) return;   /* no mods (or RECOMP_REPATCH=0): nothing to overlay, no log noise */
	int n_names; RepatchNameEntry *names = repatch_chunk_names(fs_root, fold, &n_names);
	if (!names) return;
	RepatchWalk w = {fs_root, 0, 0, names, n_names, 0, 0, 0, 0, 0};
	for (int i = 0; i < mods->n; i++) {
		w.mod_name = mods->name[i]; w.mod = i; w.walked = 0; w.truncated = 0;
		repatch_walk_dir(&w, "", 0);
		if (w.truncated) fprintf(stderr, "repatch chunk: mod \"%s\": over %d files, the rest not scanned for internal paths\n",
		                         mods->name[i], REPATCH_CHUNK_MAX_FILES);
	}
	repatch_patch_candidates(fs_root, mods, names, n_names, &w);   /* v168 */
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
					c->mod = fb_mod; c->chunk = ch; c->index = idx; c->file_size = want; c->src_off = 0; c->dynamic = 1; c->patch_entry = 0; c->delta_synth = c->shirt_eligible = c->break_eligible = 0;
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
	/* v182 delta runtime_patch: declarations (first valid per kind wins;
	 * state_patch mods already dropped above, 00-update/005 cannot declare),
	 * then synthetic slot candidates for every present costume entry so the
	 * slot (with transform slack) exists ON or OFF for the live toggle. */
	{
		int shirt_mod = -1, break_mod = -1; char *shirt_payload = 0;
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
				if (shirt_mod >= 0) {
					fprintf(stderr, "repatch runtime_patch: mod \"%s\" also declares uzaki_shirt: ignored, first kaos mod \"%s\" wins\n",
					        mods->name[i], mods->name[shirt_mod]);
					free(payload);
				} else { shirt_mod = i; shirt_payload = payload; }
			} else {
				if (break_mod >= 0)
					fprintf(stderr, "repatch runtime_patch: mod \"%s\" also declares break_off: ignored, first Break Off mod \"%s\" wins\n",
					        mods->name[i], mods->name[break_mod]);
				else break_mod = i;
			}
		}
		if (shirt_mod >= 0 && !repatch_rt_load_shirt(fs_root, fold, names, n_names,
		                                             mods->name[shirt_mod], shirt_payload))
			shirt_mod = -1;   /* donor/payload invalid: kaos inactive, logged in loader */
		free(shirt_payload);
		repatch_rt_shirt_mod = shirt_mod;
		repatch_rt_break_mod = break_mod;
		if (shirt_mod >= 0 || break_mod >= 0) {
			RepatchBinEntry *bins[256] = {0}; int bin_ns[256] = {0};
			uint64_t tpk_sizes[256]; char bin_tried[256] = {0};
			int synth = 0, shirt_slots = 0, break_slots = 0;
			for (int i = 0; i < n_names; i++) {
				int is_h = 0, excluded = 0;
				if (!repatch_rt_costume_path(names[i].name, &is_h, &excluded)) continue;
				const int shirt_elig = shirt_mod >= 0 && !excluded;
				const int break_elig = break_mod >= 0;
				if (!shirt_elig && !break_elig) continue;
				const int ch = names[i].chunk, idx = names[i].index;
				RepatchBinEntry *bin = repatch_bin_cached(fs_root, fold, ch, bins, bin_ns, tpk_sizes, bin_tried);
				if (!bin || idx < 0 || idx >= bin_ns[ch] || !bin[idx].size
				    || bin[idx].off > UINT64_MAX - bin[idx].size
				    || bin[idx].off + bin[idx].size > tpk_sizes[ch]) continue;   /* absent entry: no slot */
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
				c->src_off = 0; c->dynamic = 0; c->patch_entry = 0;
				c->delta_synth = 1; c->shirt_eligible = shirt_elig; c->break_eligible = break_elig;
				c->path = strdup(p); c->internal = strdup(names[i].name);
				if (!c->path || !c->internal) { free(c->path); free(c->internal); continue; }
				w.n_cand++; synth++; shirt_slots += shirt_elig; break_slots += break_elig;
			}
			for (int i = 0; i < 256; i++) free(bins[i]);
			fprintf(stderr, "repatch runtime_patch: kaos SUGOI DEKAI %s, Break Off %s; %d costume slot(s) synthesized (%d kaos-eligible, %d break-eligible; 01_00/07_00 kaos-excluded, Uniform20_00 synthesis fails to original; slot slack kaos H+512KiB/L+192KiB, break-only +4KiB; toggle live via .off)\n",
			        shirt_mod >= 0 ? mods->name[shirt_mod] : "(none/inactive)",
			        break_mod >= 0 ? mods->name[break_mod] : "(none)",
			        synth, shirt_slots, break_slots);
		}
	}
	qsort(w.cand, (size_t)w.n_cand, sizeof *w.cand, repatch_cand_cmp);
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
		/* Free Battle dynamic / patch-entry group: slot fits the largest
		 * candidate, so a bigger user mod or patch entry under a smaller
		 * top candidate that may toggle off is not capped (bytes pad) */
		uint64_t fb_size = 0;
		for (int k = i; k < j; k++) if (w.cand[k].dynamic || w.cand[k].patch_entry) {
			for (int q = i; q < j; q++) if (w.cand[q].file_size > fb_size) fb_size = w.cand[q].file_size;
			break;
		}
		for (int k = i; k < j; k++) {
			RepatchChunkCand *c = &w.cand[k];
			const char *why = 0; uint64_t want = 0, off = 0;
			if (!c->file_size) why = "candidate size 0 refused";
			else if (!bin) why = "no tpk/Chunk bin for its chunk (update/DLC chunk not imported?)";
			else if (c->index < 0 || c->index >= bin_n) why = "index outside its Chunk bin";
			else {
				want = bin[c->index].size; off = bin[c->index].off;
				if (!want || off > UINT64_MAX - want) why = "entry size 0 / range malformed in its Chunk bin (refused)";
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
			if (!done) {   /* top candidate defines the slot (v119 virtual-append when sizes differ) */
				slot_size = c->file_size;
				if (fb_size > slot_size) slot_size = fb_size;   /* largest dynamic/patch candidate */
				if (want > slot_size) slot_size = want;   /* v168 anti-truncate: never below original */
				/* v182 delta slack: transformed CAT must fit the slot (observed
				 * kaos growth max H +429760 / L +135232, break retag max +192) */
				for (int q = i; q < j; q++) if (w.cand[q].delta_synth) {
					int is_h = 0, excluded = 0;
					repatch_rt_costume_path(w.cand[q].internal, &is_h, &excluded);
					const uint64_t slack = w.cand[q].shirt_eligible
						? (is_h ? (512ull << 10) : (192ull << 10)) : (4ull << 10);
					if (want + slack > slot_size) slot_size = want + slack;
					/* the synth candidate must not cap a larger real winner
					 * below it (v122 fallback rule), and a Break Off retag of
					 * that winner needs its own +4 KiB over the winner size */
					for (int r = i; r < j; r++) {
						uint64_t need = w.cand[r].file_size
							+ (w.cand[q].break_eligible ? (4ull << 10) : 0);
						if (need > slot_size) slot_size = need;
					}
				}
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
	qsort(entries, (size_t)n, sizeof *entries, repatch_entry_cmp);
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
	if (ctx_marked) {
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
		qsort(watch, (size_t)n_watch, sizeof *watch, repatch_ctx_watch_cmp);
		repatch_ctx_watch = watch; repatch_ctx_watch_n = n_watch;
		for (int i = 0; i < mods->n; i++) if (ctx_rules_per_mod[i])
			fprintf(stderr, "repatch context: dressing_room rules %d from mod \"%s\" marked %d entries (v121 auto costume+weapon %d) watch enter %d exit %d ranges\n",
			        ctx_rules_per_mod[i], mods->name[i], ctx_marked, ctx_auto, n_enter, n_leave);
		if (!n_watch) fprintf(stderr, "repatch context: no signal ranges resolved: context overlay inactive\n");
	} else if (n_ctx_rules) {
		fprintf(stderr, "repatch context: %d rule(s) but no winning entry carries one: context overlay inactive\n", n_ctx_rules);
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
/* v182 delta: whole original entry bytes / whole winner file bytes, for the
 * transform input. 0 = unreadable (caller falls back to the plain serve). */
static int repatch_rt_read_original(const char *fs_root, repatch_fold_fn fold,
                                    RepatchChunkEntry *e, uint8_t **out, size_t *out_len) {
	*out = 0; *out_len = 0;
	if (e->orig_size > (64ull << 20)) return 0;
	int ofd = __atomic_load_n(&repatch_ctx_orig_fd[e->chunk], __ATOMIC_ACQUIRE);
	if (ofd < 0) {
		char op[1200]; snprintf(op, sizeof op, "%s/app0/tpk/Chunk%02d.tpk", fs_root, e->chunk);
		repatch_apply(op, sizeof op, fs_root, fold);
		ofd = open(op, O_RDONLY);
		if (ofd >= 0) {
			int want_fd = -1;
			if (!__atomic_compare_exchange_n(&repatch_ctx_orig_fd[e->chunk], &want_fd, ofd, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
				close(ofd); ofd = want_fd;
			}
		}
	}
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
			if (hit->enter && !was)
				fprintf(stderr, "repatch context: dressing_room ENTER via %s seq=%d enter#%d\n",
				        hit->name, seq, __atomic_add_fetch(&repatch_ctx_enter_n, 1, __ATOMIC_RELAXED));
			else if (!hit->enter && was)
				fprintf(stderr, "repatch context: dressing_room EXIT via %s seq=%d exit#%d orig_served=%d mod_served=%d\n",
				        hit->name, seq, __atomic_add_fetch(&repatch_ctx_exit_n, 1, __ATOMIC_RELAXED),
				        __atomic_load_n(&repatch_ctx_orig_served, __ATOMIC_RELAXED),
				        __atomic_load_n(&repatch_ctx_mod_served, __ATOMIC_RELAXED));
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
				    || st.st_size < 0 || (uint64_t)st.st_size > c->size) continue;
				__atomic_store_n(&c->file_size, (uint64_t)st.st_size, __ATOMIC_RELAXED);
				c->dyn_ino = (uint64_t)st.st_ino;
				c->dyn_mtime_s = (int64_t)st.st_mtim.tv_sec;
				c->dyn_mtime_ns = st.st_mtim.tv_nsec;
			}
			if (c->file_size > c->size) continue;   /* larger than the slot: never truncated */
			if (!repatch_mod_enabled(fs_root, c->mod, mods->name[c->mod])) continue;
		if (c->dynamic && !repatch_fb_snapshot_matches(fs_root)) {
			static int said153;
			if (__atomic_fetch_add(&said153, 1, __ATOMIC_RELAXED) < 16)
				fprintf(stderr, "freebattle serve: %s skipped, %s; original/manual mission bytes (v153/v175 snapshot Mulai)\n", c->internal,
					        fb_session_active() ? "freebattle.json tidak cocok snapshot Mulai" : "no Mulai session");
			continue;
		}
			sel = c;
		}
		const int dressing = repatch_ctx_watch_n && __atomic_load_n(&repatch_ctx_dressing, __ATOMIC_ACQUIRE);
		int bn = 0, bt = 1; repatch_body_values(&bn, &bt);
		const char *why = "mod on";
		int serve_original = 0;
		if (!sel) { serve_original = 1; why = "mod off / no enabled candidate"; }
		else if (dressing && sel->ctx_original) { serve_original = 1; why = "dressing_room"; }
		else if (sel->body_class == 1 && !bn) { serve_original = 1; why = "body normal=Ikaruga"; }
		else if (sel->body_class == 2 && !bt) { serve_original = 1; why = "body transform=Ikaruga"; }
		else if (sel->body_class == 1) why = "body normal=Miyabi";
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
							int is_h = 0, excluded = 0;
							repatch_rt_costume_path(e->internal, &is_h, &excluded);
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
					const int code = do_shirt | do_break << 1
						| repatch_rt_cache.shirt_failed << 2
						| repatch_rt_cache.break_failed << 3
						| serve_original << 4 | (sel_mod_key + 1) << 5;
					if (__atomic_exchange_n(&e->last_delta, code, __ATOMIC_RELAXED) != code)
						fprintf(stderr, "repatch runtime_patch: %s <- %s%s%s winner=%s (%s) size=%zu slot=%llu seq=%d\n",
						        e->internal,
						        do_shirt ? (repatch_rt_cache.shirt_failed ? "kaos FAILED->original" : "kaos SUGOI DEKAI") : "",
						        do_shirt && do_break ? " + " : "",
						        do_break ? (repatch_rt_cache.break_failed ? "Break Off FAILED" : "Break Off") : "",
						        sel ? mods->name[sel->mod] : "original", why,
						        repatch_rt_cache.len, (unsigned long long)e->size, seq);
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
				ofd = __atomic_load_n(&repatch_ctx_orig_fd[e->chunk], __ATOMIC_ACQUIRE);
				if (ofd < 0) {
					char op[1200]; snprintf(op, sizeof op, "%s/app0/tpk/Chunk%02d.tpk", fs_root, e->chunk);
					repatch_apply(op, sizeof op, fs_root, fold);
					ofd = open(op, O_RDONLY);
					if (ofd >= 0) {
						int want_fd = -1;
						if (!__atomic_compare_exchange_n(&repatch_ctx_orig_fd[e->chunk], &want_fd, ofd, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
							close(ofd); ofd = want_fd;
						}
					}
				}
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
				if (e->ctx_original || e->body_class)
					__atomic_add_fetch(&repatch_ctx_orig_served, 1, __ATOMIC_RELAXED);
				if (__atomic_exchange_n(&e->last_decision, 0, __ATOMIC_RELAXED) != 0)
					fprintf(stderr, "repatch serve: %s <- original (%s, orig %llu padded to %llu) seq=%d\n",
					        e->internal, why, (unsigned long long)e->orig_size,
					        (unsigned long long)e->size, seq);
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
			if (e->ctx_original || e->body_class)
				__atomic_add_fetch(&repatch_ctx_mod_served, 1, __ATOMIC_RELAXED);
			if (__atomic_exchange_n(&e->last_decision, sel->mod + 1, __ATOMIC_RELAXED) != sel->mod + 1)
				fprintf(stderr, "repatch serve: %s <- mod \"%s\" (%s) file=%llu slot=%llu seq=%d\n",
				        e->internal, mods->name[sel->mod], why,
				        (unsigned long long)sel->file_size,
				        (unsigned long long)sel->size, seq);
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
		} else if (!__atomic_exchange_n(&sel->warned, 1, __ATOMIC_RELAXED)) {
			fprintf(stderr, "repatch chunk: %s from %s could not be read (%zu/%zu bytes): original Chunk bytes kept\n",
			        sel->internal, sel->path, got, want_mod);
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
		if (to > from) { memcpy((uint8_t *)buf + (from - read_off), field + (from - fo), (size_t)(to - from)); applied++; }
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
