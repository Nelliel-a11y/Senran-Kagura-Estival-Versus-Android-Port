/* Filter efek oren khusus Ryofu/Yoruichi (Nelliel 2026-12-22):
 * semua 206 cue bersama effect/com.cat sudah ditransplant oren
 * ke effect/pl31.cat mod v0.15 (cue 71..276, nama/hash duplikat
 * persis com). Hook spawn fn_8103636e hanya mengarahkan cue
 * bersama milik pemain pl31 ke registry pl31; karakter lain,
 * musuh Ryofu, zako, dan mod OFF tetap registry original
 * (com.cat original, warna asli). Hash di bawah diekstrak dari
 * pl31.cat v0.15 6.519.232 B MD5
 * c2547b8cfea0e3bf195b7892a114f406 cue 71..276, terurut untuk
 * binary search. Keputusan murni di sini supaya bisa disimulasi
 * host; baca/tulis guest ada di packs/PCSE00787/hooks.c. */
#ifndef YORUICHI_ORANGE_FILTER_H
#define YORUICHI_ORANGE_FILTER_H

#include <stdint.h>
#include <string.h>

#define YORUICHI_ORANGE_CUE_COUNT 206
/* pl31.cat transplant v0.15 = 6.519.232 B; v0.14 hanya 762.816 B
 * dan TIDAK berisi 206 cue com. Gate oren hanya menyala untuk
 * transplant besar supaya redirect tidak menunjuk cue absen
 * (spawn eksplisit registry gagal tanpa fallback). */
#define YORUICHI_ORANGE_PL31_MIN_BYTES 6000000ull
/* Descriptor spawn fn_8103636e(manager, descriptor) + registry
 * manager (decode game_part1.c fn_81035e40/fn_8103636e):
 * descriptor +0 hash cue, +4 nama cue[0x41], +0x48 indeks
 * registry (-1 = cari 8 registry urut naik), +0xbc cast pemilik.
 * Registry manager+0x1580+idx*0x214 (decode fn_81035e40):
 * +8 path pointer (loaded = path != NULL, ditulis
 * 0x810362d6 dari argumen path r1), +0xc fx/data,
 * +0x10 entry (r2). Vc225 salah membaca +0x10 sebagai
 * path sehingga pl31-registry selalu -1, redirect 0.
 * Vc231 masih -1: argumen path loader untuk SEMUA
 * registry adalah "fx00" (log loader vc231: com entry
 * 6488/7138, pl31 entry 6520 count 121, Naraku 6522,
 * semua path=fx00), jadi mencocokkan path
 * "effect/pl31.cat" di +8 tidak pernah kena. Identitas
 * pl31 yang stabil adalah entry +0x10 == 6520 (stock
 * count 35 maupun transplant count 121, log kedip
 * vc231); path tetap diterima sebagai cadangan bila
 * suatu jalur loader benar-benar menyimpan path asli.
 * Gate transplant + bukti cue di registry tetap wajib,
 * jadi entry saja tidak pernah cukup untuk redirect. */
#define YORUICHI_ORANGE_SPAWN_FN 0x8103636eu
#define YORUICHI_ORANGE_DESC_HASH_OFF 0x00u
#define YORUICHI_ORANGE_DESC_NAME_OFF 0x04u
#define YORUICHI_ORANGE_DESC_NAME_MAX 0x41u
#define YORUICHI_ORANGE_DESC_REGISTRY_OFF 0x48u
/* Mode attach descriptor+0x6c (decode fn_8103445c 2026-12-23):
 * 1 = attach ke cast +0xbc; 0 = world matrix +0x98..+0xb8 dan
 * +0xbc..+0xd0 di banyak situs TIDAK diinisialisasi (sampah
 * stack). Owner hanya boleh di-deref pada mode 1. Descriptor
 * tidak punya field attacker/cast kedua: satu-satunya pointer
 * cast +0xbc, +0xc0/+0xc4 indeks part/bone. */
#define YORUICHI_ORANGE_DESC_MODE_OFF 0x6cu
#define YORUICHI_ORANGE_DESC_OWNER_OFF 0xbcu
/* Pendaftaran hitbox fn_810d554a(manager, struct): struct+0 =
 * cast attacker, struct+0x7c = hash cue hit. Attacker ada di
 * hitbox, bukan descriptor efek; hook mencatat attacker
 * terakhir supaya hit/guard diarahkan dari attacker-nya. */
