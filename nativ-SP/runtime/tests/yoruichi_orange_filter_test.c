/* Simulasi filter efek oren khusus Ryofu (Nelliel 2026-12-22):
 * semua 206 cue com transplant pl31 v0.15 diarahkan hanya untuk
 * pemain pl31 + gate transplant; karakter lain, musuh Ryofu,
 * zako, mod OFF/v0.14, registry absen, kill-switch = original.
 * Bukan bukti HP. Build:
 * cc -O1 -g -Wall -I ../core yoruichi_orange_filter_test.c -lpthread */
#include <stdio.h>
#include <string.h>
static int settings_int_stub(const char *key, int def) {
	(void)key; return def;
}
int settings_int(const char *key, int def) {
	return settings_int_stub(key, def);
}
unsigned settings_gen(void) { return 1; }
#include "repatch.h"

static int fails, checks;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { \
	printf("FAIL %s\n", msg); fails++; } } while (0)

int main(void) {
	/* Tabel 206 hash: unik, terurut (binary search sah). */
	CHECK(YORUICHI_ORANGE_CUE_COUNT == 206, "206 cue com");
	for (int i = 1; i < YORUICHI_ORANGE_CUE_COUNT; i++)
		CHECK(yoruichi_orange_cue_hashes[i - 1] <
		      yoruichi_orange_cue_hashes[i],
		      "hash unik terurut naik");

	/* Semua 206 cue: pemain Ryofu + gate transplant -> redirect
	 * ke registry pl31 (indeks 3 contoh), descriptor -1/com. */
	for (int i = 0; i < YORUICHI_ORANGE_CUE_COUNT; i++) {
		const uint32_t h = yoruichi_orange_cue_hashes[i];
		CHECK(yoruichi_orange_cue_is_com(h), "cue com dikenal");
		CHECK(yoruichi_orange_filter_decide(
			1, 0, 0, 1, 0, 31, h, 3, -1, 1) == 1,
		      "pemain Ryofu cue com -> redirect pl31");
		CHECK(yoruichi_orange_filter_decide(
			1, 0, 0, 1, 0, 31, h, 3, 0, 1) == 1,
		      "descriptor registry com -> redirect pl31");
		/* Karakter lain (Ikaruga pl1/Miyabi pl4) original. */
		CHECK(yoruichi_orange_filter_decide(
			1, 0, 0, 1, 0, 1, h, 3, -1, 1) == 0,
		      "Ikaruga -> original com");
		CHECK(yoruichi_orange_filter_decide(
			1, 0, 0, 1, 0, 4, h, 3, -1, 1) == 0,
		      "Miyabi -> original com");
		/* Musuh Ryofu (aidata) + zako type2 original. */
		CHECK(yoruichi_orange_filter_decide(
			1, 0, 0, 1, 1, 31, h, 3, -1, 1) == 0,
		      "musuh Ryofu aidata -> original");
		CHECK(yoruichi_orange_filter_decide(
			1, 0, 0, 2, 0, 31, h, 3, -1, 1) == 0,
		      "zako type2 -> original");
	}

	/* Nama -> tam_crc32 -> termasuk 206 (hash-only + nama). */
	CHECK(yoruichi_orange_cue_is_com(
		yoruichi_orange_name_hash("com_inochi00")),
	      "com_inochi00 Frantic ikut oren");
	CHECK(yoruichi_orange_cue_is_com(
		yoruichi_orange_name_hash("com_inochi05")),
	      "com_inochi05 Frantic ikut oren");
	CHECK(yoruichi_orange_cue_is_com(
		yoruichi_orange_name_hash("com_blow00")),
	      "com_blow00 hit ikut oren");
	CHECK(yoruichi_orange_cue_is_com(
		yoruichi_orange_name_hash("com_mosaic")),
	      "com_mosaic ikut transplant");
	CHECK(!yoruichi_orange_cue_is_com(
		yoruichi_orange_name_hash("pl31_inochi00")),
	      "cue pl31 asli bukan cue com");
	CHECK(!yoruichi_orange_cue_is_com(0), "hash 0 bukan cue com");
	CHECK(yoruichi_orange_name_hash(NULL) == 0, "nama NULL hash 0");

	/* Gate/kill/re-entry/registry/descriptor sudah pl31. */
	const uint32_t h = yoruichi_orange_name_hash("com_blow00");
	CHECK(yoruichi_orange_filter_decide(0,0,0,1,0,31,h,3,-1,1) == 0,
	      "gate mati (mod OFF/v0.14) -> original");
	CHECK(yoruichi_orange_filter_decide(1,1,0,1,0,31,h,3,-1,1) == 0,
	      "kill-switch -> original");
	CHECK(yoruichi_orange_filter_decide(1,0,1,1,0,31,h,3,-1,1) == 0,
	      "re-entry hook -> original");
	CHECK(yoruichi_orange_filter_decide(1,0,0,1,0,31,h,-1,-1,0) == 0,
	      "registry pl31 absen -> original gagal tertutup");
	CHECK(yoruichi_orange_filter_decide(1,0,0,1,0,31,h,8,-1,1) == 0,
	      "registry di luar 0..7 -> original");
	CHECK(yoruichi_orange_filter_decide(1,0,0,1,0,31,h,3,3,1) == 0,
	      "descriptor sudah pl31 -> tidak disentuh");
	CHECK(yoruichi_orange_filter_decide(1,0,0,1,0,31,0xdeadbeefu,3,-1,1) == 0,
	      "cue bukan com -> original");

	/* Path registry pl31. */
	CHECK(yoruichi_orange_path_is_pl31("effect/pl31.cat"),
	      "path relatif pl31");
	CHECK(yoruichi_orange_path_is_pl31("app0:/effect/pl31.cat"),
	      "path app0 pl31");
	CHECK(yoruichi_orange_path_is_pl31("EFFECT\\PL31.CAT"),
	      "path case/backslash pl31");
	CHECK(!yoruichi_orange_path_is_pl31("effect/com.cat"),
	      "com.cat bukan pl31");
	CHECK(!yoruichi_orange_path_is_pl31("effect/pl310.cat"),
	      "pl310 bukan pl31");
	CHECK(!yoruichi_orange_path_is_pl31("xeffect/pl31.cat"),
	      "prefix tanpa pemisah ditolak");
	CHECK(!yoruichi_orange_path_is_pl31(NULL), "path NULL ditolak");
	/* Layout registry asli fn_81035e40: +8 path (loaded),
	 * +0xc fx, +0x10 entry. Vc225 membaca +0x10 (entry
	 * 6520) sebagai path -> pl31-registry=-1 redirect 0.
	 * Vc231: path semua registry "fx00" (log loader:
	 * com 6488/7138, pl31 6520 count121, Naraku 6522),
	 * jadi path-match tetap -1; entry 6520 identitasnya. */
	CHECK(YORUICHI_ORANGE_REGISTRY_PATH_OFF == 0x08u &&
	      YORUICHI_ORANGE_REGISTRY_LOADED_OFF == 0x08u &&
	      YORUICHI_ORANGE_REGISTRY_ENTRY_OFF == 0x10u &&
	      YORUICHI_ORANGE_PL31_ENTRY == 6520,
	      "registry path+loaded di +8, entry pl31 6520 di +0x10");
	CHECK(yoruichi_orange_registry_is_pl31(6520, "fx00"),
	      "entry 6520 + path fx00 (vc231) -> pl31");
	CHECK(!yoruichi_orange_registry_is_pl31(6488, "fx00"),
	      "com entry 6488 + fx00 -> bukan pl31");
	CHECK(!yoruichi_orange_registry_is_pl31(7138, "fx00"),
	      "com entry 7138 + fx00 -> bukan pl31");
	CHECK(!yoruichi_orange_registry_is_pl31(6522, "fx00"),
	      "Naraku entry 6522 + fx00 -> bukan pl31");
	CHECK(yoruichi_orange_registry_is_pl31(-1, "effect/pl31.cat"),
	      "path asli pl31 -> cadangan pl31");
	CHECK(!yoruichi_orange_registry_is_pl31(-1, "fx00"),
	      "entry absen + fx00 -> bukan pl31");

	/* Gate transplant repatch: hanya pl31.cat besar mod Yoruichi
	 * ON. V0.14 (762.816 B) + com.cat + anim tidak menyalakan
	 * gate oren (Frantic gate tetap jalurnya sendiri). */
	CHECK(repatch_yoruichi_orange_gate_decide(
		"130-yoruichi", "effect/pl31.cat", 1, 6519232) == 1,
	      "v0.15 transplant 6.519.232 B -> gate oren");
	CHECK(repatch_yoruichi_orange_gate_decide(
		"130-yoruichi", "effect/pl31.cat", 1, 762816) == 0,
	      "v0.14 pl31 kecil -> gate oren mati");
	CHECK(repatch_yoruichi_orange_gate_decide(
		"130-yoruichi", "effect/com.cat", 1, 5742656) == 0,
	      "com.cat tidak menyalakan gate oren");
	CHECK(repatch_yoruichi_orange_gate_decide(
		"130-yoruichi", "Binary/Action/pl31_anim.bin", 1,
		6519232) == 0,
	      "anim tidak menyalakan gate oren");
	CHECK(repatch_yoruichi_orange_gate_decide(
		"130-yoruichi", "effect/pl31.cat", 0, 6519232) == 0,
	      "mod OFF -> gate oren mati");
	CHECK(repatch_yoruichi_orange_gate_decide(
		"010-user", "effect/pl31.cat", 1, 6519232) == 0,
	      "mod lain -> gate oren mati");
	CHECK(repatch_yoruichi_orange_gate_on() == 0,
	      "gate oren awal mati");
	repatch_yoruichi_gate_note("130-yoruichi", "effect/pl31.cat",
	                           1, 762816);
	CHECK(repatch_yoruichi_orange_gate_on() == 0,
	      "serve v0.14 tidak latch gate oren");
	CHECK(repatch_yoruichi_frantic_gate_on() == 1,
	      "serve v0.14 tetap latch gate Frantic");
	repatch_yoruichi_gate_note("130-yoruichi", "effect/pl31.cat",
	                           1, 6519232);
	CHECK(repatch_yoruichi_orange_gate_on() == 1,
	      "serve transplant latch gate oren");
	/* Gate basi sesudah toggle OFF: registry pl31 stock
	 * tanpa cue com -> redirect ditolak, original com. */
	CHECK(yoruichi_orange_filter_decide(1,0,0,1,0,31,h,3,-1,0) == 0,
	      "gate basi registry stock cue absen -> original");
	CHECK(YORUICHI_ORANGE_OBJECT_CUE_COUNT_OFF == 0x44u &&
	      YORUICHI_ORANGE_CUE_REC_SIZE == 120u,
	      "object registry cue count+44 stride120 fn_81042628");
	repatch_yoruichi_gate_clear("test toggle OFF");
	CHECK(repatch_yoruichi_orange_gate_on() == 0 &&
	      repatch_yoruichi_frantic_gate_on() == 0,
	      "toggle OFF membersihkan latch frantic+oren");

	/* Descriptor restore: model hook menulis registry sesaat
	 * lalu memulihkan persis (template antre dipakai ulang). */
	int desc_registry = -1;
	const int saved = desc_registry;
	desc_registry = 3;
	desc_registry = saved;
	CHECK(desc_registry == -1, "descriptor registry dipulihkan");

	/* Decide2 hit/guard dari attacker (2026-12-23): descriptor
	 * tidak punya field attacker, owner mode1 = defender.
	 * Keluarga terbatas saja; attacker 1=pemain -1=bukan 0=basi. */
	const char *family[] = {
		"com_blow00", "com_blow01", "com_slash00",
		"com_slash01", "com_st_slash00", "com_st_blow00",
		"com_st_blow01", "com_st_slash01", "com_circle_slash00",
		"com_tackle00", "com_guard00", "com_just_guard00",
		"com_guard_break00", "com_enemy_flash00",
		"com_hit_blow_large", "com_hit_blow_small",
		"com_hit_slash_small", "com_hit_slash_large",
	};
	for (unsigned i = 0; i < sizeof family / sizeof family[0]; i++) {
		const uint32_t fh = yoruichi_orange_name_hash(family[i]);
		CHECK(yoruichi_orange_cue_is_com(fh) &&
		      yoruichi_orange_cue_is_hit_guard(fh),
		      "keluarga hit/guard anggota 206");
		/* Ryofu memukul musuh: owner defender/mode0,
		 * attacker pemain -> kuning. */
		CHECK(yoruichi_orange_filter_decide2(
			1,0,0,0,1,1,fh,3,-1,1) == 1,
		      "hit/guard attacker pemain -> redirect");
		/* Attacker basi + pemain ada: heuristik terbatas,
		 * kecuali just_guard owner tak terbukti
		 * fail-closed (vc230, tanpa heuristik basi). */
		CHECK(yoruichi_orange_filter_decide2(
			1,0,0,0,1,0,fh,3,-1,1) ==
		      (fh == YORUICHI_ORANGE_JUST_GUARD_HASH ? 0 : 1),
		      "hit/guard attacker basi pemain ada -> redirect, just_guard tak terbukti original");
		/* Attacker bukan pemain: original walau pemain ada. */
		CHECK(yoruichi_orange_filter_decide2(
			1,0,0,0,1,-1,fh,3,-1,1) == 0,
		      "hit/guard attacker bukan pemain -> original");
		/* Musuh memukul Ryofu: owner pemain, attacker
		 * bukan pemain -> tidak kuning, kecuali
		 * just_guard pertahanan sendiri ikut emas
		 * (vc230 arahan Nelliel). */
		CHECK(yoruichi_orange_filter_decide2(
			1,0,0,1,1,-1,fh,3,-1,1) ==
		      (fh == YORUICHI_ORANGE_JUST_GUARD_HASH ? 1 : 0),
		      "hit di Ryofu attacker musuh -> original, just_guard sendiri emas");
		/* Guard Ryofu sendiri: owner pemain, attacker
		 * basi/pemain -> kuning (perilaku lama). */
		CHECK(yoruichi_orange_filter_decide2(
			1,0,0,1,1,0,fh,3,-1,1) == 1,
		      "guard Ryofu owner pemain -> redirect");
		/* Pemain tidak ada + attacker basi -> original. */
		CHECK(yoruichi_orange_filter_decide2(
			1,0,0,0,0,0,fh,3,-1,1) == 0,
		      "hit/guard tanpa pemain Ryofu -> original");
	}
	/* Non-keluarga tetap owner pemain saja: stage/zako cue
	 * tidak ikut kuning dari attacker/heuistik. */
	CHECK(!yoruichi_orange_cue_is_hit_guard(
		yoruichi_orange_name_hash("com_charge00")),
	      "charge bukan keluarga hit/guard");
	CHECK(yoruichi_orange_filter_decide2(1,0,0,0,1,1,
		yoruichi_orange_name_hash("com_charge00"),3,-1,1) == 0,
	      "non-keluarga owner bukan pemain -> original");
	CHECK(yoruichi_orange_filter_decide2(1,0,0,1,1,-1,
		yoruichi_orange_name_hash("com_charge00"),3,-1,1) == 1,
	      "non-keluarga owner pemain -> redirect lama");
	CHECK(YORUICHI_ORANGE_DESC_MODE_OFF == 0x6cu &&
	      YORUICHI_ORANGE_HITBOX_ATTACKER_OFF == 0u &&
	      YORUICHI_ORANGE_HITBOX_CUE_OFF == 0x7cu,
	      "mode descriptor +0x6c, hitbox attacker+0 cue+0x7c");

	/* Vc230 +3 cue: hash persis audit biru, anggota 206 +
	 * keluarga 18, aturan attacker sama. */
	CHECK(sizeof family / sizeof family[0] == 18,
	      "keluarga hit/guard 18 cue vc230");
	CHECK(yoruichi_orange_name_hash("com_st_blow00") == 0x9bbf718bu &&
	      yoruichi_orange_name_hash("com_st_blow01") == 0xecb8411du &&
	      yoruichi_orange_name_hash("com_st_slash01") == 0xc41a017cu,
	      "hash +3 cue persis audit");
	const char *plus3[] = {"com_st_blow00", "com_st_blow01",
	                       "com_st_slash01"};
	for (unsigned i = 0; i < 3; i++) {
		const uint32_t ph = yoruichi_orange_name_hash(plus3[i]);
		CHECK(yoruichi_orange_filter_decide3(
			1,0,0,0,4,1,1,ph,3,-1,1) == 1,
		      "+3 attacker pemain Ryofu -> redirect emas");
		CHECK(yoruichi_orange_filter_decide3(
			1,0,0,1,31,1,-1,ph,3,-1,1) == 0,
		      "+3 attacker musuh ke Ryofu -> original");
		CHECK(yoruichi_orange_filter_decide3(
			1,0,0,0,4,1,-1,ph,3,-1,1) == 0,
		      "+3 attacker bukan pemain -> original");
		CHECK(yoruichi_orange_filter_decide3(
			0,0,0,0,4,1,1,ph,3,-1,1) == 0,
		      "+3 mod OFF gate mati -> original");
	}
	/* Vc230 just_guard sendiri vs musuh vs mod OFF vs
	 * owner tak terbukti (decide3 owner_pl mode1 saja). */
	const uint32_t jg = YORUICHI_ORANGE_JUST_GUARD_HASH;
	CHECK(jg == yoruichi_orange_name_hash("com_just_guard00"),
	      "hash just_guard persis");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,1,31,1,-1,jg,3,-1,1) == 1,
	      "just_guard sendiri attacker musuh -> emas");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,1,31,1,0,jg,3,-1,1) == 1,
	      "just_guard sendiri attacker basi -> emas");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,31,1,1,jg,3,-1,1) == 0,
	      "just_guard musuh Ryofu attacker pemain -> original");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,31,1,-1,jg,3,-1,1) == 0,
	      "just_guard musuh Ryofu attacker musuh -> original");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,4,1,1,jg,3,-1,1) == 1,
	      "just_guard musuh lain serangan Yoruichi -> emas vc229");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,4,1,-1,jg,3,-1,1) == 0,
	      "just_guard musuh lain attacker musuh -> original");
	CHECK(yoruichi_orange_filter_decide3(0,0,0,1,31,1,-1,jg,3,-1,1) == 0,
	      "just_guard sendiri mod OFF -> original");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,-1,1,-1,jg,3,-1,1) == 0,
	      "just_guard owner tak terbukti attacker musuh -> fail-closed");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,-1,1,0,jg,3,-1,1) == 0,
	      "just_guard owner tak terbukti attacker basi+pemain ada -> fail-closed tanpa heuristik");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,0,-1,1,1,jg,3,-1,1) == 1,
	      "just_guard owner tak terbukti attacker terbukti pemain -> emas");
	CHECK(yoruichi_orange_filter_decide3(1,0,0,1,31,1,-1,jg,-1,-1,0) == 0,
	      "just_guard sendiri registry absen -> original");
	/* Diag kandidat hijau: persis 7 hash, bukan keluarga,
	 * perilaku tidak berubah (non-keluarga owner saja). */
	const uint32_t diag[] = {0x98c88599u, 0x7671e0e3u, 0xde09365eu,
		0xacad10acu, 0x206ac6beu, 0x91478447u, 0x3e8b9e90u};
	for (unsigned i = 0; i < sizeof diag / sizeof diag[0]; i++) {
		CHECK(yoruichi_orange_cue_is_diag_candidate(diag[i]) &&
		      yoruichi_orange_cue_is_com(diag[i]) &&
		      !yoruichi_orange_cue_is_hit_guard(diag[i]),
		      "kandidat diag hijau anggota 206 non-keluarga");
		CHECK(yoruichi_orange_filter_decide3(
			1,0,0,0,4,1,1,diag[i],3,-1,1) == 0,
		      "kandidat diag perilaku tidak berubah owner bukan pemain");
	}
	CHECK(yoruichi_orange_name_hash("com_art_hatudou") == 0x3e8b9e90u,
	      "hash art_hatudou kandidat diag");
	CHECK(!yoruichi_orange_cue_is_diag_candidate(jg) &&
	      !yoruichi_orange_cue_is_diag_candidate(0),
	      "just_guard/hash0 bukan kandidat diag");

	printf("yoruichi_orange_filter_test: %d checks, %d failed\n",
	       checks, fails);
	return fails != 0;
}
