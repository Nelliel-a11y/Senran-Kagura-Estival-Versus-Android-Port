/* Free Battle v154 boss-spawn simulation, run before building the APK.
 *
 * Uses the production placement/arcade patchers (runtime/ui/freebattle.h)
 * and session scope (runtime/core/freebattle_session.h) on the REAL
 * Placement/pl05/ac000.cat + Binary/Mission/arcade.bin extracted from
 * Nelliel's own PCSE00787 1.00 data (paths argv[1], argv[2]).
 *
 * Phone evidence being fixed: v152/v153 direct Mulai created exactly
 * one cast (player type1), zero spawn-descriptor calls, enemy model/
 * voice never loaded, in 3 runs.  The only placement change after the
 * manual Girl's Heart path that did spawn the enemy (v145-v148) was
 * v151 zeroing 7 of 9 leaf3 trigger records (id 17/19/21/29).  v154
 * keeps leaf3 byte-identical; dialogue is removed by flow-skip.
 *
 * This proves the patched placement the game will read: boss leaf0
 * record = panel enemy, player spawn records intact, zako leaf1 =
 * empty leaf, leaf3 triggers intact, arcade unit25 stage/player =
 * panel, flow dialogue(1)->battle(5) skip, session-only descriptor
 * scope.  It does NOT run the guest battle/cast loader, so enemy
 * spawn on the phone is still to be proven by Nelliel's test + log
 * (cast-init #2 type1 param=panel enemy).
 *
 * Build: cc -O1 -g -Wall -Wextra -I ../ui -I ../core \
 *        freebattle_boss_spawn_test.c -o /tmp/fb_boss_test
 * Run:   /tmp/fb_boss_test pl05_ac000.cat arcade.bin
 */
/* Flag siap Ayame (repatch.h di produksi) untuk blok mirror. */
int repatch_dlc_ayame_ready_shared;
int repatch_dlc_sonsaku_ready_shared;
int repatch_dlc_ayane29_ready_shared;
int repatch_dlc_rin_ready_shared;
int repatch_dlc_daidoji_ready_shared;
int repatch_dlc_kanu_ready_shared;
int repatch_dlc_naraku_ready_shared;
int repatch_dlc_kagura_ready_shared;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waddress" /* definisi kuat di test saja */
#include "freebattle.h"
#include "freebattle_session.h"
#pragma GCC diagnostic pop
#include <assert.h>

static int fails;
static void check(const char *what, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) fails++;
}
static uint8_t *read_all(const char *path, size_t *len) {
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *b = malloc(n > 0 ? (size_t)n : 1);
	if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
	fclose(f);
	*len = (size_t)n;
	return b;
}