#define YORUICHI_ORANGE_HITBOX_FN 0x810d554au
#define YORUICHI_ORANGE_HITBOX_ATTACKER_OFF 0x00u
#define YORUICHI_ORANGE_HITBOX_CUE_OFF 0x7cu
#define YORUICHI_ORANGE_ATTACKER_WINDOW_MS 2500
#define YORUICHI_ORANGE_MANAGER_REGISTRY_BASE 0x1580u
#define YORUICHI_ORANGE_MANAGER_REGISTRY_STRIDE 0x214u
#define YORUICHI_ORANGE_REGISTRY_LOADED_OFF 0x08u
#define YORUICHI_ORANGE_REGISTRY_PATH_OFF 0x08u
#define YORUICHI_ORANGE_REGISTRY_ENTRY_OFF 0x10u
#define YORUICHI_ORANGE_PL31_ENTRY 6520
#define YORUICHI_ORANGE_REGISTRY_COUNT 8
/* Object registry fn_8103636e/fn_81042628: object =
 * manager+idx*0xb8+0x34d8, +0x44 cue count, +4 cue array
 * stride 120 hash di +0. Dipakai membuktikan cue benar-benar
 * ada di registry pl31 sebelum redirect eksplisit (spawn
 * eksplisit gagal tanpa fallback bila cue absen). */
#define YORUICHI_ORANGE_OBJECT_BASE_OFF 0x34d8u
#define YORUICHI_ORANGE_OBJECT_STRIDE 0xb8u
#define YORUICHI_ORANGE_OBJECT_CUE_ARRAY_OFF 0x04u
#define YORUICHI_ORANGE_OBJECT_CUE_COUNT_OFF 0x44u
#define YORUICHI_ORANGE_CUE_REC_SIZE 120u
#define YORUICHI_ORANGE_CUE_COUNT_MAX 4096

static const uint32_t yoruichi_orange_cue_hashes[
	YORUICHI_ORANGE_CUE_COUNT] = {
	0x016bca8fu, 0x0307a08eu, 0x04e5c208u, 0x04fbac81u, 0x05a48313u, 0x05dbbddfu,
	0x064d0b9cu, 0x09f9afa2u, 0x0a53dd1du, 0x0b9d331eu, 0x0ba14768u, 0x0d2f4427u,
	0x0d6a304au, 0x0fa6d269u, 0x10285834u, 0x10481589u, 0x11f91669u, 0x12a20b78u,
	0x13647149u, 0x13d55f59u, 0x1409b550u, 0x14ba611bu, 0x156e5dc0u, 0x158535f9u,
	0x16331057u, 0x176e1231u, 0x18e12f10u, 0x1b3c95fau, 0x1bb772d0u, 0x1cb8921au,
	0x1e43710au, 0x20046351u, 0x206ac6beu, 0x20b0e203u, 0x20e0238cu, 0x21a07673u,
	0x23e6f343u, 0x29d68dbau, 0x2be467c6u, 0x2c8511ceu, 0x2d0a1249u, 0x2eae9d3cu,
	0x31515110u, 0x32054dedu, 0x360bceefu, 0x36d24ebbu, 0x3a6913bbu, 0x3a7c703eu,
	0x3d230266u, 0x3d64b6b0u, 0x3e568920u, 0x3e8b9e90u, 0x409c485fu, 0x42391603u,
	0x44d3945bu, 0x45027d7bu, 0x45da889du, 0x45feff9fu, 0x46566186u, 0x4a2432f0u,
	0x4a638626u, 0x4a8184c5u, 0x4ae11bfau, 0x50113421u, 0x501c7174u, 0x502f3800u,
	0x527c641du, 0x56a746e5u, 0x57629386u, 0x5792a4a2u, 0x57b7d295u, 0x5ce35750u,
	0x606922a7u, 0x60efba91u, 0x6108363fu, 0x61c09e14u, 0x61fb7e15u, 0x62c8fff7u,
	0x630e85c6u, 0x6348e883u, 0x646341dfu, 0x65a53beeu, 0x66c816dau, 0x674f251fu,
	0x6a5635e5u, 0x72dc8d49u, 0x74009018u, 0x7671e0e3u, 0x773204c4u, 0x7a392992u,
	0x7b293350u, 0x7bf9deabu, 0x7ca677feu, 0x7d54ed8bu, 0x7db0f7a1u, 0x7efe9f34u,
	0x825121a0u, 0x82978362u, 0x82ca9850u, 0x863b6c1au, 0x8ab92a88u, 0x8b99c619u,
	0x8bab5ac2u, 0x8bc09bfau, 0x8d00e4eau, 0x8ff56dfau, 0x90c632b5u, 0x90eb6b6cu,
	0x91478447u, 0x91e7db41u, 0x9239f1a2u, 0x92a816d2u, 0x935a8ca7u, 0x95c5d2cbu,
	0x95c6d6afu, 0x96bc92c5u, 0x97030cc9u, 0x980c8566u, 0x98c88599u, 0x98dde973u,
	0x9b4bd397u, 0x9bbf718bu, 0x9c6c336fu, 0x9ccfd168u, 0x9cd8ab61u, 0x9d3917f3u,
	0x9f4f5dd8u, 0xa0ab8adcu, 0xa0ce8152u, 0xa0ebbd5eu, 0xa2b6405bu, 0xa69a0c7bu,
	0xa7ed9a44u, 0xa8143b26u, 0xabd5b75bu, 0xabf09eb3u, 0xacad10acu, 0xae7fe20du,
	0xaf88c39cu, 0xafd27554u, 0xaff6661cu, 0xb182e82eu, 0xb31d31eau, 0xb332345cu,
	0xb5b1be6fu, 0xb5fad6b7u, 0xb652a852u, 0xb7351842u, 0xb8a927c9u, 0xbacdfe48u,
	0xbd67dabau, 0xc0da78a1u, 0xc143c3d2u, 0xc15598c4u, 0xc1d5dda4u, 0xc2fde621u,
	0xc41a017cu, 0xc43504cau, 0xc5e0db10u, 0xc6abdb77u, 0xc711dd61u, 0xca1809b5u,
	0xca60ea2cu, 0xcb3f1583u, 0xcf48ff8au, 0xd0075a84u, 0xd0eaaad2u, 0xd0fe1647u,
	0xd5b170cdu, 0xd64e1122u, 0xd66fd2cau, 0xd71eb1ccu, 0xd8828a88u, 0xd8d545c2u,
	0xd8f1568au, 0xd9e64d5du, 0xdc1c4033u, 0xdcf7ae25u, 0xde09365eu, 0xe02a510bu,
	0xe1bba253u, 0xe2c1e639u, 0xe2c2e25du, 0xe45dbc31u, 0xe4d4f093u, 0xe5af2644u,
	0xe636ca18u, 0xe7962f57u, 0xe8739c75u, 0xe90cdf69u, 0xe9770f92u, 0xecb8411du,
	0xef0bb5f0u, 0xefdad9e5u, 0xf0624d60u, 0xf330bda1u, 0xf508994eu, 0xf590b3f4u,
	0xf6824357u, 0xf76fa292u, 0xfa07d47cu, 0xfb2c7457u, 0xfbc1ae4du, 0xfcac6a54u,
	0xfdbe1a1eu, 0xfe89609au,
};

