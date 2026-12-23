/* Senran Free Battle in-game (panel Game > FREE BATTLE, overlay.cpp):
 * port native dari FreeBattleStore.java (v120 launcher) -- format dan
 * guard-nya sama persis, jangan ubah offset tanpa bukti baru (audit
 * lengkap di FreeBattleStore.java):
 *  - Binary/Mission/arcade.bin = Shinobi Girl's Heart, 175 record;
 *    unit misi 92 byte: i16@16 stage, i16@32 karakter pemain.
 *    Arena = misi 1 (sub 0) karakter pilihan: mission = player*5.
 *  - Placement/pl<player>/ac000.cat leaf0 record 128 byte:
 *    i16@40 + i16@48 = id karakter musuh boss (255 = spawn pemain).
 *  - Stage yang ditawarkan hanya yang dipakai misi (bg00-17,21-26).
 * Hasil patch ukuran sama persis, ditulis sebagai overlay mod
 * 005-freebattle (menang atas mod pengguna 010+ dan 00-update).
 * Beda dari Java: file ditulis temp+rename per file (bukan tukar
 * folder) dan placement arena karakter lain dihapus, karena repatch.h
 * sekarang memasang slot dinamis untuk SEMUA placement arena sejak
 * start -- file basi karakter lain akan ikut menimpa misi 1-nya.
 * Berlaku pada load misi berikutnya tanpa restart (slot dinamis +
 * baca file segar per serve di repatch.h); data yang sudah ter-load
 * di RAM (misi yang sedang jalan) tidak berubah.
 * Header-only C supaya bisa diuji di host:
 * runtime/tests/freebattle_test.c. */
#ifndef FREEBATTLE_H
#define FREEBATTLE_H
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FB_MOD_FOLDER "005-freebattle"
/* Karakter DLC siap (repatch.h weak-shared, sama dengan
 * fb_session_char_ok): panel hanya menawarkan karakter DLC
 * itu bila registrasi atomik + anim397 sukses. */