int main(int argc, char **argv) {
	if (argc < 3) {
		printf("usage: %s Placement/pl05/ac000.cat Binary/Mission/arcade.bin\n", argv[0]);
		return 2;
	}
	size_t plen = 0, alen = 0;
	uint8_t *orig = read_all(argv[1], &plen);
	uint8_t *arcade = read_all(argv[2], &alen);
	check("real placement + arcade read", orig && arcade);
	if (!orig || !arcade) return 1;
	uint8_t *pl = malloc(plen);
	memcpy(pl, orig, plen);
	uint8_t *arcade_orig = malloc(alen);
	memcpy(arcade_orig, arcade, alen);

	/* Panel from Nelliel's v153 log run1: Ikaruga pl1 vs Yozakura
	 * pl12, stage bg6. */
	const int player = 1, enemy = 12, stage = 6;
	char err[200] = "";
	int old_enemy = -1, mobs = -1, old_stage = -1;
	check("fb_patch_placement(pl05, enemy=pl12) ok",
	      fb_patch_placement(pl, plen, enemy, &old_enemy, &mobs, err, sizeof err) == 0);
	if (err[0]) printf("     err: %s\n", err);
	printf("     old_enemy=pl%d mobs_suppressed=%d plen=%zu\n", old_enemy, mobs, plen);
	check("original boss was Asuka pl0", old_enemy == 0);
	check("7 zako records suppressed", mobs == 7);

	/* Leaf0 cast: 3 player spawns (255) + 1 boss = panel enemy. */
	const uint32_t off0 = fb_rd32(pl, 52);
	const uint64_t leaf0 = 32ull + off0 + 64;
	const uint32_t n0 = fb_rd32(pl, (size_t)leaf0 + 12);
	int players = 0, bosses = 0, boss_id = -1;
	for (uint32_t i = 0; i < n0; i++) {
		const size_t rec = (size_t)leaf0 + 16 + (size_t)i * 128;
		const int id = fb_rd16s(pl, rec + 40);
		if (id == 255) players++;
		else { bosses++; boss_id = id; check("boss id@48 == id@40", fb_rd16s(pl, rec + 48) == id); }
	}
	printf("     leaf0 count=%u player-spawns=%d bosses=%d boss=pl%d\n",
	       n0, players, bosses, boss_id);
	check("leaf0: player spawns intact, exactly one boss", players == 3 && bosses == 1);
	check("boss descriptor record = panel enemy Yozakura pl12", boss_id == enemy);

	/* Leaf1 zako: empty leaf exactly like the game's own count-0. */
	const uint32_t off1 = fb_rd32(pl, 56), size1 = fb_rd32(pl, 76);
	const uint64_t leaf1 = 32ull + off1 + 64;
	printf("     leaf1 size=%u count=%u\n", size1, fb_rd32(pl, (size_t)leaf1 + 12));
	check("leaf1 zako empty (size96, count0)", size1 == 96 && fb_rd32(pl, (size_t)leaf1 + 12) == 0);

	/* Leaf3 triggers: byte-identical to the original game data.
	 * This is the v154 change; v151 zeroed 7 of these 9 records. */
	const uint32_t off3 = fb_rd32(pl, 64), size3 = fb_rd32(pl, 84);
	const uint64_t leaf3 = 32ull + off3 + 64;
	const uint32_t n3 = fb_rd32(pl, (size_t)leaf3 + 12);
	int ids[16], nids = 0;
	for (uint32_t i = 0; i < n3 && i < 16; i++)
		ids[nids++] = fb_rd16s(pl, (size_t)leaf3 + 16 + (size_t)i * 128 + 40);
	printf("     leaf3 size=%u count=%u ids=", size3, n3);
	for (int i = 0; i < nids; i++) printf("%d%s", ids[i], i + 1 < nids ? "," : "\n");
	check("leaf3 trigger count intact (9)", n3 == 9);
	check("leaf3 bytes identical to original placement",
	      memcmp(pl + 32 + off3, orig + 32 + off3, size3) == 0);
	/* Nothing outside leaf0 boss id + leaf1 changed. */
	int diff_outside = 0;
	for (size_t i = 0; i < plen; i++) {
		if (pl[i] == orig[i]) continue;
		const int in_leaf1 = i >= 32u + off1 && i < 32u + off1 + fb_rd32(orig, 76);
		const int in_root_size = i >= 76 && i < 80;
		const int in_boss = i >= (size_t)leaf0 + 16 && i < (size_t)leaf0 + 16 + (size_t)n0 * 128;
		if (!in_leaf1 && !in_root_size && !in_boss) diff_outside++;
	}
	check("no placement bytes changed outside boss-id/leaf1", diff_outside == 0);

	/* Arcade unit25: stage/player = panel, flow 1,5,6 skip to battle. */
	check("fb_patch_arcade(unit25, pl1, bg6) ok",
	      fb_patch_arcade(arcade, alen, 25, player, stage, &old_stage, err, sizeof err) == 0);
	const size_t rec = 4 + 25 * 24;
	const uint32_t unit_off = fb_rd32(arcade, rec);
	const uint32_t flow_off = fb_rd32(arcade, rec + 8);
	const uint32_t flow_n = fb_rd32(arcade, rec + 20);
	int16_t types[8];
	for (uint32_t i = 0; i < flow_n && i < 8; i++)
		types[i] = (int16_t)fb_rd16s(arcade, flow_off + (size_t)i * 8);
	printf("     unit25 stage=bg%d player=pl%d flow=%d,%d,%d\n",
	       fb_rd16s(arcade, unit_off + 16), fb_rd16s(arcade, unit_off + 32),
	       types[0], types[1], types[2]);
	check("unit25 stage/player = panel bg6/pl1",
	      fb_rd16s(arcade, unit_off + 16) == stage &&
	      fb_rd16s(arcade, unit_off + 32) == player);
	check("flow-skip lands battle type5, dialogue type1 never entered",
	      flow_n == 3 && types[0] == 1 && types[1] == 5 && types[2] == 6 &&
	      fb_session_flow_skip_index(types, 3, 0) == 1);

	/* Session scope: full-max/mob only during Mulai session. */
	fb_session_test_reset();
	check("Terapkan alone: session inactive, manual zako allowed",
	      !fb_session_active() &&
	      fb_session_descriptor_claim(53) == FB_DESCRIPTOR_ALLOW &&
	      !fb_session_hpsp_full());
	check("Mulai begins session pl1/pl12/bg6",
	      fb_session_begin(player, enemy, stage, 2, 0, 0, 4) == 1);
	check("session: zako descriptor suppressed (true 1vs1)",
	      fb_session_descriptor_claim(53) == FB_DESCRIPTOR_SUPPRESS_ZAKO);
	check("session: boss descriptor pl12 claims enemy slot",
	      fb_session_descriptor_claim(enemy) == FB_DESCRIPTOR_ENEMY);
	check("session: extra character descriptor suppressed",
	      fb_session_descriptor_claim(0) == FB_DESCRIPTOR_SUPPRESS_EXTRA);
	check("session: player descriptor untouched",
	      fb_session_descriptor_claim(player) == FB_DESCRIPTOR_PLAYER);
	check("battle exit ends session", fb_session_end("simulation battle exit") == 1);
	check("manual mission after session: zako/boss normal again",
	      !fb_session_active() &&
	      fb_session_descriptor_claim(53) == FB_DESCRIPTOR_ALLOW &&
	      fb_session_descriptor_claim(0) == FB_DESCRIPTOR_ALLOW);

	/* Mirror Ayame pl28 vs Ayame (log vc206 session.prev macet
	 * loading, nol cast-init): placement asli dipatch boss=28,
	 * arcade unit25 pemain=28, lalu dua descriptor param28
	 * distinct harus ter-claim ENEMY + PLAYER. OFF (flag siap
	 * 0) placement/arcade pl28 ditolak persis base. */
	{
		uint8_t *mpl = malloc(plen), *marc = malloc(alen);
		memcpy(mpl, orig, plen);
		memcpy(marc, arcade_orig, alen);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		check("mirror Ayame OFF: roster/sesi pl28 ditolak persis base",
		      !fb_char_ok(28) && !fb_session_char_ok(28) &&
		      fb_session_begin(28, 28, 10, 2, 0, 1, 0) == 0);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		memcpy(mpl, orig, plen);
		check("mirror Ayame: placement boss pl28 + arcade pemain pl28 ok",
		      fb_patch_placement(mpl, plen, 28, &old_enemy, &mobs,
		                         err, sizeof err) == 0 &&
		      fb_patch_arcade(marc, alen, 25, 28, 10, &old_stage,
		                      err, sizeof err) == 0);
		int mplayers = 0, mbosses = 0, mboss = -1, mboss48 = -1;
		for (uint32_t i = 0; i < n0; i++) {
			const size_t r = (size_t)leaf0 + 16 + (size_t)i * 128;
			const int id = fb_rd16s(mpl, r + 40);
			if (id == 255) mplayers++;
			else { mbosses++; mboss = id; mboss48 = fb_rd16s(mpl, r + 48); }
		}
		check("mirror Ayame leaf0: spawn pemain 255 utuh, satu boss pl28@40/@48",
		      mplayers == 3 && mbosses == 1 && mboss == 28 && mboss48 == 28 &&
		      fb_rd16s(marc, unit_off + 32) == 28);
		fb_session_test_reset();
		check("mirror Ayame sesi: descriptor param28 #1 ENEMY #2 PLAYER distinct",
		      fb_session_begin(28, 28, 10, 2, 0, 1, 0) == 1 &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_PLAYER &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_SUPPRESS_EXTRA &&
		      fb_session_end("mirror Ayame simulation") == 1);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		free(mpl); free(marc);
	}

	/* Mirror Sonsaku30/Ayane29/Rin26/Daidoji25/Kan'u32/
	 * Naraku33/Kagura34 data asli: placement boss +
	 * arcade pemain id itu, descriptor ENEMY+PLAYER distinct;
	 * OFF roster/sesi ditolak persis base. */
	{
		static const struct { int id; int *ready; const char *name; }
		nc[7] = {
			{ 30, &repatch_dlc_sonsaku_ready_shared, "Sonsaku" },
			{ 29, &repatch_dlc_ayane29_ready_shared, "Ayane" },
			{ 26, &repatch_dlc_rin_ready_shared, "Rin" },
			{ 25, &repatch_dlc_daidoji_ready_shared, "Daidoji" },
			{ 32, &repatch_dlc_kanu_ready_shared, "Kan'u" },
			{ 33, &repatch_dlc_naraku_ready_shared, "Naraku" },
			{ 34, &repatch_dlc_kagura_ready_shared, "True Kagura" },
		};
		for (int i = 0; i < 7; i++) {
			char what[160];
			uint8_t *mpl = malloc(plen), *marc = malloc(alen);
			memcpy(mpl, orig, plen);
			memcpy(marc, arcade_orig, alen);
			__atomic_store_n(nc[i].ready, 0, __ATOMIC_RELEASE);
			snprintf(what, sizeof what,
			         "mirror %s OFF: roster/sesi pl%02d ditolak persis base",
			         nc[i].name, nc[i].id);
			check(what, !fb_char_ok(nc[i].id) &&
			      !fb_session_char_ok(nc[i].id) &&
			      fb_session_begin(nc[i].id, nc[i].id, 10, 2, 0, 1, 0) == 0);
			__atomic_store_n(nc[i].ready, 1, __ATOMIC_RELEASE);
			snprintf(what, sizeof what,
			         "mirror %s: placement boss pl%02d@40/@48 + arcade pemain ok",
			         nc[i].name, nc[i].id);
			int okc = fb_patch_placement(mpl, plen, nc[i].id,
			                             &old_enemy, &mobs,
			                             err, sizeof err) == 0 &&
			          fb_patch_arcade(marc, alen, 25, nc[i].id, 10,
			                          &old_stage, err, sizeof err) == 0;
			int mboss = -1, mboss48 = -1, mplayers = 0;
			for (uint32_t k = 0; k < n0; k++) {
				const size_t r = (size_t)leaf0 + 16 + (size_t)k * 128;
				const int id = fb_rd16s(mpl, r + 40);
				if (id == 255) mplayers++;
				else { mboss = id; mboss48 = fb_rd16s(mpl, r + 48); }
			}
			check(what, okc && mplayers == 3 &&
			      mboss == nc[i].id && mboss48 == nc[i].id &&
			      fb_rd16s(marc, unit_off + 32) == nc[i].id);
			fb_session_test_reset();
			snprintf(what, sizeof what,
			         "mirror %s sesi: descriptor #1 ENEMY #2 PLAYER distinct",
			         nc[i].name);
			check(what,
			      fb_session_begin(nc[i].id, nc[i].id, 10, 2, 0, 1, 0) == 1 &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_ENEMY &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_PLAYER &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_SUPPRESS_EXTRA &&
			      fb_session_end("mirror simulation") == 1);
			__atomic_store_n(nc[i].ready, 0, __ATOMIC_RELEASE);
			free(mpl); free(marc);
		}
	}

	free(orig); free(pl); free(arcade); free(arcade_orig);
	printf("%s (%d gagal)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