/* tam_crc32 guest persis (fn_81213444; terbukti hash cue/texture
 * mod-tools/senran_cat.py): CRC32 reflected poly 0xEDB88320,
 * seed = panjang nama, tanpa xor akhir. Dipakai descriptor yang
 * hash-nya 0 tetapi namanya terisi. */
static inline uint32_t yoruichi_orange_name_hash(const char *name) {
	uint32_t h;
	if (!name) return 0;
	h = (uint32_t)strlen(name);
	for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
		h ^= *p;
		for (int k = 0; k < 8; k++)
			h = (h >> 1) ^ (0xEDB88320u &
				(uint32_t)-(int32_t)(h & 1u));
	}
	return h;
}

static inline int yoruichi_orange_cue_is_com(uint32_t hash) {
	int lo = 0, hi = YORUICHI_ORANGE_CUE_COUNT - 1;
	if (!hash) return 0;
	while (lo <= hi) {
		const int mid = lo + (hi - lo) / 2;
		if (yoruichi_orange_cue_hashes[mid] == hash) return 1;
		if (yoruichi_orange_cue_hashes[mid] < hash) lo = mid + 1;
		else hi = mid - 1;
	}
	return 0;
}

/* Path registry pl31 (cadangan): terima bentuk relatif
 * maupun berprefix app0:/, case-insensitive, pemisah /
 * atau \, tolak pl310/pl31x. Di vc231 path ini selalu
 * "fx00", jadi jalur utama adalah entry di bawah. */
static inline int yoruichi_orange_path_is_pl31(const char *path) {
	static const char suffix[] = "effect/pl31.cat";
	const size_t sl = sizeof suffix - 1;
	size_t n;
	if (!path) return 0;
	n = strlen(path);
	if (n < sl) return 0;
	const char *tail = path + n - sl;
	for (size_t i = 0; i < sl; i++) {
		char a = tail[i], b = suffix[i];
		if (a == '\\') a = '/';
		if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
		if (a != b) return 0;
	}
	return n == sl || path[n - sl - 1] == '/' ||
	       path[n - sl - 1] == '\\';
}

