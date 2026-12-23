/* Free Battle in-game (runtime/ui/freebattle.h, port FreeBattleStore.java):
 * fixture sintetis filename.bin + Chunk00.bin/.tpk berisi arcade.bin
 * (175 record, unit misi valid) + placement arena pl05/pl15, lalu
 * fb_apply/fb_disable/fb_current/fb_backup_save_if_none diverifikasi
 * byte-per-byte termasuk penghapusan placement basi karakter lain.
 * Build: cc -O1 -g -Wall -I ../ui freebattle_test.c */
int repatch_dlc_daidoji_ready_shared;
int repatch_dlc_rin_ready_shared;
int repatch_dlc_ayame_ready_shared;
int repatch_dlc_ayane29_ready_shared;
int repatch_dlc_sonsaku_ready_shared;
int repatch_dlc_ryofu_ready_shared;
int repatch_dlc_kanu_ready_shared;
int repatch_dlc_naraku_ready_shared;
int repatch_dlc_kagura_ready_shared;
#include "freebattle.h"
#include <assert.h>

static char T[512];
static int fails;
static void check(const char *what, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) fails++;
}
static void putn(const char *rel, const void *data, size_t len) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	for (char *q = p + strlen(T) + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; }
	FILE *f = fopen(p, "wb"); assert(f); assert(fwrite(data, 1, len, f) == len); fclose(f);
}
static uint8_t *getn(const char *rel, size_t *len) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	FILE *f = fopen(p, "rb"); if (!f) { *len = 0; return NULL; }
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	uint8_t *b = malloc(n ? n : 1); assert(fread(b, 1, n, f) == (size_t)n); fclose(f);
	*len = (size_t)n; return b;
}
static int exists(const char *rel) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	struct stat st; return !stat(p, &st);
}
static void wr32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }

/* arcade.bin sintetis: 175 record, unit 92 byte sesudah tabel;
 * unit misi m: id=m grup=m/5 sub=m%5 stage=bg3 pemain=m/5 */
#define ARCADE_LEN (4 + 175 * 24 + 175 * 92)
static void make_arcade(uint8_t *a) {
	memset(a, 0, ARCADE_LEN);
	wr32(a, 175);
	for (int m = 0; m < 175; m++) {
		const size_t rec = 4 + (size_t)m * 24;
		const size_t unit = 4 + 175 * 24 + (size_t)m * 92;
		wr32(a + rec, (uint32_t)unit); wr32(a + rec + 12, 1);
		fb_wr16(a, unit, m); fb_wr16(a, unit + 2, m / 5); fb_wr16(a, unit + 4, m % 5);
		fb_wr16(a, unit + 16, 3); fb_wr16(a, unit + 32, m / 5);
	}
}
/* placement arena sintetis: root CAT 1 anak, node plain 5 leaf di 32,
 * leaf0 header (0,5,2,count=2): record0 spawn pemain 255, record1 boss */
#define PL_LEN (32 + 64 + 64 + 16 + 2 * 128 + 64 + 16 + 3 * 128)   /* + leaf1 zako v142 */
static void make_placement(uint8_t *p, int boss) {
	memset(p, 0, PL_LEN);
	wr32(p, 1); wr32(p + 4, 1); wr32(p + 32, 0); wr32(p + 36, 5);
	wr32(p + 52, 64);                       /* off0: leaf0 sesudah header 64 */
	wr32(p + 72, 64 + 16 + 2 * 128);        /* size0 */
	wr32(p + 56, 64 + 64 + 16 + 2 * 128);   /* off1: leaf1 zako sesudah leaf0 (v142) */
	wr32(p + 76, 64 + 16 + 3 * 128);        /* size1: 3 record zako */
	const size_t leaf = 32 + 64 + 64;
	wr32(p + leaf, 0); wr32(p + leaf + 4, 5); wr32(p + leaf + 8, 2); wr32(p + leaf + 12, 2);
	fb_wr16(p, leaf + 16 + 40, 255); fb_wr16(p, leaf + 16 + 48, 255);
	fb_wr16(p, leaf + 16 + 128 + 40, boss); fb_wr16(p, leaf + 16 + 128 + 48, boss);
	const size_t leaf1 = 32 + (64 + 64 + 16 + 2 * 128) + 64;
	wr32(p + leaf1, 0); wr32(p + leaf1 + 4, 5); wr32(p + leaf1 + 8, 2); wr32(p + leaf1 + 12, 3);
	for (int i = 0; i < 3; i++) wr32(p + leaf1 + 16 + (size_t)i * 128 + 36, 1);
}