#ifdef __cplusplus
extern "C" __attribute__((weak)) int repatch_dlc_ayame_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_ryofu_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_sonsaku_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_ayane29_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_rin_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_daidoji_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_kanu_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_naraku_ready_shared;
extern "C" __attribute__((weak)) int repatch_dlc_kagura_ready_shared;
#else
__attribute__((weak)) extern int repatch_dlc_ayame_ready_shared;
__attribute__((weak)) extern int repatch_dlc_ryofu_ready_shared;
__attribute__((weak)) extern int repatch_dlc_sonsaku_ready_shared;
__attribute__((weak)) extern int repatch_dlc_ayane29_ready_shared;
__attribute__((weak)) extern int repatch_dlc_rin_ready_shared;
__attribute__((weak)) extern int repatch_dlc_daidoji_ready_shared;
__attribute__((weak)) extern int repatch_dlc_kanu_ready_shared;
__attribute__((weak)) extern int repatch_dlc_naraku_ready_shared;
__attribute__((weak)) extern int repatch_dlc_kagura_ready_shared;
#endif
static int fb_ui_ayame_ready(void) {
	return &repatch_dlc_ayame_ready_shared &&
	       __atomic_load_n(&repatch_dlc_ayame_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_ryofu_ready(void) {
	return &repatch_dlc_ryofu_ready_shared &&
	       __atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_sonsaku_ready(void) {
	return &repatch_dlc_sonsaku_ready_shared &&
	       __atomic_load_n(&repatch_dlc_sonsaku_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
/* ayane29: jangan tertukar fb_ui_ayame_ready (Ayame pl28) */
static int fb_ui_ayane29_ready(void) {
	return &repatch_dlc_ayane29_ready_shared &&
	       __atomic_load_n(&repatch_dlc_ayane29_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_rin_ready(void) {
	return &repatch_dlc_rin_ready_shared &&
	       __atomic_load_n(&repatch_dlc_rin_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_daidoji_ready(void) {
	return &repatch_dlc_daidoji_ready_shared &&
	       __atomic_load_n(&repatch_dlc_daidoji_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_kanu_ready(void) {
	return &repatch_dlc_kanu_ready_shared &&
	       __atomic_load_n(&repatch_dlc_kanu_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_naraku_ready(void) {
	return &repatch_dlc_naraku_ready_shared &&
	       __atomic_load_n(&repatch_dlc_naraku_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static int fb_ui_kagura_ready(void) {
	return &repatch_dlc_kagura_ready_shared &&
	       __atomic_load_n(&repatch_dlc_kagura_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
/* v171: indeks = id karakter. 0..24 roster lama + Sayuri pl27
 * eksperimen terkunci _00 (data inti lengkap base).
 * Daidoji pl25/Rin pl26/Ayame pl28/Ayane pl29/Sonsaku
 * pl30/Ryofu pl31/Kan'u pl32/Naraku pl33/True Kagura pl34
 * terkunci _00 hanya bila flag siap masing-masing (ubin
 * nama tampil, pilihan direset/Mulai ditolak bila belum
 * siap, pola Ayame/Ryofu). FB_CHAR_N 35 = semua id pl00-34,
 * grid avatar 5x7 pas. */
#define FB_CHAR_N 35
static int fb_char_ok(int id) {
	return (id >= 0 && id <= 24) || id == 27 ||
	       (id == 28 && fb_ui_ayame_ready()) ||
	       (id == 31 && fb_ui_ryofu_ready()) ||
	       (id == 30 && fb_ui_sonsaku_ready()) ||
	       (id == 29 && fb_ui_ayane29_ready()) ||
	       (id == 26 && fb_ui_rin_ready()) ||
	       (id == 25 && fb_ui_daidoji_ready()) ||
	       (id == 32 && fb_ui_kanu_ready()) ||
	       (id == 33 && fb_ui_naraku_ready()) ||
	       (id == 34 && fb_ui_kagura_ready());
}
/* vc211 label ikut ready-mask sebenarnya, bukan teks statis
 * "-siap": daftar karakter DLC yang flag siapnya menyala
 * sekarang (panel ubin + pesan Mulai ditolak). */
static void fb_ready_list(char *out, size_t outn) {
	size_t at = 0;
	if (!outn) return;
	out[0] = 0;
	for (int i = 25; i < FB_CHAR_N; i++) {
		if (!fb_char_ok(i)) continue;
		const int w = snprintf(out + at, outn - at, "%s%d",
		                       at ? "," : "", i);
		if (w < 0 || (size_t)w >= outn - at) break;
		at += (size_t)w;
	}
	if (!at) snprintf(out, outn, "tidak ada");
}
static const char *const fb_char_names[FB_CHAR_N] = {
	"Asuka", "Ikaruga", "Katsuragi", "Yagyu", "Hibari",
	"Homura", "Yomi", "Hikage", "Mirai", "Haruka",
	"Yumi", "Murakumo", "Yozakura", "Shiki", "Minori",
	"Miyabi", "Murasaki", "Imu", "Ryobi", "Ryona",
	"Jasmine", "Ryoki", "Renka", "Hanabi", "Kafuru",
	"Daidoji", "Rin", "Sayuri", "Ayame", "Ayane", "Sonsaku",
	"Ryofu", "Kan'u", "Naraku", "True Kagura",
};
static const int fb_stages[] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17,
	21, 22, 23, 24, 25, 26,
};
#define FB_STAGE_N ((int)(sizeof fb_stages / sizeof *fb_stages))

typedef struct {
	int player, enemy, stage;   /* -1 = belum diketahui */
	int present;                /* overlay pernah dibuat */
	int enabled;                /* present dan tanpa penanda .off */
} FbConfig;
typedef struct {
	int player, enemy, stage, mission, old_enemy, old_stage;
	char placement_path[64];
	long arcade_bytes, placement_bytes;
	int mobs_suppressed;   /* v142: record spawn zako leaf1 yang dimatikan (1vs1) */
} FbResult;

static uint32_t fb_rd32(const uint8_t *b, size_t off) {
	return (uint32_t)b[off] | (uint32_t)b[off + 1] << 8
	     | (uint32_t)b[off + 2] << 16 | (uint32_t)b[off + 3] << 24;
}
static uint64_t fb_rd64(const uint8_t *b, size_t off) {
	return (uint64_t)fb_rd32(b, off) | (uint64_t)fb_rd32(b, off + 4) << 32;
}
static int fb_rd16s(const uint8_t *b, size_t off) {
	return (int)(int16_t)((uint16_t)b[off] | (uint16_t)b[off + 1] << 8);
}
static void fb_wr16(uint8_t *b, size_t off, int v) {
	b[off] = (uint8_t)v; b[off + 1] = (uint8_t)((unsigned)v >> 8);
}
static int fb_err(char *err, size_t errn, const char *msg) {
	if (err && errn) snprintf(err, errn, "freebattle: %s", msg);
	return -1;
}
/* v146: nama tempat asli dari daftar stage game (Binary/Text/JP.cat),
 * diterjemahkan Indonesia; label panel pakai ini, kode bg hanya log. */
static const char *const fb_stage_names[27] = {
	"Tempat Latihan",
	"Akademi Hanzo (Senja)",
	"Gimnasium Akademi Hanzo",
	"Halaman Akademi Hebijo",
	"Atap Akademi Hebijo",
	"Dalam Akademi Gessen",
	"Atap Akademi Gessen",
	"Area Latihan Gunung Orochi",
	"Desa Gunung Orochi",
	"Pertokoan Sensoji",
	"Halaman Sensoji",
	"Hutan Requiem",
	"Area Festival",
	"Area Festival Salju",
	"Pantai Tropis (Siang)",
	"Desa Pemandian Air Panas",
	"Gerbang Festival Shinobi",
	"Pusat Kota Malam Hari",
	NULL,
	NULL,
	NULL,
	"Atap Akademi Hanzo (Senja)",
	"Pemandian Air Panas",
	"Akademi Hanzo (Siang)",
	"Pantai Tropis (Senja)",
	"Pantai Tropis (Malam)",
	"Atap Akademi Hanzo (Siang)",
};
static const char *fb_stage_name(int stage) {
	return (stage >= 0 && stage < 27 && fb_stage_names[stage]) ? fb_stage_names[stage] : "Tempat tidak dikenal";
}
static int fb_stage_ok(int stage) {
	for (int i = 0; i < FB_STAGE_N; i++) if (fb_stages[i] == stage) return 1;
	return 0;
}

/* ---------------- status (cermin FreeBattleStore.current) ---------------- */
static int fb_json_int(const char *s, const char *key) {
	char pat[32]; snprintf(pat, sizeof pat, "\"%s\"", key);
	const char *p = strstr(s, pat); if (!p) return -1;
	p = strchr(p + strlen(pat), ':'); if (!p) return -1;
	p++; while (*p == ' ' || *p == '\t') p++;
	char *end; long v = strtol(p, &end, 10);
	return end == p ? -1 : (int)v;
}
static void fb_current(const char *fs, FbConfig *c) {
	c->player = c->enemy = c->stage = -1; c->present = 0; c->enabled = 0;
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/freebattle.json", fs);
	if (stat(p, &st) || !S_ISREG(st.st_mode)) return;
	c->present = 1;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER ".off", fs);
	c->enabled = stat(p, &st) != 0;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/freebattle.json", fs);
	FILE *f = fopen(p, "rb"); if (!f) return;
	char buf[1024]; size_t k = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[k] = 0;
	c->player = fb_json_int(buf, "player");
	c->enemy = fb_json_int(buf, "enemy");
	c->stage = fb_json_int(buf, "stage");
}

/* ---------------- patch (guard sama persis dengan Java) ---------------- */
static int fb_patch_arcade(uint8_t *arcade, size_t len, int mission, int player,
                           int stage, int *old_stage, char *err, size_t errn) {
	/* v129 bypass unlock: mission is Homura's Girl's Heart 1 (arena owner,
	 * easiest unlock); player is the chosen character written to forced. */
	char m[160];
	if (len < 4 + 175 * 24) { snprintf(m, sizeof m, "arcade.bin terlalu kecil (%zu)", len); return fb_err(err, errn, m); }
	if (fb_rd32(arcade, 0) != 175) {
		snprintf(m, sizeof m, "arcade.bin count %u != 175, bukan data PCSE00787 1.00", fb_rd32(arcade, 0));
		return fb_err(err, errn, m);
	}
	const size_t rec = 4 + (size_t)mission * 24;
	const uint32_t off_unit = fb_rd32(arcade, rec), n_unit = fb_rd32(arcade, rec + 12);
	if (n_unit < 1 || (uint64_t)off_unit + 92 > len) {
		snprintf(m, sizeof m, "record misi %d tidak masuk akal", mission); return fb_err(err, errn, m);
	}
	const int id = fb_rd16s(arcade, off_unit), group = fb_rd16s(arcade, off_unit + 2);
	const int sub = fb_rd16s(arcade, off_unit + 4), old = fb_rd16s(arcade, off_unit + 16);
	const int forced = fb_rd16s(arcade, off_unit + 32);
	if (id != mission || group != 5 || sub != 0 || forced != 5) {
		snprintf(m, sizeof m, "unit misi %d tidak cocok (id=%d grup=%d sub=%d pemain=%d)",
		         mission, id, group, sub, forced);
		return fb_err(err, errn, m);
	}
	if (!fb_stage_ok(old)) {
		snprintf(m, sizeof m, "stage lama bg%d di luar daftar misi, ditolak", old);
		return fb_err(err, errn, m);
	}
	fb_wr16(arcade, off_unit + 16, stage);
	fb_wr16(arcade, off_unit + 32, player);   /* v129: play chosen (locked ok) in Homura arena */
	*old_stage = old;
	return 0;
}
static int fb_patch_placement(uint8_t *pl, size_t len, int enemy,
                              int *old_enemy, int *mobs_suppressed,
                              char *err, size_t errn) {
	char m[160];
	if (len < 96) { snprintf(m, sizeof m, "placement terlalu kecil (%zu)", len); return fb_err(err, errn, m); }
	if (fb_rd32(pl, 0) != 1 || fb_rd32(pl, 4) != 1 || fb_rd32(pl, 32) != 0 || fb_rd32(pl, 36) != 5)
		return fb_err(err, errn, "header placement tidak dikenal");
	const uint32_t off0 = fb_rd32(pl, 52), size0 = fb_rd32(pl, 72);
	const uint64_t leaf = 32ull + off0 + 64;
	if (size0 < 64 + 16 || leaf + 16 > len || 32ull + off0 + size0 > len)
		return fb_err(err, errn, "leaf0 placement di luar file");
	if (fb_rd32(pl, (size_t)leaf) != 0 || fb_rd32(pl, (size_t)leaf + 4) != 5
	    || fb_rd32(pl, (size_t)leaf + 8) != 2)
		return fb_err(err, errn, "header leaf0 placement tidak dikenal");
	const uint32_t count = fb_rd32(pl, (size_t)leaf + 12);
	if (count < 1 || count > 64 || leaf + 16 + (uint64_t)count * 128 > len)
		return fb_err(err, errn, "count leaf0 tidak masuk akal");
	long boss_rec = -1; int boss_id = -1;
	for (uint32_t i = 0; i < count; i++) {
		const size_t rec = (size_t)leaf + 16 + (size_t)i * 128;
		const int id = fb_rd16s(pl, rec + 40);
		if (id == 255) continue;              /* spawn pemain */
		if (boss_rec >= 0) return fb_err(err, errn, "arena punya >1 boss, ditolak");
		if (!fb_char_ok(id) || fb_rd16s(pl, rec + 48) != id) {
			snprintf(m, sizeof m, "record boss id %d tidak dikenal", id);
			return fb_err(err, errn, m);
		}
		boss_rec = (long)rec; boss_id = id;
	}
	if (boss_rec < 0) return fb_err(err, errn, "arena tidak punya record boss");
	fb_wr16(pl, (size_t)boss_rec + 40, enemy);
	fb_wr16(pl, (size_t)boss_rec + 48, enemy);
	*old_enemy = boss_id;
	/* v142 true 1vs1 (Nelliel 2026-12-19: masih ada mob bukan 1vs1):
	 * leaf1 placement = record spawn zako/mob (header [0,5,2,N], record
	 * 128 byte, word@+36 == 1 untuk semua; pl05 ac000 N=7 id 0, pl01
	 * ac000 N=9, pl00 ac000 N=20 -- pola sama semua arena misi 1).
	 * Leaf0 = cast (pemain 255 + boss), leaf3 = objek/trigger (word 3),
	 * leaf2/leaf4 tidak disentuh. Count leaf1 -> 0: zako tidak spawn,
	 * boss+pemain tetap, syarat menang misi (kalahkan boss) tidak
	 * bergantung zako. Validasi penuh dulu; struktur tak dikenal =
	 * error, bukan patch membabi buta. */
	*mobs_suppressed = 0;
	{
		const uint32_t off1 = fb_rd32(pl, 56), size1 = fb_rd32(pl, 76);
		const uint64_t leaf1 = 32ull + off1 + 64;
		if (size1 < 64 + 16 || leaf1 + 16 > len || 32ull + off1 + size1 > len)
			return fb_err(err, errn, "leaf1 (zako) placement di luar file");
		if (fb_rd32(pl, (size_t)leaf1) != 0 || fb_rd32(pl, (size_t)leaf1 + 4) != 5
		    || fb_rd32(pl, (size_t)leaf1 + 8) != 2)
			return fb_err(err, errn, "header leaf1 (zako) placement tidak dikenal");
		const uint32_t zako = fb_rd32(pl, (size_t)leaf1 + 12);
		if (zako > 256 || leaf1 + 16 + (uint64_t)zako * 128 > len)
			return fb_err(err, errn, "count leaf1 (zako) tidak masuk akal");
		for (uint32_t i = 0; i < zako; i++) {
			const size_t rec = (size_t)leaf1 + 16 + (size_t)i * 128;
			if (fb_rd32(pl, rec + 36) != 1)
				return fb_err(err, errn, "record leaf1 bukan spawn zako (word+36 != 1), ditolak");
		}
		/* v143 (Nelliel 2026-12-19 log importer142: suppressed 7
		 * tercatat, placement 005 diserve, kroco tetap spawn):
		 * count->0 saja tidak cukup -- loader CAT menurunkan jumlah
		 * record dari ukuran leaf (size = 96 + 128*count persis di
		 * semua placement ac; leaf count-0 bawaan game size=96,
		 * sub-header +16=64 +56=16). Buat leaf1 persis leaf
		 * count-0 bawaan: size tabel root ->96, sub-header
		 * 960->64/912->16 (relatif size), count->0, dan record
		 * zako dinolkan supaya jalur baca mana pun tidak spawn.
		 * Offset leaf lain tidak digeser (tabel offset root tetap
		 * menunjuk leaf2/3/4 yang sama; sisa byte jadi gap). */
		pl[leaf1 + 12] = pl[leaf1 + 13] = pl[leaf1 + 14] = pl[leaf1 + 15] = 0;
		memset(pl + leaf1 + 16, 0, (size_t)zako * 128);
		{
			uint8_t *sub = pl + 32 + off1;   /* sub-header CAT leaf1 */
			const uint32_t sz = 96;          /* 64 subhdr + 16 leafhdr */
			pl[76] = sz; pl[77] = pl[78] = pl[79] = 0;
			sub[16] = sz - 32; sub[17] = sub[18] = sub[19] = 0;
			sub[56] = sz - 80; sub[57] = sub[58] = sub[59] = 0;
		}
		*mobs_suppressed = (int)zako;
	}
	/* v154: leaf3 TIDAK lagi dinolkan. v151 menolkan 7 dari 9
	 * record leaf3 pl05 (word+36=3, id 17/19/21/29) dengan dugaan
	 * trigger dialog/voice Homura-Asuka, tapi log HP v152+v153
	 * (3 run Mulai) membuktikan jalur direct SetData(1,25) tidak
	 * pernah membuat cast musuh sama sekali: hanya 1 cast-init
	 * pemain, nol descriptor, model/suara musuh panel tidak
	 * termuat, padahal placement pl05 diserve dan boss leaf0
	 * sudah diganti panel. Jalur manual Girl's Heart yang dulu
	 * spawn musuh (v145-v148) memakai placement leaf3 utuh;
	 * penolkan leaf3 adalah satu-satunya perubahan placement
	 * sesudah itu selain leaf1 zako kosong (v143, musuh tetap
	 * spawn sesudahnya di v145-v148). Record leaf3 yang sama
	 * (id 0/3/17/19/21/29, area 115x160) ada di semua arena
	 * ac000, jadi itu trigger event/field-object misi, bukan
	 * dialog khusus Homura-Asuka. Dialog Girl's Heart dibuang
	 * flow-skip fn_810812ba di hook Mulai (v153, terbukti log
	 * flow 0(type1)->1(type5)), bukan dengan membunuh trigger
	 * placement. Leaf3 dibiarkan byte-identik asli; log ini
	 * membuktikan di HP trigger-nya utuh. */
	{
		const uint32_t off3 = fb_rd32(pl, 64), size3 = fb_rd32(pl, 84);
		const uint64_t leaf3 = 32ull + off3 + 64;
		if (size3 >= 64 + 16 && leaf3 + 16 <= len && 32ull + off3 + size3 <= len
		    && fb_rd32(pl, (size_t)leaf3) == 0 && fb_rd32(pl, (size_t)leaf3 + 4) == 5
		    && fb_rd32(pl, (size_t)leaf3 + 8) == 2) {
			const uint32_t n3 = fb_rd32(pl, (size_t)leaf3 + 12);
			fprintf(stderr, "freebattle dialog: %u trigger leaf3 placement dibiarkan utuh (v154, penolkan v151 diduga membunuh spawn musuh; dialog dibuang flow-skip)\n", n3);
		}
	}
	return 0;
}

/* ---------------- ekstraksi data impor pengguna (cermin Java) ---------------- */
/* v170: ekstraksi SELALU dari base app0, tidak pernah 00-update.
 * Eboot yang jalan base v1.00 dan repatch.h mengecualikan seluruh
 * Binary/ + Placement/ patch (table-base); overlay 005-freebattle
 * yang digenerate dari arcade/placement patch (log v169 patch ON:
 * arcade 39424 byte vs base 38272) mencampur era tabel yang sama.
 * Index filename.bin/Chunk patch juga tidak pernah efektif
 * (patch-as-overlay v168), jadi ekstraksi mengikuti index base.
 * Satu pengecualian sempit di luar ekstraksi ini: avatar Ryofu
 * pl31 dari chr_icon patch (fb_avatar.h, hanya ikon panel). */
static uint8_t *fb_read_whole(const char *path, const char *what,
                              size_t *out_len, char *err, size_t errn) {
	char m[256]; struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0
	    || (uint64_t)st.st_size > (256ull << 20)) {
		snprintf(m, sizeof m, "%s tidak ada / ukuran tidak masuk akal", what);
		fb_err(err, errn, m); return NULL;
	}
	const size_t len = (size_t)st.st_size;
	uint8_t *buf = (uint8_t *)malloc(len); if (!buf) { fb_err(err, errn, "memori habis"); return NULL; }
	const int fd = open(path, O_RDONLY);
	size_t got = 0;
	if (fd >= 0) { while (got < len) { ssize_t r = read(fd, buf + got, len - got); if (r <= 0) break; got += (size_t)r; } close(fd); }
	if (got != len) { free(buf); snprintf(m, sizeof m, "%s terpotong", what); fb_err(err, errn, m); return NULL; }
	*out_len = len; return buf;
}
/* isi file internal Chunk dari satu root data (app0 base atau
 * repatch/00-update patch): entri Chunk yang diindeks filename.bin
 * root itu sendiri. Pemanggil yang menentukan root; ekstraksi Free
 * Battle tetap base saja lewat fb_extract_internal di bawah (v170),
 * pengecualian sempit avatar Ryofu pl31 ada di fb_avatar.h. */
static uint8_t *fb_extract_internal_root(const char *root,
                                         const char *internal,
                                         size_t *out_len, char *err,
                                         size_t errn) {
	char m[256], p[1400]; struct stat st;
	snprintf(p, sizeof p, "%s/Fnames/filename.bin", root);
	size_t ilen; uint8_t *index = fb_read_whole(p, "filename.bin (impor game dulu)", &ilen, err, errn);
	if (!index) return NULL;
	int chunk = -1, entry = -1;
	const uint32_t count = ilen >= 8 ? fb_rd32(index, 4) : 0;
	if (ilen < 8 || count < 1 || count > 100000 || 8ull + (uint64_t)count * 8 > ilen) {
		free(index); fb_err(err, errn, "filename.bin rusak"); return NULL;
	}
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t name_off = fb_rd32(index, 8 + (size_t)i * 8);
		const uint32_t value = fb_rd32(index, 8 + (size_t)i * 8 + 4);
		if (name_off >= ilen) continue;
		const char *name = (const char *)index + name_off;
		if (!memchr(name, 0, ilen - name_off)) continue;
		if (!strcmp(name, internal)) { entry = (int)(value >> 16); chunk = (int)((value >> 8) & 0xff); break; }
	}
	free(index);
	if (chunk < 0) { snprintf(m, sizeof m, "%s tidak ada di filename.bin", internal); fb_err(err, errn, m); return NULL; }
	char rel[64];
	snprintf(rel, sizeof rel, "tpk/Chunk%02d.bin", chunk);
	snprintf(p, sizeof p, "%s/%s", root, rel);
	size_t tlen; uint8_t *table = fb_read_whole(p, rel, &tlen, err, errn);
	if (!table) return NULL;
	const uint64_t entries = tlen >= 16 ? fb_rd64(table, 8) : 0;
	if (tlen < 16 || entry < 0 || (uint64_t)entry >= entries
	    || 16ull + entries * 16 > tlen) {
		free(table); snprintf(m, sizeof m, "entri %d di luar Chunk%02d.bin", entry, chunk);
		fb_err(err, errn, m); return NULL;
	}
	const uint64_t size = fb_rd64(table, 16 + (size_t)entry * 16);
	const uint64_t off = fb_rd64(table, 16 + (size_t)entry * 16 + 8);
	free(table);
	if (!size || size > (64ull << 20)) {
		snprintf(m, sizeof m, "ukuran entri %s tidak masuk akal (%llu)", internal,
		         (unsigned long long)size);
		fb_err(err, errn, m); return NULL;
	}
	snprintf(rel, sizeof rel, "tpk/Chunk%02d.tpk", chunk);
	snprintf(p, sizeof p, "%s/%s", root, rel);
	const int fd = open(p, O_RDONLY);
	if (fd < 0 || fstat(fd, &st) || off + size > (uint64_t)st.st_size) {
		if (fd >= 0) close(fd);
		snprintf(m, sizeof m, "entri %s melewati akhir Chunk%02d.tpk", internal, chunk);
		fb_err(err, errn, m); return NULL;
	}
	uint8_t *out = (uint8_t *)malloc((size_t)size);
	size_t got = 0;
	if (out) while (got < size) {
		ssize_t r = pread(fd, out + got, (size_t)size - got, (off_t)(off + got));
		if (r <= 0) break;
		got += (size_t)r;
	}
	close(fd);
	if (!out || got != size) { free(out); fb_err(err, errn, "entri Chunk terpotong / memori habis"); return NULL; }
	*out_len = (size_t)size; return out;
}
/* isi file internal Chunk dari data impor base: entri Chunk yang
 * diindeks filename.bin base (v170, 00-update tidak pernah dipakai
 * untuk ekstraksi Free Battle) */
static uint8_t *fb_extract_internal(const char *fs, const char *internal,
                                    size_t *out_len, char *err, size_t errn) {
	char root[1200];
	snprintf(root, sizeof root, "%s/app0", fs);
	return fb_extract_internal_root(root, internal, out_len, err, errn);
}

/* ---------------- tulis overlay ---------------- */
static int fb_mkdir_p(const char *path) {
	char tmp[1200]; snprintf(tmp, sizeof tmp, "%s", path);
	for (char *q = tmp + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(tmp, 0755); *q = '/'; }
	mkdir(tmp, 0755);
	struct stat st; return !stat(tmp, &st) && S_ISDIR(st.st_mode) ? 0 : -1;
}
/* tulis temp di folder yang sama lalu rename: pembaca (repatch serve,
 * baca segar per read) tidak pernah melihat file setengah jadi */
static int fb_write_atomic(const char *path, const void *data, size_t len,
                           char *err, size_t errn) {
	char dir[1200]; snprintf(dir, sizeof dir, "%s", path);
	char *sl = strrchr(dir, '/'); if (sl) *sl = 0;
	if (fb_mkdir_p(dir)) { char m[256]; snprintf(m, sizeof m, "tidak bisa membuat %s", dir); return fb_err(err, errn, m); }
	char tmp[1240]; snprintf(tmp, sizeof tmp, "%s.fb-tmp", path);
	const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	size_t put = 0; int ok = fd >= 0;
	if (ok) {
		while (put < len) { ssize_t w = write(fd, (const uint8_t *)data + put, len - put); if (w <= 0) { ok = 0; break; } put += (size_t)w; }
		if (close(fd)) ok = 0;
	}
	if (!ok || rename(tmp, path)) {
		unlink(tmp);
		char m[256]; snprintf(m, sizeof m, "tidak bisa menulis %s (%s)", path, strerror(errno));
		return fb_err(err, errn, m);
	}
	return 0;
}
static void fb_delete_tree(const char *path);   /* v143: dipakai cleanup fb_apply, definisi di bawah */
/* buat/ganti overlay dan nyalakan. Ekstrak+patch divalidasi penuh di
 * memori sebelum file apa pun disentuh; penanda .off dihapus terakhir,
 * jadi gagal di tengah saat sebelumnya MATI = tetap mati. */

/* v147: tanah stage pilihan dari Placement/bg/bgNNN.cat leaf0 (Y
 * terendah record-nya; bg10=0.02, bg21=-14.59). Spawn arena pl05
 * y=0.02 di stage lain = jatuh dari ketinggian / mati saat spawn
 * (log v146 bg21). Tulis Y spawn pemain+boss leaf0 = tanah+0.02. */
static int fb_stage_ground_y(const uint8_t *bg, size_t len, float *out) {
	if (len < 96 || fb_rd32(bg, 0) != 1) return -1;   /* v148: bg leaf @36=4 (bukan 5 pl), guard lama menolak bg13 */
	const uint32_t off0 = fb_rd32(bg, 52), size0 = fb_rd32(bg, 72);
	const uint64_t leaf = 32ull + off0 + 64;
	if (size0 < 80 || leaf + 16 > len || 32ull + off0 + size0 > len) return -1;
	const uint32_t count = fb_rd32(bg, (size_t)leaf + 12);
	if (!count || count > 256 || leaf + 16 + (uint64_t)count * 128 > len) return -1;
	float best = 1e30f;
	for (uint32_t i = 0; i < count; i++) {
		float y; const uint32_t bits = fb_rd32(bg, (size_t)leaf + 16 + (size_t)i * 128 + 4);
		memcpy(&y, &bits, 4);
		if (y == y && y > -1000.0f && y < best) best = y;
	}
	if (best > 1e29f) return -1;
	*out = best; return 0;
}
static int fb_patch_spawn_y(uint8_t *pl, size_t len, float ground_y) {
	const uint32_t off0 = fb_rd32(pl, 52);
	const uint64_t leaf = 32ull + off0 + 64;
	if (leaf + 16 > len) return -1;
	const uint32_t count = fb_rd32(pl, (size_t)leaf + 12);
	if (!count || count > 64 || leaf + 16 + (uint64_t)count * 128 > len) return -1;
	const float y = ground_y + 0.02f; uint32_t bits; memcpy(&bits, &y, 4);
	int n = 0;
	for (uint32_t i = 0; i < count; i++) {
		const size_t rec = (size_t)leaf + 16 + (size_t)i * 128;
		pl[rec + 4] = bits; pl[rec + 5] = bits >> 8;
		pl[rec + 6] = bits >> 16; pl[rec + 7] = bits >> 24; n++;
	}
	return n;
}
static int fb_apply(const char *fs, int player, int enemy, int stage,
                    FbResult *r, char *err, size_t errn) {
	char m[256];
	if (!fb_char_ok(player) || !fb_char_ok(enemy)) {
		char ready[64]; fb_ready_list(ready, sizeof ready);
		const int bad = !fb_char_ok(player) ? player : enemy;
		snprintf(m, sizeof m, "%s %d (%s) belum siap: registrasi DLC belum/batal, bukan roster sekarang (0..24 + DLC siap: %s)",
		         !fb_char_ok(player) ? "player" : "enemy", bad,
		         bad >= 0 && bad < FB_CHAR_N ? fb_char_names[bad] : "?",
		         ready);
		return fb_err(err, errn, m);
	}
	if (!fb_stage_ok(stage)) { snprintf(m, sizeof m, "stage bg%d tidak dipakai misi mana pun, ditolak", stage); return fb_err(err, errn, m); }
	const int mission = 5 * 5;   /* unit25 battle Girl's Heart (bypass unlock) */
	char placement_path[64];
	/* v151 jalur misi Homura 1 (Nelliel): Mulai langsung battle
	 * ingame, dialog Girl's Heart diskip. Placement yang dibaca
	 * misi Homura 1 adalah arena pemilik misi pl05 (log v145
	 * Placement/pl05/ac000.cat diserve dari 005-freebattle dan
	 * musuh panel spawn; v150 memindah ke pl<pemain> = musuh
	 * kembali Asuka pl00 bawaan misi). Patch boss/zako/spawn-Y
	 * di placement pl05 itu. */
	snprintf(placement_path, sizeof placement_path, "Placement/pl%02d/ac000.cat", 5);
	size_t alen, plen;
	uint8_t *arcade = fb_extract_internal(fs, "Binary/Mission/arcade.bin", &alen, err, errn);
	if (!arcade) return -1;
	uint8_t *placement = fb_extract_internal(fs, placement_path, &plen, err, errn);
	if (!placement) { free(arcade); return -1; }
	int old_stage = -1, old_enemy = -1, mobs_suppressed = 0;
	if (fb_patch_arcade(arcade, alen, mission, player, stage, &old_stage, err, errn)
	    || fb_patch_placement(placement, plen, enemy, &old_enemy, &mobs_suppressed, err, errn)) {
		free(arcade); free(placement); return -1;
	}
	{   /* v147 spawn Y mengikuti tanah stage pilihan */
		char bgpath[64];
		/* v148: stage 23-26 tidak punya bg023-026; file varian bg001_01/bg014_01/bg014_02/bg021_01 */
		static const char *const bg_variant[4] = { "Placement/bg/bg001_01.cat", "Placement/bg/bg014_01.cat", "Placement/bg/bg014_02.cat", "Placement/bg/bg021_01.cat" };
		if (stage >= 23 && stage <= 26) snprintf(bgpath, sizeof bgpath, "%s", bg_variant[stage - 23]);
		else snprintf(bgpath, sizeof bgpath, "Placement/bg/bg%03d.cat", stage);
		size_t blen; char berr[200] = "";
		uint8_t *bg = fb_extract_internal(fs, bgpath, &blen, berr, sizeof berr);
		float ground = 0.0f;
		if (bg && !fb_stage_ground_y(bg, blen, &ground)) {
			const int n = fb_patch_spawn_y(placement, plen, ground);
			fprintf(stderr, "freebattle spawn: stage bg%d ground y=%.2f, %d spawn record y=%.2f file=%s (v148)\n",
			        stage, ground, n, ground + 0.02f, bgpath);
		} else
			fprintf(stderr, "freebattle spawn: ground stage bg%d tidak terbaca (%s), spawn y asli\n", stage, berr);
		free(bg);
	}
	char p[1200]; int rc = -1;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/Binary/Mission/arcade.bin", fs);
	if (fb_write_atomic(p, arcade, alen, err, errn)) goto done;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/%s", fs, placement_path);
	if (fb_write_atomic(p, placement, plen, err, errn)) goto done;
	/* v147: overlay file stage pilihan di nama bg10 DIHAPUS (v146:
	 * model/touch/placement bg21 di nama bg10 tidak konsisten dengan
	 * data bg10 lain, pemain langsung mati saat spawn). Stage diganti
	 * di RAM unit misi oleh hook SetData; file sisa v146 dibersihkan. */
	{
		static const char *const stale_stage[3] = {
			"Model/Field/bg10.cat", "Binary/Touch/bg10_tch.cat",
			"Placement/bg/bg010.cat" };
		for (int i = 0; i < 3; i++) {
			snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/%s", fs, stale_stage[i]);
			if (!unlink(p))
				fprintf(stderr, "freebattle stage: stale v146 overlay %s removed (v147)\n", stale_stage[i]);
		}
	}
	/* placement arena karakter lain wajib hilang: slot dinamis repatch
	 * untuk semua plXX sudah terpasang sejak start, file basi akan
	 * menimpa misi 1 karakter itu juga */
	for (int i = 0; i < FB_CHAR_N; i++) {
		if (i == 5) continue; /* v151: placement misi Homura 1 = pl05 */
		snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/Placement/pl%02d/ac000.cat", fs, i);
		unlink(p);
	}
	/* v140: stale renumbered leftovers (010/020-freebattle from pre-v139
	 * priority moves) still served their old placement when the 005 file
	 * was absent, so the enemy never changed (log t820-v139-0128:
	 * Placement/pl05 served from 020-freebattle). Neutralize arcade +
	 * placement inside any other *-freebattle folder on every apply;
	 * the folder itself and its other files are left alone. */
	{
		char rd[1200]; snprintf(rd, sizeof rd, "%s/repatch", fs);
		DIR *d = opendir(rd);
		if (d) {
			struct dirent *de; int cleaned = 0;
			while ((de = readdir(d))) {
				const size_t nl = strlen(de->d_name);
				if (nl < 12 || strcmp(de->d_name + nl - 11, "-freebattle")) continue;
				if (!strcmp(de->d_name, FB_MOD_FOLDER)) continue;
				/* v143: folder sisa renumber (010/020-freebattle di log
				 * importer142) tampil sebagai 3 entri Free Battle di
				 * MODS. Hapus foldernya sekalian bila terbukti overlay
				 * Free Battle (ada freebattle.json); mod pengguna yang
				 * kebetulan bernama freebattle tanpa file itu aman. */
				snprintf(p, sizeof p, "%s/repatch/%s/freebattle.json", fs, de->d_name);
				struct stat st2;
				if (stat(p, &st2) || !S_ISREG(st2.st_mode)) continue;
				snprintf(p, sizeof p, "%s/repatch/%s", fs, de->d_name);
				fb_delete_tree(p);
				snprintf(p, sizeof p, "%s/repatch/%s.off", fs, de->d_name);
				unlink(p);
				cleaned++;
				fprintf(stderr, "freebattle: removed stale duplicate overlay folder %s (v143, only 005-freebattle stays)\n", de->d_name);
			}
			closedir(d);
			if (cleaned) fprintf(stderr, "freebattle: removed %d stale duplicate *-freebattle overlay folder(s) (v143)\n", cleaned);
		}
	}
	{
		static const char mod_json[] =
			"{\"name\":\"Free Battle (otomatis)\",\"version\":\"1\","
			"\"description\":\"Overlay Free Battle dari Pengaturan; jangan edit manual.\"}\n";
		snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/mod.json", fs);
		if (fb_write_atomic(p, mod_json, sizeof mod_json - 1, err, errn)) goto done;
		char state[128];
		const int sn = snprintf(state, sizeof state,
			"{\"player\":%d,\"enemy\":%d,\"stage\":%d,\"mission\":%d}\n",
			player, enemy, stage, mission);
		snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER "/freebattle.json", fs);
		if (fb_write_atomic(p, state, (size_t)sn, err, errn)) goto done;
	}
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER ".off", fs);
	unlink(p);
	{
		struct stat st;
		if (!stat(p, &st)) { fb_err(err, errn, "overlay terpasang tapi penanda .off tidak terhapus"); goto done; }
	}
	if (r) {
		r->player = player; r->enemy = enemy; r->stage = stage; r->mission = mission;
		r->old_enemy = old_enemy; r->old_stage = old_stage;
		snprintf(r->placement_path, sizeof r->placement_path, "%s", placement_path);
		r->arcade_bytes = (long)alen; r->placement_bytes = (long)plen;
		r->mobs_suppressed = mobs_suppressed;
	}
	rc = 0;
done:
	free(arcade); free(placement);
	return rc;
}
/* v175 nyalakan marker saja: isi overlay tidak ditulis sampai
 * Mulai, dynamic serve tetap digate session+snapshot. */
static int fb_enable_marker(const char *fs, char *err, size_t errn) {
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER ".off", fs);
	if (unlink(p) && stat(p, &st) == 0)
		return fb_err(err, errn, "tidak bisa menghapus penanda .off");
	return 0;
}
/* matikan tanpa menghapus (berlaku load misi berikutnya) */
static int fb_disable(const char *fs, char *err, size_t errn) {
	char p[1200]; struct stat st;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER, fs);
	if (stat(p, &st) || !S_ISDIR(st.st_mode)) return 0;
	snprintf(p, sizeof p, "%s/repatch/" FB_MOD_FOLDER ".off", fs);
	const int fd = open(p, O_WRONLY | O_CREAT, 0644);
	if (fd < 0) return fb_err(err, errn, "tidak bisa membuat penanda .off");
	close(fd);
	return 0;
}

/* ---------------- sumber save terbaru + isolasi save ----------------
 * Nelliel 2026-12-20: shortcut/Free Battle selalu memakai save
 * TERBARU di fs/savedata0 (termasuk kostum/aksesori/rambut dressing
 * room). Backup lama tidak pernah dipulihkan/di-rollback otomatis
 * dan tidak ada prompt restore yang membuang progres. Backup isolasi
 * hanya salinan pengaman sekali-buat (tidak menimpa yang ada, tidak
 * pernah jadi sumber load); sumber load selalu savedata0. */
typedef struct {
	int present;          /* fs/savedata0 ada sebagai folder */
	int files;            /* jumlah file di dalamnya (termasuk .slotN) */
	long long bytes;      /* total ukuran file */
	long long newest_mtime; /* mtime file terbaru, detik epoch; 0 = tidak ada */
	int backup_present;   /* fs/freebattle-save-backup ada (diabaikan sbg sumber) */
} FbSaveSource;
static void fb_save_source_walk(const char *path, FbSaveSource *out) {
	struct stat st;
	if (lstat(path, &st)) return;
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path); if (!d) return;
		struct dirent *e;
		while ((e = readdir(d))) {
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			char p[1200]; snprintf(p, sizeof p, "%s/%s", path, e->d_name);
			fb_save_source_walk(p, out);
		}
		closedir(d);
		return;
	}
	if (!S_ISREG(st.st_mode)) return;
	out->files++;
	out->bytes += (long long)st.st_size;
	if ((long long)st.st_mtime > out->newest_mtime)
		out->newest_mtime = (long long)st.st_mtime;
}
/* Metadata saja (tanpa isi save) untuk log bukti sumber save.
 * Fungsi ini hanya membaca stat: tidak menulis/menghapus/memulihkan
 * apa pun, jadi pilihan dressing room di save terbaru tidak berubah. */
static void fb_save_source_info(const char *fs, FbSaveSource *out) {
	memset(out, 0, sizeof *out);
	char save[1200], backup[1200]; struct stat st;
	snprintf(save, sizeof save, "%s/savedata0", fs);
	snprintf(backup, sizeof backup, "%s/freebattle-save-backup", fs);
	out->backup_present = !stat(backup, &st) && S_ISDIR(st.st_mode);
	if (stat(save, &st) || !S_ISDIR(st.st_mode)) return;
	out->present = 1;
	fb_save_source_walk(save, out);
}
static int fb_copy_tree(const char *src, const char *dst, char *err, size_t errn) {
	struct stat st;
	if (stat(src, &st)) return fb_err(err, errn, "sumber backup save tidak ada");
	if (S_ISDIR(st.st_mode)) {
		if (fb_mkdir_p(dst)) return fb_err(err, errn, "tidak bisa membuat folder backup save");
		DIR *d = opendir(src); if (!d) return fb_err(err, errn, "tidak bisa membaca savedata0");
		struct dirent *e; int rc = 0;
		while (!rc && (e = readdir(d))) {
			/* v132: hanya "." dan ".." yang dilewati. savedata0 berisi
			 * metadata .slotN; melewatkan dotfile membuat backup tidak
			 * lengkap dan restore Java menghapus .slotN -> save hilang
			 * dari daftar game. */
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			char s2[1200], d2[1200];
			snprintf(s2, sizeof s2, "%s/%s", src, e->d_name);
			snprintf(d2, sizeof d2, "%s/%s", dst, e->d_name);
			rc = fb_copy_tree(s2, d2, err, errn);
		}
		closedir(d);
		return rc;
	}
	size_t len; uint8_t *data = fb_read_whole(src, "file save", &len, err, errn);
	if (!data) return -1;
	const int rc = fb_write_atomic(dst, data, len, err, errn);
	free(data);
	return rc;
}
static void fb_delete_tree(const char *path) {
	struct stat st;
	if (lstat(path, &st)) return;
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		if (d) {
			struct dirent *e;
			while ((e = readdir(d))) {
				if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
				char p[1200]; snprintf(p, sizeof p, "%s/%s", path, e->d_name);
				fb_delete_tree(p);
			}
			closedir(d);
		}
	}
	rmdir(path); unlink(path);
}
/* 1 = backup baru dibuat, 0 = sudah ada / tidak ada savedata0, -1 = gagal */

/* ---------------- pemilih slot save panel preload ----------------
 * Port native FreeBattleStore.saveSlots() (Java): marker
 * fs/savedata0/.slotN (N 0..255) berisi SceAppUtilSaveData
 * SlotParam 0x34c byte: title +0x4 (64), subTitle +0x44
 * (128), modifiedTime +0x30c (u16 LE tahun/bulan/tanggal/
 * jam/menit/detik). Marker kosong/param tidak valid: tanggal
 * dari mtime file. Hanya membaca stat+param, tidak menulis
 * save apa pun. Urutan terbaru dulu, tie id terkecil --
 * persis default launcher (slot[0] = terbaru). */
#define FB_SAVE_SLOT_MAX 64
typedef struct {
	int id;
	char title[64];
	char sub[128];
	char date[20];        /* "yyyy-MM-dd HH:mm:ss" */
	long long sort_key;   /* epoch detik untuk urutan terbaru */
} FbSaveSlot;
static int fb_slot_u16le(const uint8_t *b, size_t off) {
	return b[off] | (b[off + 1] << 8);
}
/* Teks param seperti Java slotText/apputil slot_text: UTF-8,
 * atau UTF-16LE bila byte pertama bukan NUL dan kedua NUL;
 * berhenti di NUL, whitespace diringkas satu spasi. */
static void fb_slot_text(const uint8_t *b, size_t off, size_t len,
                         char *out, size_t outn) {
	size_t n = 0;
	int wide = len >= 2 && b[off] != 0 && b[off + 1] == 0;
	for (size_t i = 0; i < len; i += wide ? 2 : 1) {
		unsigned u = wide ? (unsigned)fb_slot_u16le(b, off + i)
		                  : b[off + i];
		if (!u) break;
		if (u == '\r' || u == '\n' || u == '\t') u = ' ';
		if (u == ' ' && (!n || out[n - 1] == ' ')) continue;
		if (u > 0x7f) {   /* UTF-8 dua byte cukup untuk label */
			if (n + 2 >= outn) break;
			out[n++] = (char)(0xc0 | (u >> 6));
			out[n++] = (char)(0x80 | (u & 0x3f));
		} else {
			if (n + 1 >= outn) break;
			out[n++] = (char)u;
		}
	}
	while (n && out[n - 1] == ' ') n--;
	out[n] = 0;
}
/* Hari sejak epoch (algoritma civil Howard Hinnant) untuk
 * sort_key tanggal param tanpa zona waktu lokal: urutan
 * relatif antar slot saja yang penting, sama seperti Java. */
static long long fb_civil_epoch(int y, int mo, int d,
                                int h, int mi, int sec) {
	y -= mo <= 2;
	const long long era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = (unsigned)(y - era * 400);
	const unsigned doy = (153u * (mo > 2 ? mo - 3 : mo + 9) + 2) / 5 + d - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	const long long days = era * 146097 + (long long)doe - 719468;
	return days * 86400 + h * 3600 + mi * 60 + sec;
}
static int fb_save_slot_cmp(const void *a, const void *b) {
	const FbSaveSlot *x = (const FbSaveSlot *)a;
	const FbSaveSlot *y = (const FbSaveSlot *)b;
	if (x->sort_key != y->sort_key)
		return x->sort_key < y->sort_key ? 1 : -1;
	return x->id - y->id;
}
/* Isi out[0..max) slot yang ada, kembalikan jumlahnya. */
static int fb_save_slots(const char *fs, FbSaveSlot *out, int max) {
	if (!out || max <= 0) return 0;
	if (max > FB_SAVE_SLOT_MAX) max = FB_SAVE_SLOT_MAX;
	/* Kumpulkan semua (<=256) dulu baru urutkan: cap max tidak
	 * boleh memotong slot terbaru hanya karena urutan readdir. */
	static FbSaveSlot all[256];
	FbSaveSlot *dst = all;
	char dir[1200]; snprintf(dir, sizeof dir, "%s/savedata0", fs);
	DIR *d = opendir(dir);
	if (!d) return 0;
	int n = 0;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (strncmp(e->d_name, ".slot", 5)) continue;
		char *end; long id = strtol(e->d_name + 5, &end, 10);
		if (*end || end == e->d_name + 5 || id < 0 || id >= 256)
			continue;
		char path[1200];
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		struct stat st;
		if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
		{ char data[1200]; struct stat dst_st;
		  snprintf(data, sizeof data, "%s/savedata%03ld.dat", dir, id);
		  if (stat(data, &dst_st) || !S_ISREG(dst_st.st_mode)
		      || dst_st.st_size <= 0) continue; }
		if (n >= 256) continue;
		FbSaveSlot *sl = &dst[n];
		memset(sl, 0, sizeof *sl);
		sl->id = (int)id;
		uint8_t param[0x34c]; memset(param, 0, sizeof param);
		FILE *f = fopen(path, "rb");
		if (f) { size_t got = fread(param, 1, sizeof param, f); (void)got; fclose(f); }
		fb_slot_text(param, 0x4, 64, sl->title, sizeof sl->title);
		fb_slot_text(param, 0x44, 128, sl->sub, sizeof sl->sub);
		const int y = fb_slot_u16le(param, 0x30c);
		const int mo = fb_slot_u16le(param, 0x30e);
		const int dd = fb_slot_u16le(param, 0x310);
		const int h = fb_slot_u16le(param, 0x312);
		const int mi = fb_slot_u16le(param, 0x314);
		const int sec = fb_slot_u16le(param, 0x316);
		if (y >= 2000 && y <= 2100 && mo >= 1 && mo <= 12 &&
		    dd >= 1 && dd <= 31 && h < 24 && mi < 60 && sec < 60) {
			snprintf(sl->date, sizeof sl->date,
			         "%04d-%02d-%02d %02d:%02d:%02d",
			         y, mo, dd, h, mi, sec);
			sl->sort_key = fb_civil_epoch(y, mo, dd, h, mi, sec);
		} else {
			const time_t mt = st.st_mtime;
			struct tm tmv;
			if (localtime_r(&mt, &tmv))
				strftime(sl->date, sizeof sl->date,
				         "%Y-%m-%d %H:%M:%S", &tmv);
			else
				snprintf(sl->date, sizeof sl->date, "%s", "-");
			sl->sort_key = (long long)mt;
		}
		n++;
	}
	closedir(d);
	qsort(all, (size_t)n, sizeof *all, fb_save_slot_cmp);
	if (n > max) n = max;
	memcpy(out, all, (size_t)n * sizeof *out);
	return n;
}

static int fb_backup_save_if_none(const char *fs, char *err, size_t errn) {
	char save[1200], backup[1200], staging[1200]; struct stat st;
	snprintf(save, sizeof save, "%s/savedata0", fs);
	snprintf(backup, sizeof backup, "%s/freebattle-save-backup", fs);
	if (!stat(backup, &st) && S_ISDIR(st.st_mode)) return 0;
	if (stat(save, &st) || !S_ISDIR(st.st_mode)) return 0;
	snprintf(staging, sizeof staging, "%s/.freebattle-save-staging", fs);
	fb_delete_tree(staging);
	if (fb_copy_tree(save, staging, err, errn)) { fb_delete_tree(staging); return -1; }
	if (rename(staging, backup)) {
		fb_delete_tree(staging);
		return fb_err(err, errn, "tidak bisa memasang backup save");
	}
	return 1;
}
#endif