/* Registry ini pl31? Entry +0x10 == 6520 adalah identitas
 * utama (path loader selalu "fx00" di vc231); path asli
 * effect/pl31.cat diterima sebagai cadangan. Pemanggil
 * tetap wajib memeriksa loaded (+8 != NULL), gate
 * transplant, dan cue terbukti ada di registry ini. */
static inline int yoruichi_orange_registry_is_pl31(
		int entry, const char *path) {
	return entry == YORUICHI_ORANGE_PL31_ENTRY ||
	       yoruichi_orange_path_is_pl31(path);
}

/* 1 = arahkan spawn ini ke registry pl31 (kuning transplant).
 * Semua syarat wajib: gate transplant menyala, kill-switch mati,
 * tidak re-entry, pemilik pemain pl31 (type 1, aidata kosong),
 * cue termasuk 206 cue com, registry pl31 ketemu, descriptor
 * belum menunjuk registry itu, DAN cue terbukti ada di registry
 * pl31 itu (registry_has_cue). Syarat terakhir menutup gate
 * latch basi: toggle mod OFF berlaku load misi berikutnya tanpa
 * restart proses, registry pl31 kembali stock tanpa cue com;
 * redirect eksplisit ke sana akan gagal spawn tanpa fallback
 * (efek hilang, bukan original). Selain itu 0 = original persis. */
static inline int yoruichi_orange_filter_decide(
		int orange_gate_on, int kill_switch, int in_hook,
		int owner_type, int owner_has_aidata, int owner_pl,
		uint32_t cue_hash, int pl31_registry,
		int descriptor_registry, int registry_has_cue) {
	if (!orange_gate_on || kill_switch || in_hook) return 0;
	if (owner_type != 1 || owner_has_aidata || owner_pl != 31)
		return 0;
	if (pl31_registry < 0 || pl31_registry > 7) return 0;
	if (descriptor_registry == pl31_registry) return 0;
	if (!registry_has_cue) return 0;
	return yoruichi_orange_cue_is_com(cue_hash);
}

/* Keluarga hit/guard yang owner descriptor-nya korban/defender
 * atau mode0 tanpa owner (audit efek biru 2026-12-23): warna
 * asli biru tua/cyan persis laporan Nelliel. Hanya keluarga ini
 * yang boleh diarahkan dari attacker; 206 cue lain tetap
 * owner=pemain saja supaya stage/zako tidak ikut kuning.
 * Hash tam_crc32 nama cue, semua terbukti anggota 206. */
static inline int yoruichi_orange_cue_is_hit_guard(uint32_t hash) {
	switch (hash) {
	case 0xe2c1e639u: /* com_blow00 */
	case 0x95c6d6afu: /* com_blow01 */
	case 0x2be467c6u: /* com_slash00 */
	case 0x5ce35750u: /* com_slash01 */
	case 0xb31d31eau: /* com_st_slash00 */
	case 0x9bbf718bu: /* com_st_blow00 (vc230 +3) */
	case 0xecb8411du: /* com_st_blow01 (vc230 +3) */
	case 0xc41a017cu: /* com_st_slash01 (vc230 +3) */
	case 0x90c632b5u: /* com_circle_slash00 */
	case 0xb332345cu: /* com_tackle00 */
	case 0x2d0a1249u: /* com_guard00 */
	case 0x42391603u: /* com_just_guard00 */
	case 0xdc1c4033u: /* com_guard_break00 */
	case 0x3a7c703eu: /* com_enemy_flash00 */
	case 0xae7fe20du: /* com_hit_blow_large */
	case 0x825121a0u: /* com_hit_blow_small */
	case 0xe636ca18u: /* com_hit_slash_small */
	case 0xca1809b5u: /* com_hit_slash_large */
		return 1;
	default:
		return 0;
	}
}

/* Kandidat hijau/cyan audit 2026-12-23 yang spawn-nya belum
 * terbukti untuk Ryofu: cue com 107/111/112/140/141/175 +
 * com_art_hatudou. Hanya untuk log diagnostik skip terbatas
 * per cue unik; perilaku cue-cue ini TIDAK diubah. */
static inline int yoruichi_orange_cue_is_diag_candidate(
		uint32_t hash) {
	switch (hash) {
	case 0x98c88599u: /* cue 107 */
	case 0x7671e0e3u: /* cue 111 */
	case 0xde09365eu: /* cue 112 */
	case 0xacad10acu: /* cue 140 */
	case 0x206ac6beu: /* cue 141 */
	case 0x91478447u: /* cue 175 */
	case 0x3e8b9e90u: /* com_art_hatudou */
		return 1;
	default:
		return 0;
	}
}