int main(void) {
	char tmpl[] = "/tmp/freebattle-test-XXXXXX";
	assert(mkdtemp(tmpl)); snprintf(T, sizeof T, "%s", tmpl);
	char fs[600]; snprintf(fs, sizeof fs, "%s/fs", T);

	/* fixture: Chunk00 = arcade[0,ARCADE) pl01[ARCADE,+PL) pl15[...] */
	static uint8_t arcade[ARCADE_LEN], pl05[PL_LEN], pl15[PL_LEN];
	make_arcade(arcade); make_placement(pl05, 0); make_placement(pl15, 1); /* arena misi Homura 1 pl05 boss Asuka */
	static const struct { const char *name; int index; } names[] = {
		{"Binary/Mission/arcade.bin", 0},
		{"Placement/pl05/ac000.cat", 1},
		{"Placement/pl15/ac000.cat", 2},
	};
	uint8_t fn[1024] = {0}; const int nn = 3;
	wr32(fn + 4, nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("fs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + 3 * 16] = {0}; wr64(bin + 8, 3);
	const uint64_t sizes[3] = {ARCADE_LEN, PL_LEN, PL_LEN};
	uint64_t off = 0;
	for (int i = 0; i < 3; i++) { wr64(bin + 16 + i * 16, sizes[i]); wr64(bin + 24 + i * 16, off); off += sizes[i]; }
	putn("fs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	{
		uint8_t *tpk = malloc(off);
		memcpy(tpk, arcade, ARCADE_LEN);
		memcpy(tpk + ARCADE_LEN, pl05, PL_LEN);
		memcpy(tpk + ARCADE_LEN + PL_LEN, pl15, PL_LEN);
		putn("fs/app0/tpk/Chunk00.tpk", tpk, off); free(tpk);
	}

	char err[256]; FbResult r; FbConfig c;
	fb_current(fs, &c);
	check("awal: belum ada overlay", !c.present && !c.enabled);

	/* apply Ikaruga vs Miyabi bg12 */
	check("apply Ikaruga vs Miyabi bg12", fb_apply(fs, 1, 15, 12, &r, err, sizeof err) == 0);
	check("result: mission 25, old enemy Asuka(0), old stage bg3",
	      r.mission == 25 && r.old_enemy == 0 && r.old_stage == 3
	      && r.arcade_bytes == ARCADE_LEN && r.placement_bytes == PL_LEN);
	size_t len; uint8_t *got = getn("fs/repatch/005-freebattle/Binary/Mission/arcade.bin", &len);
	const size_t unit5 = 4 + 175 * 24 + 25 * 92;
	check("arcade overlay: ukuran sama, stage misi5=bg12, misi lain utuh",
	      got && len == ARCADE_LEN && fb_rd16s(got, unit5 + 16) == 12
	      && fb_rd16s(got, unit5 + 92 + 16) == 3 && fb_rd16s(got, unit5 + 32) == 1);
	free(got);
	got = getn("fs/repatch/005-freebattle/Placement/pl05/ac000.cat", &len);
	const size_t leaf = 32 + 64 + 64;
	check("placement pl05: boss=Miyabi(15) di +40/+48, spawn pemain utuh",
	      got && len == PL_LEN && fb_rd16s(got, leaf + 16 + 128 + 40) == 15
	      && fb_rd16s(got, leaf + 16 + 128 + 48) == 15
	      && fb_rd16s(got, leaf + 16 + 40) == 255);
	free(got);
	fb_current(fs, &c);
	check("current: present+enabled Ikaruga/Miyabi/bg12",
	      c.present && c.enabled && c.player == 1 && c.enemy == 15 && c.stage == 12);
	check("mod.json + freebattle.json ada, .off tidak ada",
	      exists("fs/repatch/005-freebattle/mod.json")
	      && exists("fs/repatch/005-freebattle/freebattle.json")
	      && !exists("fs/repatch/005-freebattle.off"));

	/* ganti karakter: Miyabi vs Ikaruga bg21 -- placement pl01 basi hilang */
	check("apply Miyabi vs Ikaruga bg21", fb_apply(fs, 15, 1, 21, &r, err, sizeof err) == 0);
	check("placement tetap arena Homura pl05, pl15 tidak ada (v151)",
	      exists("fs/repatch/005-freebattle/Placement/pl05/ac000.cat")
	      && !exists("fs/repatch/005-freebattle/Placement/pl15/ac000.cat"));
	got = getn("fs/repatch/005-freebattle/Binary/Mission/arcade.bin", &len);
	const size_t unit75 = unit5;
	check("arcade: stage misi75=bg21, misi5 kembali bg3 (ekstrak asli)",
	      got && fb_rd16s(got, unit75 + 16) == 21 && fb_rd16s(got, unit5 + 32) == 15);
	free(got);

	/* guard: stage/musuh/pemain tidak valid ditolak, overlay lama utuh */
	check("stage bg19 ditolak", fb_apply(fs, 15, 1, 19, &r, err, sizeof err) != 0);
	check("enemy 25 ditolak belum siap", fb_apply(fs, 15, 25, 21, &r, err, sizeof err) != 0);
	check("enemy 26/28/29/30/32/33/34 ditolak belum siap, Sayuri27 diterima roster",
	      fb_apply(fs, 15, 26, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 28, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 29, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 30, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 32, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 33, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 34, 21, &r, err, sizeof err) != 0 &&
	      FB_CHAR_N == 35 &&
	      fb_char_ok(27) && !strcmp(fb_char_names[27], "Sayuri") &&
	      !fb_char_ok(25) && !strcmp(fb_char_names[25], "Daidoji") &&
	      !fb_char_ok(26) && !strcmp(fb_char_names[26], "Rin") &&
	      !fb_char_ok(29) && !strcmp(fb_char_names[29], "Ayane") &&
	      !fb_char_ok(30) && !strcmp(fb_char_names[30], "Sonsaku") &&
	      !fb_char_ok(31) && !strcmp(fb_char_names[31], "Ryofu") &&
	      !fb_char_ok(32) && !strcmp(fb_char_names[32], "Kan'u") &&
	      !fb_char_ok(33) && !strcmp(fb_char_names[33], "Naraku") &&
	      !fb_char_ok(34) && !strcmp(fb_char_names[34], "True Kagura"));
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 1, __ATOMIC_RELEASE);
	check("siap: enemy 25/32/33/34 diterima fb_apply",
	      fb_char_ok(25) && fb_char_ok(32) && fb_char_ok(33) &&
	      fb_char_ok(34) &&
	      fb_apply(fs, 15, 25, 21, &r, err, sizeof err) == 0 &&
	      fb_apply(fs, 15, 32, 21, &r, err, sizeof err) == 0 &&
	      fb_apply(fs, 15, 33, 21, &r, err, sizeof err) == 0 &&
	      fb_apply(fs, 15, 34, 21, &r, err, sizeof err) == 0 &&
	      fb_apply(fs, 34, 33, 21, &r, err, sizeof err) == 0);
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 0, __ATOMIC_RELEASE);
	check("OFF lagi: enemy 25/32/33/34 ditolak, pulih config lama",
	      fb_apply(fs, 15, 25, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 32, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 33, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 34, 21, &r, err, sizeof err) != 0 &&
	      fb_apply(fs, 15, 1, 21, &r, err, sizeof err) == 0);
	/* vc211 semua pl25-34 siap: player/enemy/mirror diterima;
	 * ready-mask parsial log HP {25,26,28,29,30,32}: pesan
	 * ikut mask sebenarnya, tanpa label siap statis. */
	{
		int *flags[10] = {
			&repatch_dlc_daidoji_ready_shared,
			&repatch_dlc_rin_ready_shared, 0,
			&repatch_dlc_ayame_ready_shared,
			&repatch_dlc_ayane29_ready_shared,
			&repatch_dlc_sonsaku_ready_shared,
			&repatch_dlc_ryofu_ready_shared,
			&repatch_dlc_kanu_ready_shared,
			&repatch_dlc_naraku_ready_shared,
			&repatch_dlc_kagura_ready_shared };
		for (int i = 0; i < 10; i++)
			if (flags[i])
				__atomic_store_n(flags[i], 1,
				                 __ATOMIC_RELEASE);
		int all = 1;
		for (int id = 25; id <= 34; id++)
			all = all && fb_char_ok(id) &&
			      fb_apply(fs, id, 15, 21, &r, err,
			               sizeof err) == 0 &&
			      fb_apply(fs, 15, id, 21, &r, err,
			               sizeof err) == 0 &&
			      fb_apply(fs, id, id, 21, &r, err,
			               sizeof err) == 0;
		char ready[64]; fb_ready_list(ready, sizeof ready);
		check("vc211 pl25-34 siap: player/enemy/mirror semua diterima",
		      all && !strcmp(ready,
		                     "25,26,27,28,29,30,31,32,33,34"));
		__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_naraku_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_kagura_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		fb_ready_list(ready, sizeof ready);
		const int rej = fb_apply(fs, 31, 26, 21, &r, err,
		                         sizeof err);
		check("vc211 mask {25,26,28,29,30,32}: Ryofu ditolak label dinamis",
		      rej != 0 &&
		      !strcmp(ready, "25,26,27,28,29,30,32") &&
		      strstr(err, "31 (Ryofu) belum siap") &&
		      strstr(err, "DLC siap: 25,26,27,28,29,30,32") &&
		      !strstr(err, "Ryofu31-siap") &&
		      fb_apply(fs, 30, 29, 21, &r, err,
		               sizeof err) == 0);
		for (int i = 0; i < 10; i++)
			if (flags[i])
				__atomic_store_n(flags[i], 0,
				                 __ATOMIC_RELEASE);
		check("vc211 mask kosong lagi: pl31 ditolak, base jalan",
		      fb_apply(fs, 31, 15, 21, &r, err,
		               sizeof err) != 0 &&
		      fb_apply(fs, 15, 1, 21, &r, err,
		               sizeof err) == 0);
	}
	check("player -1 ditolak", fb_apply(fs, -1, 1, 21, &r, err, sizeof err) != 0);
	fb_current(fs, &c);
	check("sesudah gagal: config lama utuh", c.enabled && c.player == 15 && c.stage == 21);

	/* disable / enable lagi lewat apply */
	check("disable", fb_disable(fs, err, sizeof err) == 0);
	fb_current(fs, &c);
	check("current: present tapi mati", c.present && !c.enabled);
	check("apply lagi menyalakan (tanpa .off)",
	      fb_apply(fs, 15, 1, 21, &r, err, sizeof err) == 0
	      && !exists("fs/repatch/005-freebattle.off"));

	/* v170: lapisan update tidak pernah dipakai ekstraksi (cermin
	 * Java) -- arcade longgar + filename.bin patch diabaikan, selalu
	 * Chunk base (tabel patch tidak koheren eboot base) */
	{
		static uint8_t upd[ARCADE_LEN]; make_arcade(upd);
		fb_wr16(upd, unit5 + 16, 7);   /* stage lama dari update = bg7 */
		putn("fs/repatch/00-update/Binary/Mission/arcade.bin", upd, ARCADE_LEN);
		putn("fs/repatch/00-update/Fnames/filename.bin", "GARBAGE!", 8);
		check("apply dengan 00-update longgar+index patch",
		      fb_apply(fs, 1, 15, 12, &r, err, sizeof err) == 0);
		check("old_stage tetap Chunk base (bg3), bukan update (bg7)",
		      r.old_stage == 3 && r.arcade_bytes == ARCADE_LEN);
		char p[1024]; snprintf(p, sizeof p, "%s/fs/repatch/00-update.off", T);
		FILE *f = fopen(p, "wb"); fclose(f);
		check("00-update .off: tetap Chunk base",
		      fb_apply(fs, 1, 15, 12, &r, err, sizeof err) == 0 && r.old_stage == 3);
	}

	/* isolasi save: backup sekali, tidak menimpa */
	putn("fs/savedata0/save.bin", "SAVE1", 5);
	putn("fs/savedata0/.slot4", "SLOT4", 5);   /* v132 metadata slot */
	putn("fs/savedata0/.slot10", "SYS", 3);
	check("backup save dibuat", fb_backup_save_if_none(fs, err, sizeof err) == 1);
	putn("fs/savedata0/save.bin", "SAVE2", 5);
	check("backup kedua tidak menimpa", fb_backup_save_if_none(fs, err, sizeof err) == 0);
	got = getn("fs/freebattle-save-backup/save.bin", &len);
	check("isi backup = SAVE1", got && len == 5 && !memcmp(got, "SAVE1", 5));
	free(got);
	got = getn("fs/freebattle-save-backup/.slot4", &len);
	check("v132 backup memuat .slot4 (dotfile tidak dilewati)",
	      got && len == 5 && !memcmp(got, "SLOT4", 5));
	free(got);
	check("v132 backup memuat .slot10", exists("fs/freebattle-save-backup/.slot10"));

	/* Save terbaru: sumber = savedata0 (SAVE2 + kostum dressing),
	 * backup lama (SAVE1) diabaikan; info hanya metadata, nol tulis. */
	{
		putn("fs/savedata0/costume.dat", "COSTUME-NEW", 11);
		FbSaveSource src; fb_save_source_info(fs, &src);
		check("save-source present/files/bytes/backup",
		      src.present && src.files == 4 && src.bytes == 5 + 5 + 3 + 11 &&
		      src.newest_mtime > 0 && src.backup_present);
		got = getn("fs/savedata0/save.bin", &len);
		check("save-source tidak mengubah save terbaru (SAVE2 utuh)",
		      got && len == 5 && !memcmp(got, "SAVE2", 5));
		free(got);
		got = getn("fs/savedata0/costume.dat", &len);
		check("save-source kostum dressing terbaru utuh",
		      got && len == 11 && !memcmp(got, "COSTUME-NEW", 11));
		free(got);
		got = getn("fs/freebattle-save-backup/save.bin", &len);
		check("save-source backup lama tidak disentuh/dipakai",
		      got && len == 5 && !memcmp(got, "SAVE1", 5));
		free(got);
		FbSaveSource none; fb_save_source_info("fs-tidak-ada", &none);
		check("save-source tanpa savedata0 = present 0",
		      !none.present && none.files == 0 && !none.backup_present);
	}


	/* Pemilih slot save panel preload: .slotN param dibaca
	 * seperti Java, terbaru dulu (default), nama invalid dan
	 * slot >=256 diabaikan, tanpa savedata0 = 0 slot. */
	{
		static uint8_t param[0x34c];
		memset(param, 0, sizeof param);
		memcpy(param + 0x4, "Senran Save", 11);
		memcpy(param + 0x44, "Homura", 6);
		fb_wr16(param, 0x30c, 2026); fb_wr16(param, 0x30e, 12);
		fb_wr16(param, 0x310, 20); fb_wr16(param, 0x312, 10);
		fb_wr16(param, 0x314, 30); fb_wr16(param, 0x316, 5);
		putn("fs2/savedata0/.slot2", param, sizeof param);
		memset(param, 0, sizeof param);
		memcpy(param + 0x4, "Save Lama", 9);
		fb_wr16(param, 0x30c, 2025); fb_wr16(param, 0x30e, 1);
		fb_wr16(param, 0x310, 2); fb_wr16(param, 0x312, 3);
		fb_wr16(param, 0x314, 4); fb_wr16(param, 0x316, 5);
		putn("fs2/savedata0/.slot9", param, sizeof param);
		putn("fs2/savedata0/savedata002.dat", "S2", 2);
		putn("fs2/savedata0/savedata009.dat", "S9", 2);
		/* v185 oracle: slot10 system termuda, sysdata saja */
		memset(param, 0, sizeof param);
		memcpy(param + 0x4, "System Save Data", 16);
		fb_wr16(param, 0x30c, 2026); fb_wr16(param, 0x30e, 12);
		fb_wr16(param, 0x310, 20); fb_wr16(param, 0x312, 14);
		fb_wr16(param, 0x314, 40); fb_wr16(param, 0x316, 21);
		putn("fs2/savedata0/.slot10", param, sizeof param);
		putn("fs2/savedata0/sysdata010.dat", "SYS", 3);
		putn("fs2/savedata0/.slot256", "X", 1);
		putn("fs2/savedata0/.slotabc", "X", 1);
		putn("fs2/savedata0/save.bin", "DATA", 4);
		char fs2[600]; snprintf(fs2, sizeof fs2, "%s/fs2", T);
		FbSaveSlot slots[FB_SAVE_SLOT_MAX];
		const int n = fb_save_slots(fs2, slots, FB_SAVE_SLOT_MAX);
		check("slot preload: 2 slot valid, terbaru dulu default",
		      n == 2 && slots[0].id == 2 && slots[1].id == 9);
		check("slot preload: title/sub/tanggal terbaca",
		      !strcmp(slots[0].title, "Senran Save") &&
		      !strcmp(slots[0].sub, "Homura") &&
		      !strcmp(slots[0].date, "2026-12-20 10:30:05") &&
		      !strcmp(slots[1].date, "2025-01-02 03:04:05") &&
		      slots[0].sort_key > slots[1].sort_key);
		check("v185 slot10 system tersingkir, default save game termuda",
		      n == 2 && slots[0].id == 2);
		putn("fs2/savedata0/savedata010.dat", "S10", 3);
		{ FbSaveSlot s10[FB_SAVE_SLOT_MAX];
		  const int n10 = fb_save_slots(fs2, s10, FB_SAVE_SLOT_MAX);
		  check("v185 slot10 loadable termuda tetap default",
		        n10 == 3 && s10[0].id == 10); }
		check("slot preload: tanpa savedata0 = 0",
		      fb_save_slots("fs-tidak-ada", slots,
		                    FB_SAVE_SLOT_MAX) == 0);
		got = getn("fs2/savedata0/save.bin", &len);
		check("slot preload: scan tidak menulis save",
		      got && len == 4 && !memcmp(got, "DATA", 4));
		free(got);
	}

	printf("%s (%d gagal)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