#define YORUICHI_ORANGE_JUST_GUARD_HASH 0x42391603u

/* Keputusan v3 hit/guard dari attacker (vc230 2026-12-23).
 * owner_is_player: mode1 + owner pemain pl31 (terbukti).
 * owner_pl: pl owner mode1 terbukti, -1 = owner tidak terbukti
 * (mode0/sampah tidak pernah di-deref, jadi -1).
 * player_ryofu_present: pemain pl31 terdeteksi di battle.
 * attacker_state: 1 = hitbox terakhir (jendela
 * YORUICHI_ORANGE_ATTACKER_WINDOW_MS) attacker pemain pl31,
 * -1 = attacker terakhir bukan pemain pl31, 0 = basi/tidak ada.
 * Aturan:
 * - cue non-keluarga: persis v1 (owner pemain saja).
 * - com_just_guard00 pertahanan sendiri ikut emas (arahan
 *   Nelliel 2026-12-23): owner terbukti pemain Ryofu -> kuning
 *   walau attacker musuh. Owner terbukti pl31 bukan pemain
 *   (musuh Ryofu just-guard) -> original walau attacker
 *   pemain. Owner karakter lain/terbukti bukan Ryofu:
 *   kuning hanya bila attacker terakhir pemain (musuh
 *   just-guard serangan Yoruichi, perilaku vc229). Owner
 *   tidak terbukti: fail-closed original kecuali attacker
 *   terakhir terbukti pemain; heuristik attacker-basi +
 *   pemain-ada TIDAK dipakai untuk just_guard supaya musuh
 *   Ryofu mode0 tidak ikut kuning.
 * - keluarga lain + owner pemain + attacker terakhir bukan
 *   pemain: musuh memukul/guard-break Ryofu -> original.
 * - keluarga lain + owner pemain selain itu -> kuning.
 * - keluarga lain + owner bukan pemain (defender musuh/
 *   mode0): kuning bila attacker terakhir pemain, atau
 *   attacker basi tetapi pemain Ryofu ada di battle
 *   (heuristik terbatas; risiko hit musuh-ke-zako/partner
 *   ikut kuning dinyatakan). Attacker bukan pemain ->
 *   original (termasuk attacker musuh Ryofu). */
static inline int yoruichi_orange_filter_decide3(
		int orange_gate_on, int kill_switch, int in_hook,
		int owner_is_player, int owner_pl,
		int player_ryofu_present,
		int attacker_state, uint32_t cue_hash,
		int pl31_registry, int descriptor_registry,
		int registry_has_cue) {
	if (!orange_gate_on || kill_switch || in_hook) return 0;
	if (pl31_registry < 0 || pl31_registry > 7) return 0;
	if (descriptor_registry == pl31_registry) return 0;
	if (!registry_has_cue) return 0;
	if (!yoruichi_orange_cue_is_com(cue_hash)) return 0;
	if (!yoruichi_orange_cue_is_hit_guard(cue_hash))
		return owner_is_player ? 1 : 0;
	if (cue_hash == YORUICHI_ORANGE_JUST_GUARD_HASH) {
		if (owner_is_player) return 1;
		if (owner_pl == 31) return 0;
		return attacker_state > 0 ? 1 : 0;
	}
	if (owner_is_player)
		return attacker_state < 0 ? 0 : 1;
	if (attacker_state > 0) return 1;
	if (attacker_state < 0) return 0;
	return player_ryofu_present ? 1 : 0;
}

/* Pembungkus v2 untuk pemanggil lama: owner_pl tidak
 * diketahui (-1); just_guard owner pemain tetap kuning,
 * just_guard owner tak terbukti fail-closed tanpa heuristik
 * basi. Hook produksi memakai decide3 dengan owner_pl asli. */
static inline int yoruichi_orange_filter_decide2(
		int orange_gate_on, int kill_switch, int in_hook,
		int owner_is_player, int player_ryofu_present,
		int attacker_state, uint32_t cue_hash,
		int pl31_registry, int descriptor_registry,
		int registry_has_cue) {
	return yoruichi_orange_filter_decide3(
		orange_gate_on, kill_switch, in_hook,
		owner_is_player, owner_is_player ? 31 : -1,
		player_ryofu_present, attacker_state, cue_hash,
		pl31_registry, descriptor_registry, registry_has_cue);
}

#endif
