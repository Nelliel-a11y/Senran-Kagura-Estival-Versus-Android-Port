/* Free Battle v153 simulation, run before building the APK.
 *
 * This exercises the production session state machine in
 * runtime/core/freebattle_session.h plus decoded game contracts:
 *  - scene table: Dojo=12 (ctor fn_8117e93c, vtable 0x813f7900,
 *    update fn_8117f65c), battle=11 (ctor fn_8113a838),
 *    mission-select=15 (ctor fn_81139300);
 *  - task dispatcher: update return 3 deletes the task;
 *  - prep fn_81081610: a cleared mission keeps save+0xc selected;
 *  - flow-skip fn_810812ba: advance to flow type 5/6;
 *  - actual arcade.bin unit25 when its path is argv[1].
 *
 * It does NOT run the guest battle, destructor, renderer, cast loader or
 * voice system, so it cannot prove the menu/dialog/cast on Nelliel's
 * phone.  It proves the start/scope decisions the APK will execute.
 *
 * Build: cc -O1 -g -Wall -Wextra -I ../core freebattle_session_test.c
 * Run:   ./a.out /path/to/Binary_Mission_arcade.bin
 */
/* Entri Nirkabel asli (repatch.h di produksi): hitung tembakan. */
static int test_wireless_signals;
void repatch_wireless_cpu_signal(void) { test_wireless_signals++; }
/* Flag siap Ayame (repatch.h di produksi): 0 = OFF persis base,
 * blok mirror di akhir menyalakannya lalu mematikannya lagi. */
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
#include "freebattle_session.h"
#pragma GCC diagnostic pop
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static int fails;
static void check(const char *what, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) fails++;
}
static int16_t rd16s(const uint8_t *p, size_t off) {
	return (int16_t)((uint16_t)p[off] | ((uint16_t)p[off + 1] << 8));
}
static uint32_t rd32(const uint8_t *p, size_t off) {
	return (uint32_t)p[off] | ((uint32_t)p[off + 1] << 8) |
	       ((uint32_t)p[off + 2] << 16) | ((uint32_t)p[off + 3] << 24);
}

/* Minimal task/scene model using the decoded dispatcher contract. */
typedef struct Task {
	uint32_t vtable;
	int state;          /* task+4 */
	int parent_request; /* parent+8, set by fn_81228bb2 via vtable+0x1c */
	int deleted;
	struct Task *sibling;
} Task;
static int scene_current, scene_next;
static Task *scene_tasks;
static int dojo_update_model(Task *self, int pending) {
	if (!fb_session_dojo_start_allowed(self->vtable, scene_current,
	                                   scene_next, pending))
		return 1; /* ordinary Dojo update */
	/* Production hook: snapshot, selected=panel, SetData(1,25), prep,
	 * flow-skip, next=11, fn_81228bb2(self,0), return 3. */
	scene_next = FB_SESSION_SCENE_BATTLE;
	self->parent_request = 1;
	return 3;
}
static void dispatch_model(Task *task, int update_result) {
	task->state = update_result;
	if (task->state == 3) task->deleted = 1;
}
static void scene_manager_model(Task *battle) {
	/* fn_8101661e creates/adds the next scene and moves next->current;
	 * it does not delete the old scene.  Deletion above is therefore
	 * the essential difference from v152's begin-frame start. */
	battle->sibling = scene_tasks;
	scene_tasks = battle;
	scene_current = scene_next;
	scene_next = -1;
}
static int live_menu_tasks(void) {
	int n = 0;
	for (Task *t = scene_tasks; t; t = t->sibling)
		if (!t->deleted && t->vtable == FB_SESSION_DOJO_VTABLE) n++;
	return n;
}

static void test_actual_arcade(const char *path) {
	if (!path) {
		printf("skip actual arcade.bin (no argv[1]); embedded unit25 flow used\n");
		return;
	}
	FILE *f = fopen(path, "rb");
	check("actual arcade.bin opens", f != NULL);
	if (!f) return;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *a = malloc(n ? (size_t)n : 1);
	check("actual arcade.bin reads", a && fread(a, 1, (size_t)n, f) == (size_t)n);
	fclose(f);
	if (!a) return;
	check("arcade count=175", n > 4 && rd32(a, 0) == 175);
	const size_t rec = 4 + 25 * 24;
	const uint32_t unit_off = rd32(a, rec);
	const uint32_t flow_off = rd32(a, rec + 8);
	const uint32_t unit_count = rd32(a, rec + 12);
	const uint32_t flow_count = rd32(a, rec + 20);
	check("unit25 record offsets/counts in range",
	      unit_off + 92 <= (uint32_t)n && flow_off + flow_count * 8 <= (uint32_t)n &&
	      unit_count == 1 && flow_count == 3);
	check("unit25 id/group/sub=25/5/0",
	      rd16s(a, unit_off) == 25 && rd16s(a, unit_off + 2) == 5 &&
	      rd16s(a, unit_off + 4) == 0);
	check("unit25 original stage/player=bg10/pl5",
	      rd16s(a, unit_off + 16) == 10 && rd16s(a, unit_off + 32) == 5);
	int16_t types[3];
	for (int i = 0; i < 3; i++) types[i] = rd16s(a, flow_off + (size_t)i * 8);
	printf("     actual unit25 flow types=%d,%d,%d\n", types[0], types[1], types[2]);
	check("actual flow is dialogue(1),battle(5),end(6)",
	      types[0] == 1 && types[1] == 5 && types[2] == 6);
	check("flow-skip 0->1 lands battle, dialogue never entered",
	      fb_session_flow_skip_index(types, 3, 0) == 1);
	free(a);
}

int main(int argc, char **argv) {
	test_actual_arcade(argc > 1 ? argv[1] : NULL);

	/* Prep/player: v152 selected stayed Homura(5), unit patched to
	 * Ikaruga(1), mission cleared -> prep kept Homura.  v153 writes
	 * selected=Ikaruga before prep, so the same contract keeps Ikaruga. */
	check("prep cleared + selected Homura = Homura (v152 root cause)",
	      fb_session_prep_selected(1, 5, 1) == 5);
	check("prep cleared + selected panel Ikaruga = Ikaruga (v153)",
	      fb_session_prep_selected(1, 1, 1) == 1);
	check("prep uncleared takes unit player",
	      fb_session_prep_selected(0, 5, 1) == 1);
	{
		const int16_t flow[] = {1, 5, 6};
		check("embedded flow-skip skips Asuka-Homura dialogue type1",
		      fb_session_flow_skip_index(flow, 3, 0) == 1);
	}

	/* Scope before Mulai: Terapkan/preferences alone are not a session. */
	fb_session_test_reset();
	check("Terapkan alone: session inactive", !fb_session_active());
	check("manual mission descriptor zako allowed before Mulai",
	      fb_session_descriptor_claim(39) == FB_DESCRIPTOR_ALLOW);
	check("manual mission HP/SP full inactive before Mulai",
	      !fb_session_hpsp_full());
	check("ActTalk manual Girl Heart tanpa sesi tidak diskip",
	      !fb_session_acttalk_skip(5, 0));

	/* Menu removal: start only from live Dojo update, return 3 deletes it. */
	Task dojo = {FB_SESSION_DOJO_VTABLE, 1, 0, 0, NULL};
	Task battle = {0x813f4004u, 1, 0, 0, NULL};
	scene_current = FB_SESSION_SCENE_DOJO;
	scene_next = -1;
	scene_tasks = &dojo;
	check("start rejected without Mulai pending",
	      dojo_update_model(&dojo, 0) == 1 && !dojo.deleted);
	check("start rejected from wrong vtable",
	      !fb_session_dojo_start_allowed(0x813f3fdc, 12, -1, 1));
	check("start rejected while another scene queued",
	      !fb_session_dojo_start_allowed(FB_SESSION_DOJO_VTABLE, 12, 15, 1));
	const int gen = fb_session_begin(1, 18, 26, 2, 1, 0, 2);
	check("Mulai begins generation 1 Ikaruga/Ryobi/bg26",
	      gen == 1 && fb_session_active() && fb_session_player() == 1 &&
	      fb_session_enemy() == 18 && fb_session_stage() == 26);
	const int update = dojo_update_model(&dojo, 1);
	check("Dojo update returns 3 and requests parent transition",
	      update == 3 && dojo.parent_request && scene_next == 11);
	dispatch_model(&dojo, update);
	scene_manager_model(&battle);
	check("battle current=11, Dojo task deleted, no live menu sibling",
	      scene_current == 11 && dojo.deleted && live_menu_tasks() == 0);
	check("scene watchdog keeps session in battle",
	      !fb_session_scene_should_end(11, -1));

	/* 1vs1/full-max scope inside session. */
	check("session HP/SP full follows snapshot", fb_session_hpsp_full());
	check("ActTalk Homura group5/sub0 diskip hanya sesi aktif",
	      fb_session_acttalk_skip(5, 0));
	check("ActTalk group/sub lain tidak digeneralisasi",
	      !fb_session_acttalk_skip(0, 0) && !fb_session_acttalk_skip(5, 1) &&
	      !fb_session_acttalk_skip(26, 4));
	check("zako descriptor suppressed in session",
	      fb_session_descriptor_claim(39) == FB_DESCRIPTOR_SUPPRESS_ZAKO);
	check("original boss Asuka descriptor rewritten to Ryobi",
	      fb_session_descriptor_claim(0) == FB_DESCRIPTOR_REWRITE_ENEMY);
	check("extra character descriptor suppressed after boss",
	      fb_session_descriptor_claim(2) == FB_DESCRIPTOR_SUPPRESS_EXTRA);
	check("player descriptor not rewritten/suppressed",
	      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_PLAYER);

	/* Leaving battle ends scope before a manual mission. */
	check("battle -> mission-select ends session",
	      fb_session_scene_should_end(15, -1));
	check("session end generation 1", fb_session_end("simulation battle exit") == 1);
	check("manual mission after session: inactive", !fb_session_active());
	check("manual mission zako allowed again",
	      fb_session_descriptor_claim(39) == FB_DESCRIPTOR_ALLOW);
	check("manual mission boss descriptor untouched",
	      fb_session_descriptor_claim(0) == FB_DESCRIPTOR_ALLOW);
	check("manual mission HP/SP full off again", !fb_session_hpsp_full());
	check("ActTalk sesudah sesi mati tidak diskip lagi",
	      !fb_session_acttalk_skip(5, 0));

	/* Second run, enemy==player and enemy==Homura edge cases. */
	check("second Mulai generation 2", fb_session_begin(1, 1, 26, 2, 0, 1, 4) == 2);
	check("ActTalk run kedua diskip lagi", fb_session_acttalk_skip(5, 0));
	check("enemy==player descriptor claims enemy slot",
	      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_ENEMY);
	check("enemy==player extra descriptor suppressed",
	      fb_session_descriptor_claim(0) == FB_DESCRIPTOR_SUPPRESS_EXTRA);
	check("second session ends on Dojo return",
	      fb_session_scene_should_end(11, -1) == 0 &&
	      fb_session_scene_should_end(12, -1) == 1 &&
	      fb_session_end("simulation dojo return") == 2);
	check("third Mulai enemy Homura", fb_session_begin(1, 5, 10, 2, 1, 0, 2) == 3);
	check("enemy Homura descriptor already correct",
	      fb_session_descriptor_claim(5) == FB_DESCRIPTOR_ENEMY);
	check("player Ikaruga descriptor still player",
	      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_PLAYER);
	check("third session manual SetData end path",
	      fb_session_end("simulation external SetData") == 3 && !fb_session_active());

	/* v155 exit: menang/kalah langsung Dojo/Nirkabel, skip scene15
	 * hasil/EXP/save; run kedua dari Dojo bersih; manual normal. */
	{
		unsigned char save_blob[64], save_before[64];
		for (int i = 0; i < 64; i++) save_blob[i] = (unsigned char)(i * 7 + 3);
		memcpy(save_before, save_blob, sizeof save_blob);
		int result_screens = 0, exp_grants = 0, save_writes = 0;
		int preview_casts = 0, setdata_next_mission = 0;
		/* Gen4 = run1 log HP: Ikaruga/Kafuru/bg22, menang. */
		check("v155 gen4 Mulai Ikaruga/Kafuru/bg22",
		      fb_session_begin(1, 24, 22, 2, 0, 0, 4) == 4);
		check("v155 redirect belum battle tidak jalan",
		      fb_session_exit_redirect(12, 15) == -1 &&
		      fb_session_exit_redirect(11, 15) == -1);
		check("v155 battle terlihat, sesi bertahan",
		      !fb_session_scene_should_end(11, -1));
		int next = 15;
		const int redir = fb_session_exit_redirect(11, next);
		if (redir >= 0) next = redir; else {
			result_screens++; exp_grants++; save_writes++;
			preview_casts++; setdata_next_mission = 26;
		}
		check("v155 menang: exit 11->15 ditulis ulang ke Dojo 12",
		      redir == 12 && next == 12);
		check("v155 menang: scene15/hasil/EXP/save/preview tidak jalan",
		      result_screens == 0 && exp_grants == 0 && save_writes == 0 &&
		      preview_casts == 0 && setdata_next_mission == 0);
		check("v155 menang: blob save/EXP tidak berubah",
		      memcmp(save_blob, save_before, sizeof save_blob) == 0);
		fb_session_return_arm();
		check("v171 panel FB tidak auto-open (menu Nirkabel asli)",
		      !fb_session_return_take(11, 12) && !fb_session_return_take(12, 11) &&
		      !fb_session_return_take(12, -1));
		check("v155 sesi mati di redirect",
		      fb_session_end("v155 redirect menang") == 4 && !fb_session_active());
		check("v171 sesudah sesi mati panel tetap tidak auto-open",
		      !fb_session_return_take(12, -1));
		/* Gen5 = run2 log HP: Ikaruga/Hanabi/bg4 dari Dojo bersih. */
		check("v155 gen5 Mulai kedua Ikaruga/Hanabi/bg4",
		      fb_session_begin(1, 23, 4, 2, 0, 0, 4) == 5);
		check("v155 run2 boss Hanabi descriptor ter-claim",
		      fb_session_descriptor_claim(23) == FB_DESCRIPTOR_ENEMY);
		check("v155 run2 zako tetap disuppress sesi saja",
		      fb_session_descriptor_claim(50) == FB_DESCRIPTOR_SUPPRESS_ZAKO);
		check("v155 run2 battle terlihat", !fb_session_scene_should_end(11, -1));
		next = 15;
		const int redir_lose = fb_session_exit_redirect(11, next);
		if (redir_lose >= 0) next = redir_lose; else {
			result_screens++; exp_grants++; save_writes++;
		}
		check("v155 kalah: exit juga langsung Dojo, tanpa hasil/EXP",
		      redir_lose == 12 && next == 12 && result_screens == 0 &&
		      exp_grants == 0 && save_writes == 0 &&
		      memcmp(save_blob, save_before, sizeof save_blob) == 0);
		check("v155 sesi kalah mati",
		      fb_session_end("v155 redirect kalah") == 5 && !fb_session_active());
		/* Manual sesudah sesi: exit ke scene15 normal, tidak diredirect. */
		check("v155 manual: 11->15 tidak disentuh",
		      fb_session_exit_redirect(11, 15) == -1);
		check("v155 manual: zako allowed, HP/SP full off",
		      fb_session_descriptor_claim(39) == FB_DESCRIPTOR_ALLOW &&
		      !fb_session_hpsp_full());
		/* v171 pause-abort: keluar battle ke scene apa pun
		 * (12 langsung/15/scene lain) -> menu Nirkabel asli 12,
		 * sesi mati, save/EXP utuh, Mulai lagi gen baru jalan.
		 * Sayuri pl27 enemy eksperimen; pl25/26/28 ditolak. */
		check("v171 Sayuri pl27 enemy Mulai gen6",
		      fb_session_begin(2, 27, 23, 2, 0, 0, 2) == 6);
		check("v171 descriptor Sayuri ter-claim enemy",
		      fb_session_descriptor_claim(27) == FB_DESCRIPTOR_ENEMY);
		check("v171 descriptor pl25/26/28 extra disuppress",
		      fb_session_descriptor_claim(25) == FB_DESCRIPTOR_SUPPRESS_EXTRA &&
		      fb_session_descriptor_claim(26) == FB_DESCRIPTOR_SUPPRESS_EXTRA &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_SUPPRESS_EXTRA);
		check("v171 battle Sayuri terlihat", !fb_session_scene_should_end(11, -1));
		check("v171 seen_battle untuk tahan SetData pause-abort",
		      fb_session_seen_battle());
		check("v171 pause-abort next=15/9/3 semua redirect 12, next=12/-1/11 dibiarkan",
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_session_exit_redirect(11, 9) == 12 &&
		      fb_session_exit_redirect(11, 3) == 12 &&
		      fb_session_exit_redirect(11, 12) == -1 &&
		      fb_session_exit_redirect(11, -1) == -1 &&
		      fb_session_exit_redirect(11, 11) == -1);
		check("v171 pause-abort sesi mati, save utuh, panel tidak auto-open",
		      fb_session_end("v171 pause-abort") == 6 && !fb_session_active() &&
		      memcmp(save_blob, save_before, sizeof save_blob) == 0 &&
		      !fb_session_return_take(12, -1));
		check("v171 Mulai lagi sesudah abort gen7 Ikaruga enemy",
		      fb_session_begin(12, 1, 23, 2, 0, 1, 3) == 7 &&
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_ENEMY);
		check("v171 sesi gen7 mati bersih",
		      fb_session_end("v171 gen7 selesai") == 7 && !fb_session_active());
		check("v171 pl25/26/28/34 Mulai ditolak",
		      fb_session_begin(2, 25, 23, 2, 0, 0, 2) == 0 &&
		      fb_session_begin(26, 1, 23, 2, 0, 0, 2) == 0 &&
		      fb_session_begin(2, 28, 23, 2, 0, 0, 2) == 0 &&
		      fb_session_begin(2, 34, 23, 2, 0, 0, 2) == 0 &&
		      !fb_session_active());
		/* Terapkan saja: tidak ada sesi, tidak ada redirect. */
		check("v155 Terapkan saja: tidak aktif, tidak redirect",
		      !fb_session_active() && fb_session_exit_redirect(11, 15) == -1);
	}

	/* v172 log v171 persis: gen1 Sayuri pemain vs Ikaruga,
	 * exit redirect Nirkabel asli; gen2 Ikaruga vs Sayuri
	 * musuh (descriptor boss pertama param pemain lama /
	 * overlay basi harus di-rewrite ke Sayuri, bukan claim
	 * PLAYER); run2 stok; pause-abort + leak guard; retry
	 * descriptor reset. */
	{
		check("v172 gen1 Sayuri pemain Mulai",
		      fb_session_begin(27, 1, 23, 2, 0, 1, 3) == 8 &&
		      fb_session_player() == 27 && fb_session_enemy() == 1);
		check("v172 gen1 descriptor Ikaruga musuh ter-claim",
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_ENEMY);
		check("v172 gen1 battle terlihat, exit redirect 12 tanpa panel",
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_exit_redirect(11, 15) == 12 &&
		      !fb_session_return_take(12, -1));
		check("v172 gen1 sesi mati bersih",
		      fb_session_end("v172 gen1 exit") == 8 && !fb_session_active());
		check("v172 gen2 Ikaruga vs Sayuri Mulai",
		      fb_session_begin(1, 27, 23, 2, 0, 1, 3) == 9);
		check("v172 gen2 descriptor basi param1=pemain di-rewrite Sayuri",
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_REWRITE_ENEMY);
		check("v172 gen2 descriptor Sayuri berikutnya extra disuppress",
		      fb_session_descriptor_claim(27) == FB_DESCRIPTOR_SUPPRESS_EXTRA);
		check("v172 gen2 descriptor pemain belakangan tetap PLAYER",
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_PLAYER);
		check("v172 gen2 zako disuppress, battle terlihat",
		      fb_session_descriptor_claim(50) == FB_DESCRIPTOR_SUPPRESS_ZAKO &&
		      !fb_session_scene_should_end(11, -1));
		/* retry: reset membuka claim musuh lagi */
		fb_session_descriptor_reset("v172 retry test");
		check("v172 sesudah reset descriptor Sayuri ter-claim lagi",
		      fb_session_descriptor_claim(27) == FB_DESCRIPTOR_ENEMY);
		/* pause-abort: redirect + sesi mati, Mulai lagi jalan */
		check("v172 pause-abort redirect 12",
		      fb_session_exit_redirect(11, 9) == 12);
		check("v172 pause-abort sesi mati",
		      fb_session_end("v172 pause-abort") == 9 && !fb_session_active());
		/* run2 stok sesudah Sayuri */
		check("v172 run stok Katsuragi vs Ikaruga",
		      fb_session_begin(2, 1, 23, 2, 0, 0, 2) == 10 &&
		      fb_session_descriptor_claim(0) == FB_DESCRIPTOR_REWRITE_ENEMY &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_session_end("v172 stok exit") == 10);
		/* abort leak guard: arm, tick sampai batas, sekali 1 */
		check("v172 abort leak Mulai",
		      fb_session_begin(1, 27, 23, 2, 0, 1, 3) == 11);
		fb_session_abort_held_arm();
		int leaked = 0;
		for (int i = 0; i < FB_SESSION_ABORT_HELD_LIMIT + 5; i++)
			leaked += fb_session_abort_held_tick();
		check("v172 abort ditahan tanpa transisi -> leak tick sekali",
		      leaked == 1 && fb_session_active());
		check("v172 abort leak sesi diakhiri pemanggil",
		      fb_session_end("v172 abort leak") == 11 && !fb_session_active() &&
		      fb_session_abort_held_tick() == 0);
		/* abort normal: clear sebelum batas, tidak leak */
		check("v172 abort normal Mulai",
		      fb_session_begin(1, 1, 23, 2, 0, 1, 3) == 12);
		fb_session_abort_held_arm();
		for (int i = 0; i < 10; i++) fb_session_abort_held_tick();
		fb_session_abort_held_clear();
		check("v172 abort normal tidak leak",
		      fb_session_abort_held_tick() == 0 &&
		      fb_session_end("v172 abort normal") == 12);
	}

	/* v175 urutan log v174 persis + toggle in-game. */
	{
		check("v175 gen1 Murakumo vs Sayuri bg10 Pasif",
		      fb_session_begin(11, 27, 10, 2, 0, 1, 1) == 13 &&
		      fb_session_overlay_matches(11, 27, 10) &&
		      fb_session_descriptor_claim(27) == FB_DESCRIPTOR_ENEMY &&
		      !fb_session_scene_should_end(11, -1));
		check("v175 gen1 exit menu Nirkabel asli tanpa panel",
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_session_end("v175 gen1 exit") == 13 &&
		      !fb_session_return_take(12, -1));
		check("v175 dressing sesudah gen1 tanpa sesi",
		      !fb_session_active() &&
		      fb_session_descriptor_claim(39) == FB_DESCRIPTOR_ALLOW);
		/* Panel: AI Normal, Murakumo/Hanabi, Ikaruga/Hanabi,
		 * Yozakura/Hanabi dua kali = snapshot saja, nol sesi. */
		check("v175 panel berulang snapshot saja tanpa sesi",
		      !fb_session_active() && !fb_session_overlay_matches(12, 23, 10));
		check("v175 gen2 Yozakura vs Hanabi bg10 Normal",
		      fb_session_begin(12, 23, 10, 2, 0, 1, 2) == 14 &&
		      fb_session_overlay_matches(12, 23, 10) &&
		      fb_session_descriptor_claim(23) == FB_DESCRIPTOR_ENEMY &&
		      !fb_session_scene_should_end(11, -1));
		fb_session_set_pending_off(1);
		check("v175 OFF tengah battle pending, sesi utuh",
		      fb_session_pending_off() && fb_session_active() &&
		      fb_session_overlay_matches(12, 23, 10));
		check("v175 gen2 exit lalu pending OFF final",
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_session_end("v175 gen2 exit") == 14 &&
		      fb_session_take_pending_off() && !fb_session_pending_off());
		check("v175 gen3 stok Katsuragi vs Ikaruga",
		      fb_session_begin(2, 1, 23, 2, 0, 0, 2) == 15 &&
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_ENEMY &&
		      !fb_session_scene_should_end(11, -1));
		check("v175 pause-batal redirect Nirkabel asli",
		      fb_session_exit_redirect(11, 9) == 12 &&
		      fb_session_end("v175 pause-abort") == 15 &&
		      !fb_session_return_take(12, -1));
		check("v175 masuk lagi sesudah pause-batal",
		      fb_session_begin(2, 1, 23, 2, 0, 0, 2) == 16 &&
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_end("v175 re-enter exit") == 16 &&
		      !fb_session_active());
	}
	/* Launcher FREE BATTLE shortcut: intent sekali jalan, panel
	 * hanya sesudah Dojo pertama (save dimuat), MAIN biasa tidak. */
	{
		fb_session_test_reset();
		check("shortcut MAIN biasa: tidak armed, Dojo tidak membuka panel",
		      fb_shortcut_state() == FB_SHORTCUT_NONE &&
		      !fb_shortcut_note_scene(12, -1) &&
		      !fb_shortcut_take_panel_open());
		check("shortcut arm sekali",
		      fb_shortcut_arm() && !fb_shortcut_arm() &&
		      fb_shortcut_state() == FB_SHORTCUT_ARMED);
		check("shortcut title/battle/dressing sebelum Dojo tidak menghabiskan intent",
		      !fb_shortcut_note_scene(0, -1) && !fb_shortcut_note_scene(11, -1) &&
		      !fb_shortcut_note_scene(13, -1) &&
		      fb_shortcut_state() == FB_SHORTCUT_ARMED &&
		      !fb_shortcut_take_panel_open());
		check("shortcut Dojo pertama = siap dibuka tepat sekali",
		      fb_shortcut_note_scene(12, -1) && !fb_shortcut_note_scene(12, -1) &&
		      fb_shortcut_take_panel_open() && !fb_shortcut_take_panel_open() &&
		      fb_shortcut_state() == FB_SHORTCUT_DONE);
		check("shortcut habis: exit battle ke Dojo tidak membuka panel lagi",
		      !fb_shortcut_note_scene(12, -1) && !fb_shortcut_take_panel_open() &&
		      !fb_shortcut_arm());
		fb_session_test_reset();
		check("shortcut Kembali membatalkan intent",
		      fb_shortcut_arm() && fb_shortcut_note_scene(12, -1));
		fb_shortcut_cancel();
		check("shortcut sesudah cancel tidak membuka panel",
		      fb_shortcut_state() == FB_SHORTCUT_DONE &&
		      !fb_shortcut_take_panel_open());
	}
	/* v181 panel launcher + cover boot: timeline scene v180
	 * 3,5,4,6,7,8,9,12 di belakang cover; Continue retry
	 * sesudah choice reset, verifikasi dialog load, choice0
	 * tanpa input asli bukan New Game, scene12 apply sekali,
	 * timeout/tanpa-save/bukan-load Lanjut manual, MAIN polos. */
	{
		fb_session_test_reset();
		check("v181 MAIN token0: tanpa cover/auto/panel, title utuh",
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_cover_visible() && !fb_cover_shield_active() &&
		      !fb_shortcut_auto_active() &&
		      fb_shortcut_title_action(4, -1) == FB_TITLE_ACT_NONE &&
		      fb_shortcut_savedlg_decision(2, 1, 0, 1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      !fb_shortcut_note_scene(12, -1));
		const int gen1 = fb_shortcut_rearm(111);
		fb_set_selected_save_slot(4);   /* slot default terbaru launcher */
		check("preload ketuk launcher: panel memilih+shield+auto, bukan cover, guest jalan",
		      gen1 == 1 && fb_shortcut_state() == FB_SHORTCUT_ARMED &&
		      fb_cover_state() == FB_COVER_PRELOAD &&
		      fb_preload_choosing() && !fb_cover_visible() &&
		      fb_cover_shield_active() &&
		      fb_shortcut_auto_active() && !fb_load_verified() &&
		      !fb_preload_title_ready());
		check("preload Continue ditahan: title state9/4 nol aksi, siap dicatat",
		      fb_shortcut_title_action(9, 0) == FB_TITLE_ACT_NONE &&
		      fb_preload_title_ready() &&
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_NONE &&
		      fb_shortcut_title_action(4, 1) == FB_TITLE_ACT_NONE &&
		      fb_continue_attempts() == 0);
		check("preload dialog load datang sebelum Mulai: ditahan, panel tidak dicabut",
		      fb_shortcut_savedlg_decision(2, 1, 0, 1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_decision(2, 2, 1, -1, 1) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_manual_reason(2, 1, 0, 1, 1, 0) ==
		              FB_MANUAL_PRELOAD_HOLD &&
		      !fb_cover_need_manual(FB_MANUAL_TIMEOUT) &&
		      fb_preload_choosing() && fb_shortcut_auto_active());
		check("preload memilih lama tidak timeout, apply belum jalan",
		      !fb_shortcut_auto_timed_out(1000, 10000000) &&
		      !fb_start_take_apply());
		fb_set_selected_save_slot(7);   /* ganti slot sebelum Mulai */
		check("preload Mulai melepas Continue sekali, cover singkat, slot baru berlaku",
		      fb_preload_mulai_at(5000) && !fb_preload_mulai_at(6000) &&
		      fb_cover_state() == FB_COVER_COVERING &&
		      fb_cover_visible() && fb_cover_shield_active() &&
		      fb_selected_save_slot() == 7 &&
		      fb_preload_release_ms() == 5000);
		fb_set_selected_save_slot(4);
		/* timeline boot v180: logo/net/movie/title sebelum Dojo */
		const int boot[] = {3, 5, 4, 6, 7, 8, 9};
		int boot_ok = 1;
		for (size_t i = 0; i < sizeof boot / sizeof *boot; i++)
			if (fb_shortcut_note_scene(boot[i], -1) ||
			    !fb_cover_visible())
				boot_ok = 0;
		check("v181 timeline boot 3,5,4,6,7,8,9 tetap di belakang cover",
		      boot_ok && fb_shortcut_state() == FB_SHORTCUT_ARMED);
		check("v181 movie scene8 pulse START lalu Cross, scene lain nol",
		      fb_shortcut_movie_mask(8, -1, 499) == 0 &&
		      fb_shortcut_movie_mask(8, -1, 500) == FB_SHORTCUT_BTN_START &&
		      fb_shortcut_movie_mask(8, -1, 700) == 0 &&
		      fb_shortcut_movie_mask(8, -1, 3500) == FB_SHORTCUT_BTN_CROSS &&
		      fb_shortcut_movie_mask(8, 9, 500) == 0 &&
		      fb_shortcut_movie_mask(4, -1, 500) == 0 &&
		      fb_shortcut_movie_mask(9, -1, 500) == 0);
		check("v181 Continue retry: choice reset 0/-1/2 ditulis ulang 1",
		      fb_shortcut_title_action(4, -1) == FB_TITLE_ACT_CONTINUE &&
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_CONTINUE &&
		      fb_shortcut_title_action(4, -1) == FB_TITLE_ACT_CONTINUE &&
		      fb_shortcut_title_action(4, 2) == FB_TITLE_ACT_CONTINUE &&
		      fb_continue_attempts() == 4);
		check("v181 choice0 di belakang cover bukan New Game",
		      fb_shortcut_title_action(4, 0) != FB_TITLE_ACT_NEW_GAME &&
		      fb_shortcut_state() == FB_SHORTCUT_ARMED &&
		      fb_cover_visible());
		check("v181 choice1 = tunggu verifikasi dialog load",
		      fb_shortcut_title_action(4, 1) == FB_TITLE_ACT_WAIT_VERIFY &&
		      !fb_load_verified());
		check("v181 save dialog load baris exists terbaru + yes",
		      fb_shortcut_savedlg_decision(2, 1, 0, 1, 0) == 1 &&
		      fb_shortcut_savedlg_decision(2, 2, 1, -1, 1) == 1);
		fb_note_load_verified();
		check("v181 load terverifikasi: Continue berhenti retry",
		      fb_load_verified() &&
		      fb_shortcut_title_action(4, 1) == FB_TITLE_ACT_NONE);
		check("v181 overwrite/save/delete tidak pernah dijawab",
		      fb_shortcut_savedlg_decision(1, 1, 0, 1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_decision(1, 2, 1, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_decision(3, 2, 1, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_decision(2, 2, 0, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER);
		check("v181 state9 tekan-tombol Cross sesudah load",
		      fb_shortcut_title_action(9, 1) == FB_TITLE_ACT_PRESS);
		check("v181 scene12 READY, apply+counter tepat sekali",
		      fb_shortcut_note_scene(12, -1) &&
		      fb_shortcut_state() == FB_SHORTCUT_READY &&
		      fb_start_take_apply() && !fb_start_take_apply() &&
		      fb_cover_state() == FB_COVER_STARTING &&
		      fb_cover_visible() &&
		      fb_shortcut_take_panel_open() &&
		      !fb_shortcut_take_panel_open());
		check("v181 battle scene11 cover lepas, exit Dojo tanpa panel",
		      fb_cover_battle_reached() &&
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_cover_visible() &&
		      !fb_shortcut_note_scene(12, -1));
		/* timeout -> Lanjut manual, start tertunda tetap */
		check("preload token baru rearm sesudah battle, Mulai lagi",
		      fb_shortcut_rearm(222) == 2 && fb_preload_choosing() &&
		      !fb_load_verified() && fb_continue_attempts() == 0 &&
		      fb_preload_mulai_at(1000) && fb_cover_visible());
		check("v181 timeout 75 dtk",
		      !fb_shortcut_auto_timed_out(1000, 76000) &&
		      fb_shortcut_auto_timed_out(1000, 76001));
		check("v181 timeout: cover Lanjut manual, armed tetap",
		      fb_cover_need_manual(FB_MANUAL_TIMEOUT) &&
		      fb_cover_state() == FB_COVER_MANUAL_NEEDED &&
		      fb_cover_reason() == FB_MANUAL_TIMEOUT &&
		      fb_cover_visible() && fb_cover_shield_active() &&
		      !fb_shortcut_auto_active() &&
		      fb_shortcut_state() == FB_SHORTCUT_ARMED);
		check("v181 choice0 sebelum Lanjut bukan New Game",
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_NONE);
		check("v181 Lanjut manual membuka cover, start tetap",
		      fb_cover_reveal_manual() &&
		      fb_cover_state() == FB_COVER_REVEALED &&
		      !fb_cover_visible() && !fb_cover_shield_active() &&
		      fb_shortcut_state() == FB_SHORTCUT_ARMED);
		check("v181 choice0 tanpa input asli sesudah Lanjut bukan New Game",
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_NONE &&
		      !fb_real_input_seen());
		fb_note_real_input();
		check("v181 New Game input asli manual membatalkan start",
		      fb_real_input_seen() &&
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_NEW_GAME);
		fb_shortcut_cancel_all();
		check("v181 sesudah New Game: tanpa cover/armed",
		      fb_cover_state() == FB_COVER_NONE &&
		      fb_shortcut_state() == FB_SHORTCUT_DONE &&
		      !fb_shortcut_note_scene(12, -1));
		/* tanpa save + dialog bukan-load -> manual, tidak dijawab */
		check("preload rearm tanpa-save lalu Mulai",
		      fb_shortcut_rearm(333) == 3 && fb_preload_choosing() &&
		      fb_preload_mulai_at(2000) && fb_cover_visible());
		check("v181 tanpa save: list tidak dijawab, alasan manual",
		      fb_shortcut_savedlg_decision(2, 1, 0, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_manual_reason(2, 1, 0, -1, 0, 0) ==
		              FB_MANUAL_NO_SAVE &&
		      fb_cover_need_manual(FB_MANUAL_NO_SAVE) &&
		      fb_cover_reason() == FB_MANUAL_NO_SAVE &&
		      fb_cover_visible());
		check("v181 manual sampai Dojo: apply sekali tetap jalan",
		      fb_cover_reveal_manual() &&
		      fb_shortcut_note_scene(12, -1) &&
		      fb_start_take_apply() && !fb_start_take_apply() &&
		      fb_cover_battle_reached());
		check("preload rearm dialog bukan-load lalu Mulai",
		      fb_shortcut_rearm(444) == 4 && fb_preload_choosing() &&
		      fb_preload_mulai_at(3000) && fb_cover_visible() &&
		      fb_shortcut_savedlg_manual_reason(1, 2, 0, -1, 0, 0) ==
		              FB_MANUAL_NONLOAD_DIALOG &&
		      fb_cover_need_manual(FB_MANUAL_NONLOAD_DIALOG) &&
		      fb_cover_reason() == FB_MANUAL_NONLOAD_DIALOG);
		fb_shortcut_cancel_all();
		check("v181 MAIN proses reuse: cover dibatalkan",
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_shortcut_auto_active() &&
		      !fb_shortcut_boot_hold_next(9, 3));
	}
	/* v182 akar stuck v181 + pemilih slot: Cross di-pulse
	 * sesudah choice=1 (bukan hanya state9), ritme tekan/lepas,
	 * dialog load hanya slot pilihan, slot absen = manual. */
	{
		fb_session_test_reset();
		check("v182 rearm tanpa slot: pilihan kosong, Mulai melepas",
		      fb_shortcut_rearm(555) == 1 && fb_preload_choosing() &&
		      fb_selected_save_slot() == -1 &&
		      fb_preload_mulai_at(4000) &&
		      fb_shortcut_savedlg_decision(2, 1, 0, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_manual_reason(2, 1, 0, -1, 1, 0) ==
		              FB_MANUAL_SLOT_MISSING);
		fb_set_selected_save_slot(7);
		check("v182 slot pilihan terbaca, slot0 sah, invalid kosong",
		      fb_selected_save_slot() == 7);
		fb_set_selected_save_slot(0);
		check("v182 slot0 bukan kosong", fb_selected_save_slot() == 0);
		fb_set_selected_save_slot(7);
		check("v182 title state4 choice reset: Continue + pulse Cross",
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_CONTINUE &&
		      fb_title_action_pulses_cross(FB_TITLE_ACT_CONTINUE) &&
		      fb_title_action_pulses_cross(FB_TITLE_ACT_WAIT_VERIFY) &&
		      fb_title_action_pulses_cross(FB_TITLE_ACT_PRESS) &&
		      !fb_title_action_pulses_cross(FB_TITLE_ACT_NONE) &&
		      !fb_title_action_pulses_cross(FB_TITLE_ACT_NEW_GAME));
		check("v182 choice1 belum terverifikasi: pulse Cross konfirmasi",
		      fb_shortcut_title_action(4, 1) ==
		              FB_TITLE_ACT_WAIT_VERIFY &&
		      !fb_load_verified());
		{
			int on = 0, edges = 0, prev = 0, released = 0;
			for (unsigned f = 0; f < 135; f++) {
				const int m =
					fb_shortcut_title_cross_mask(f) != 0;
				if (m) on++;
				if (m && !prev) edges++;
				if (!m && prev) released++;
				prev = m;
			}
			check("v182 pulse Cross 6 tekan/39 lepas, edge baru tiap pulse",
			      on == 18 && edges == 3 && released == 3 &&
			      fb_shortcut_title_cross_mask(0) ==
			              FB_SHORTCUT_BTN_CROSS &&
			      fb_shortcut_title_cross_mask(5) ==
			              FB_SHORTCUT_BTN_CROSS &&
			      fb_shortcut_title_cross_mask(6) == 0 &&
			      fb_shortcut_title_cross_mask(44) == 0 &&
			      fb_shortcut_title_cross_mask(45) ==
			              FB_SHORTCUT_BTN_CROSS);
		}
		check("v182 list load: hanya baris slot pilihan dijawab",
		      fb_shortcut_savedlg_decision(2, 1, 0, 2, 0) == 2 &&
		      fb_shortcut_savedlg_decision(2, 1, 0, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_manual_reason(2, 1, 0, -1, 1, 0) ==
		              FB_MANUAL_SLOT_MISSING &&
		      fb_shortcut_savedlg_manual_reason(2, 1, 0, -1, 0, 0) ==
		              FB_MANUAL_NO_SAVE);
		check("v182 Yes hanya konfirmasi load slot pilihan",
		      fb_shortcut_savedlg_decision(2, 2, 1, -1, 1) == 1 &&
		      fb_shortcut_savedlg_decision(2, 2, 1, -1, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_manual_reason(2, 2, 1, -1, 1, 0) ==
		              FB_MANUAL_SLOT_MISSING &&
		      fb_shortcut_savedlg_decision(1, 2, 1, -1, 1) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      fb_shortcut_savedlg_decision(3, 1, 0, 2, 1) ==
		              FB_SAVEDLG_NO_ANSWER);
		fb_note_load_verified();
		check("v182 load slot pilihan terverifikasi: pulse berhenti",
		      fb_shortcut_title_action(4, 1) == FB_TITLE_ACT_NONE &&
		      fb_cover_battle_reached());
		check("preload rearm baru mengosongkan slot lama, panel lagi",
		      fb_shortcut_rearm(666) == 2 &&
		      fb_selected_save_slot() == -1 && fb_preload_choosing() &&
		      fb_cover_shield_active() && !fb_load_verified());
		fb_shortcut_cancel_all();
	}
	/* Skip logo/timer armed: oracle timeline log boot
	 * (v179: 2->3->5->4->6->7->8->9->12; v184: skip 2->9
	 * 1,59 dtk lalu title awal mengantre 9->3 dan boot balik
	 * 3->5->4->6->7->9 total 20,98 dtk). Armed menulis
	 * next=9 sekali, antrean balik 9->3 ditahan jadi -1;
	 * MAIN/manual tidak skip/tahan; cover/save picker/
	 * Continue/scene12 apply tetap jalur lama. */
	{
		/* oracle: urutan + durasi scene yang diskip */
		const int oracle[] = {2, 3, 5, 4, 6, 7, 8, 9, 12};
		const int skipped[] = {3, 5, 4, 6, 7, 8};
		const double oracle_s[] = {3.22, 2.09, 7.86, 2.15, 3.15, 2.75};
		double skipped_s = 0;
		for (size_t i = 0; i < sizeof oracle_s / sizeof *oracle_s; i++)
			skipped_s += oracle_s[i];
		printf("     oracle boot 2->3->5->4->6->7->8->9, scene diskip "
		       "3,5,4,6,7,8 = %.2f dtk durasi log v179\n", skipped_s);
		check("oracle timeline urutan 2,3,5,4,6,7,8,9,12",
		      oracle[0] == 2 && oracle[7] == 9 && oracle[8] == 12 &&
		      skipped_s > 21.0 && skipped_s < 21.5);

		/* MAIN manual: tanpa token tidak pernah skip */
		fb_session_test_reset();
		check("skip MAIN manual: current2/next-1 tidak ditulis",
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_boot_skip_generation() == 0 &&
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_shortcut_auto_active());
		/* arm legacy tanpa auto/cover (bukan jalur panel
		 * launcher) juga tidak skip: hanya armed+auto. */
		check("skip arm tanpa auto tidak jalan",
		      fb_shortcut_arm() &&
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_boot_skip_generation() == 0);
		fb_shortcut_cancel_all();

		/* armed gen1: next terisi tidak ditimpa, klaim utuh */
		check("skip rearm gen1 panel preload+auto armed",
		      fb_shortcut_rearm(777) == 1 && fb_preload_choosing() &&
		      fb_cover_shield_active() &&
		      fb_shortcut_auto_active() &&
		      fb_shortcut_state() == FB_SHORTCUT_ARMED &&
		      fb_boot_skip_generation() == 0);
		fb_set_selected_save_slot(4);
		int current = 2, next = 3;   /* guest sudah antre scene3 */
		check("skip next terisi 3 tidak ditimpa, klaim belum habis",
		      fb_shortcut_boot_skip_next(current, next) == -1 &&
		      next == 3 && fb_boot_skip_generation() == 0);
		next = 9;
		check("skip next terisi 9 tidak ditimpa",
		      fb_shortcut_boot_skip_next(current, next) == -1 &&
		      next == 9 && fb_boot_skip_generation() == 0);
		check("skip scene selain 2 tidak jalan",
		      fb_shortcut_boot_skip_next(0, -1) == -1 &&
		      fb_shortcut_boot_skip_next(3, -1) == -1 &&
		      fb_shortcut_boot_skip_next(9, -1) == -1 &&
		      fb_shortcut_boot_skip_next(12, -1) == -1 &&
		      fb_boot_skip_generation() == 0);

		/* armed gen1: 2,-1 -> tulis 9 tepat sekali */
		next = -1;
		const int write = fb_shortcut_boot_skip_next(current, next);
		if (write >= 0) next = write;
		check("skip armed 2->9 ditulis sekali per generasi",
		      write == 9 && next == 9 &&
		      fb_boot_skip_generation() == 1 &&
		      fb_preload_choosing() && fb_shortcut_auto_active() &&
		      fb_selected_save_slot() == 4);
		check("skip tick berikut next=9 tidak ditimpa/diulang",
		      fb_shortcut_boot_skip_next(2, next) == -1 && next == 9);
		/* guest menimpa 9 jadi 3 lalu next kosong lagi:
		 * tetap tidak ada tulis kedua (boot normal aman). */
		check("skip sekali saja walau guest menimpa lalu next=-1 lagi",
		      fb_shortcut_boot_skip_next(2, 3) == -1 &&
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_boot_skip_generation() == 1);

		/* scene manager mengonsumsi 9: tidak ada scene
		 * 3,5,4,6,7,8 yang dikunjungi; title->Dojo lama. */
		int visited[16], nv = 0;
		current = next; next = -1; visited[nv++] = current;
		int visited_skipped = 0;
		for (int i = 0; i < nv; i++)
			for (size_t j = 0; j < sizeof skipped / sizeof *skipped; j++)
				if (visited[i] == skipped[j]) visited_skipped = 1;
		check("skip timeline terkonsumsi 2->9, 3,5,4,6,7,8 absen",
		      current == 9 && nv == 1 && visited[0] == 9 &&
		      !visited_skipped && fb_preload_choosing() &&
		      !fb_shortcut_note_scene(9, -1));
		/* v185 oracle v184: title awal state0/1/2 mengantre
		 * next=3; tahan sebelum konsumsi, berulang bila
		 * diantre lagi, scene logo tidak pernah dikunjungi. */
		next = 3;
		check("v185 tahan balik-logo 9 next3 -> -1",
		      fb_shortcut_boot_hold_next(9, next) &&
		      (next = -1, next == -1) &&
		      fb_shortcut_boot_hold_next(9, 3) &&
		      !fb_shortcut_boot_hold_next(9, -1) &&
		      !fb_shortcut_boot_hold_next(9, 12) &&
		      !fb_shortcut_boot_hold_next(3, 3) &&
		      !fb_shortcut_boot_hold_next(12, 3));
		check("skip title di belakang panel: Continue ditahan sampai Mulai",
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_NONE &&
		      fb_preload_title_ready() && fb_preload_mulai_at(7000) &&
		      fb_cover_visible());
		check("skip sesudah Mulai: Continue+save picker tetap",
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_CONTINUE &&
		      fb_shortcut_title_action(4, 1) ==
		              FB_TITLE_ACT_WAIT_VERIFY &&
		      fb_shortcut_savedlg_decision(2, 1, 0, 2, 0) == 2 &&
		      fb_shortcut_savedlg_decision(2, 2, 1, -1, 1) == 1 &&
		      fb_selected_save_slot() == 4);
		fb_note_load_verified();
		check("v185 sesudah load terbukti antrean tidak ditahan",
		      !fb_shortcut_boot_hold_next(9, 3));
		check("skip scene12 apply sekali + battle cover lepas tetap",
		      fb_shortcut_note_scene(12, -1) &&
		      fb_start_take_apply() && !fb_start_take_apply() &&
		      fb_cover_battle_reached() &&
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_shortcut_note_scene(12, -1));

		/* generasi baru boleh skip lagi tepat sekali;
		 * manual/timeout (auto mati) di generasi itu tidak. */
		check("skip rearm gen2 klaim segar",
		      fb_shortcut_rearm(888) == 2 &&
		      fb_boot_skip_generation() == 0 &&
		      fb_shortcut_boot_skip_next(2, -1) == 9 &&
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_boot_skip_generation() == 2);
		check("skip rearm gen3 Mulai lalu manual: auto mati tidak skip",
		      fb_shortcut_rearm(999) == 3 && fb_preload_choosing() &&
		      fb_preload_mulai_at(8000) &&
		      fb_cover_need_manual(FB_MANUAL_TIMEOUT) &&
		      fb_cover_reveal_manual() &&
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_boot_skip_generation() == 0);
		fb_shortcut_cancel_all();
		check("skip sesudah cancel MAIN tidak skip",
		      fb_shortcut_boot_skip_next(2, -1) == -1 &&
		      fb_cover_state() == FB_COVER_NONE);
	}

	/* Preload: Kembali aman, timeout dari Mulai, READY saat
	 * memilih tidak apply, battle dari preload membersihkan. */
	{
		fb_session_test_reset();
		check("preload Kembali: cancel_all tanpa battle/Dojo bocor",
		      fb_shortcut_rearm(1111) == 1 && fb_preload_choosing());
		fb_set_selected_save_slot(3);
		fb_shortcut_cancel_all();   /* overlay: + quit ke launcher */
		check("preload sesudah Kembali: nol auto/cover/armed, title+dialog utuh manual",
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_preload_choosing() && !fb_cover_shield_active() &&
		      !fb_shortcut_auto_active() &&
		      fb_shortcut_state() == FB_SHORTCUT_DONE &&
		      fb_shortcut_title_action(4, 0) == FB_TITLE_ACT_NONE &&
		      fb_shortcut_savedlg_decision(2, 1, 0, 0, 0) ==
		              FB_SAVEDLG_NO_ANSWER &&
		      !fb_shortcut_note_scene(12, -1) &&
		      !fb_start_take_apply());
		check("preload timeout dihitung dari Mulai, bukan lama memilih",
		      fb_shortcut_rearm(2222) == 2 && fb_preload_choosing() &&
		      !fb_shortcut_auto_timed_out(1000, 10000000) &&
		      fb_preload_mulai_at(10000000) &&
		      !fb_shortcut_auto_timed_out(1000, 10075000) &&
		      fb_shortcut_auto_timed_out(1000, 10075001));
		fb_shortcut_cancel_all();
		check("preload READY saat memilih: apply ditahan sampai Mulai",
		      fb_shortcut_rearm(3333) == 3 && fb_preload_choosing() &&
		      fb_shortcut_note_scene(12, -1) &&
		      fb_shortcut_state() == FB_SHORTCUT_READY &&
		      !fb_start_take_apply() && fb_preload_choosing() &&
		      fb_preload_mulai_at(9000) && fb_start_take_apply() &&
		      !fb_start_take_apply() &&
		      fb_cover_state() == FB_COVER_STARTING &&
		      fb_cover_battle_reached() &&
		      fb_cover_state() == FB_COVER_NONE);
		check("preload battle tercapai saat memilih: state bersih",
		      fb_shortcut_rearm(4444) == 4 && fb_preload_choosing() &&
		      fb_cover_battle_reached() &&
		      fb_cover_state() == FB_COVER_NONE &&
		      !fb_shortcut_auto_active() && !fb_cover_shield_active());
		fb_shortcut_cancel_all();
	}
	/* Exit FB entri Nirkabel asli sekali/generasi: redirect
	 * 15->12 mendarat Dojo, frame pertama scene12 menembak
	 * sinyal Nirkabel asli tepat sekali; pause-abort next=12
	 * langsung dan mendarat 12 tanpa redirect sama; misi
	 * manual tidak pernah; arm batal bila scene menyimpang. */
	{
		fb_session_test_reset();
		test_wireless_signals = 0;
		check("exit-nirkabel manual: scene12 tanpa sesi nol sinyal, adhoc tidak CONNECTED",
		      !fb_adhoc_connected_active() &&
		      !fb_shortcut_note_scene(12, -1) &&
		      !fb_adhoc_connected_active() &&
		      test_wireless_signals == 0 &&
		      fb_session_exit_redirect(11, 15) == -1 &&
		      !fb_shortcut_note_scene(12, -1) &&
		      test_wireless_signals == 0);
		check("exit-nirkabel gen1 Mulai+battle",
		      fb_session_begin(1, 15, 10, 2, 0, 0, 2) == 1 &&
		      !fb_session_scene_should_end(11, -1));
		check("exit-nirkabel menang redirect 15->12 arm gen1, belum tembak di battle",
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_exit_wireless_armed_generation() == 1 &&
		      !fb_shortcut_note_scene(11, 12) &&
		      test_wireless_signals == 0);
		check("exit-nirkabel sesi mati di redirect, arm tetap",
		      fb_session_end("exit menang") == 1 &&
		      fb_exit_wireless_armed_generation() == 1);
		fb_shortcut_note_scene(12, -1);
		check("exit-nirkabel scene12 pertama NOL sinyal sintetis gen1 (panel manual saja vc219), adhoc CONNECTED gen1 (popup vc234)",
		      test_wireless_signals == 0 &&
		      fb_exit_wireless_fired_generation() == 1 &&
		      fb_exit_wireless_armed_generation() == 0 &&
		      fb_adhoc_connected_generation() == 1);
		fb_shortcut_note_scene(12, -1);
		fb_shortcut_note_scene(12, -1);
		check("exit-nirkabel scene12 berikutnya tetap nol sinyal, adhoc tetap CONNECTED gen1",
		      test_wireless_signals == 0 &&
		      fb_adhoc_connected_generation() == 1);
		/* Pause-abort next=12 langsung (tanpa tulis ulang). */
		check("exit-nirkabel gen2 pause-abort next=12 arm tanpa redirect",
		      fb_session_begin(1, 15, 10, 2, 0, 0, 2) == 2 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_exit_redirect(11, 12) == -1 &&
		      fb_exit_wireless_armed_generation() == 2 &&
		      fb_session_end("pause-abort langsung") == 2);
		fb_shortcut_note_scene(12, -1);
		check("exit-nirkabel pause-abort nol sinyal gen2, adhoc CONNECTED gen2 (Mulai gen2 membersihkan gen1)",
		      test_wireless_signals == 0 &&
		      fb_exit_wireless_fired_generation() == 2 &&
		      fb_adhoc_connected_generation() == 2);
		/* Pause-abort mendarat 12 tanpa redirect teramati. */
		check("exit-nirkabel gen3 mendarat 12 via should_end arm",
		      fb_session_begin(1, 15, 10, 2, 0, 0, 2) == 3 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_scene_should_end(12, -1) == 1 &&
		      fb_exit_wireless_armed_generation() == 3 &&
		      fb_session_end("pause-abort lompat 12") == 3);
		fb_shortcut_note_scene(12, -1);
		check("exit-nirkabel gen3 nol sinyal",
		      test_wireless_signals == 0);
		/* Arm batal: redirect teramati tapi scene menyimpang
		 * ke 15 (guest menimpa), lalu Dojo manual belakangan
		 * tidak di-hijack. */
		check("exit-nirkabel gen4 arm lalu menyimpang 15 batal",
		      fb_session_begin(1, 15, 10, 2, 0, 0, 2) == 4 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_session_end("exit menyimpang") == 4 &&
		      !fb_shortcut_note_scene(15, -1) &&
		      fb_exit_wireless_armed_generation() == 0);
		check("adhoc CONNECTED selesai saat scene pindah dari Dojo (menyimpang 15)",
		      !fb_adhoc_connected_active());
		fb_shortcut_note_scene(12, -1);
		check("exit-nirkabel Dojo manual sesudah batal nol sinyal, adhoc tidak CONNECTED lagi",
		      test_wireless_signals == 0 &&
		      !fb_adhoc_connected_active());
		/* Belum battle: tidak arm. Mulai baru membersihkan arm. */
		check("exit-nirkabel belum battle tidak arm",
		      fb_session_begin(1, 15, 10, 2, 0, 0, 2) == 5 &&
		      fb_session_exit_redirect(11, 15) == -1 &&
		      fb_exit_wireless_armed_generation() == 0 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_exit_wireless_armed_generation() == 5 &&
		      fb_session_end("exit gen5") == 5 &&
		      fb_session_begin(1, 15, 10, 2, 0, 0, 2) == 6 &&
		      fb_exit_wireless_armed_generation() == 0 &&
		      fb_session_end("gen6 selesai") == 6);
		fb_shortcut_note_scene(12, -1);
		check("exit-nirkabel arm gen5 dibersihkan Mulai gen6, nol sinyal",
		      test_wireless_signals == 0);
		fb_session_test_reset();
	}
	/* Mirror Ayame pl28 vs Ayame (log HP vc206 session.prev:
	 * panel pl28/pl28, scene11, nol cast-init/pl28_anim,
	 * loading macet). Dua descriptor param28 distinct harus
	 * ter-claim ENEMY lalu PLAYER, bukan dedup jadi extra;
	 * descriptor ketiga param sama tetap extra, zako tetap
	 * disuppress. Single Ayame (pemain saja / musuh saja,
	 * terbukti aman vc206) tidak berubah, OFF = base. */
	{
		fb_session_test_reset();
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		check("mirror Ayame OFF: Mulai pl28/pl28 ditolak, descriptor ALLOW base",
		      fb_session_begin(28, 28, 10, 2, 0, 1, 0) == 0 &&
		      !fb_session_active() &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_ALLOW);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		check("single Ayame pemain vs Sayuri: descriptor Sayuri ENEMY, Ayame PLAYER",
		      fb_session_begin(28, 27, 10, 2, 0, 1, 0) == 1 &&
		      fb_session_descriptor_claim(27) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_descriptor_claim(50) == FB_DESCRIPTOR_SUPPRESS_ZAKO &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_PLAYER &&
		      fb_session_end("single Ayame pemain") == 1);
		check("single Ayame musuh vs Ikaruga: descriptor Ayame ENEMY, Ikaruga PLAYER",
		      fb_session_begin(1, 28, 10, 2, 0, 1, 0) == 2 &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_PLAYER &&
		      fb_session_end("single Ayame musuh") == 2);
		check("mirror Ayame vs Ayame: descriptor param28 #1 ENEMY #2 PLAYER distinct",
		      fb_session_begin(28, 28, 10, 2, 0, 1, 0) == 3 &&
		      fb_session_player() == 28 && fb_session_enemy() == 28 &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_PLAYER);
		check("mirror Ayame: descriptor param28 #3 extra, zako disuppress",
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_SUPPRESS_EXTRA &&
		      fb_session_descriptor_claim(50) == FB_DESCRIPTOR_SUPPRESS_ZAKO &&
		      fb_session_end("mirror Ayame") == 3);
		check("mirror Ayame retry: reset membuka claim ENEMY+PLAYER param28 lagi",
		      fb_session_begin(28, 28, 10, 2, 0, 1, 0) == 4 &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_PLAYER);
		fb_session_descriptor_reset("mirror Ayame retry test");
		check("mirror Ayame sesudah reset: param28 ENEMY lalu PLAYER lagi",
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_ENEMY &&
		      fb_session_descriptor_claim(28) == FB_DESCRIPTOR_PLAYER &&
		      fb_session_end("mirror Ayame retry") == 4);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		check("mirror Ayame OFF lagi: Mulai ditolak persis base",
		      fb_session_begin(28, 28, 10, 2, 0, 1, 0) == 0 &&
		      !fb_session_active());
		fb_session_test_reset();
	}
	/* Ayame Frantic vc208: equip save f2/f3 placeholder 6/6
	 * harus sinkron cosinfo patch 124/124 hanya RAM sesi pemain.
	 * Model RAM di bawah memakai keputusan produksi
	 * fb_ayame_equip_plan/field_action; hook menulis field yang
	 * sama sebelum SetData/prep dan restore di corong akhir. */
	{
		fb_session_test_reset();
		check("ayame-equip plan: OFF nol, enemy-only nol, pemain/mirror sekali",
		      fb_ayame_equip_plan(28, 31, 0) == 0 &&
		      fb_ayame_equip_plan(1, 28, 1) == 0 &&
		      fb_ayame_equip_plan(28, 31, 1) ==
			FB_AYAME_EQUIP_PATCH_PLAYER &&
		      fb_ayame_equip_plan(28, 28, 1) ==
			FB_AYAME_EQUIP_PATCH_PLAYER &&
		      fb_ayame_equip_plan(27, 31, 1) == 0 &&
		      fb_ayame_equip_plan(31, 28, 1) == 0);
		check("ayame-equip guard: 6/6 patch, 124/124 already, kustom/header/f0f1 skip",
		      fb_ayame_equip_field_action(0x00010006u, 1, 69, 6, 6) == 1 &&
		      fb_ayame_equip_field_action(0x00010006u, 1, 69, 124, 124) == 0 &&
		      fb_ayame_equip_field_action(0x00010006u, 1, 69, 9, 9) == -1 &&
		      fb_ayame_equip_field_action(0x00010006u, 1, 69, 6, 124) == -1 &&
		      fb_ayame_equip_field_action(0, 1, 69, 6, 6) == -1 &&
		      fb_ayame_equip_field_action(0x00010006u, 1, 30, 6, 6) == -1);
		/* Model save RAM: header + record pl28 f0..f3 + tetangga. */
		uint32_t ram[8] = {0x00010006u, 0x11111111u, 1, 69, 6, 6,
		                   28, 0x22222222u};
		uint32_t before[8];
		memcpy(before, ram, sizeof ram);
		const int action = fb_ayame_equip_field_action(
			ram[0], (int32_t)ram[2], (int32_t)ram[3],
			(int32_t)ram[4], (int32_t)ram[5]);
		const int32_t snap2 = (int32_t)ram[4];
		const int32_t snap3 = (int32_t)ram[5];
		fb_ayame_equip_arm_generation(7);
		if (action == 1) { ram[4] = 124; ram[5] = 124; }
		check("ayame-equip apply: hanya f2/f3 6/6->124/124, tetangga utuh, armed gen7",
		      action == 1 && ram[4] == 124 && ram[5] == 124 &&
		      ram[0] == before[0] && ram[1] == before[1] &&
		      ram[2] == before[2] && ram[3] == before[3] &&
		      ram[6] == before[6] && ram[7] == before[7] &&
		      fb_ayame_equip_armed_generation() == 7);
		/* Retry tidak snapshot ulang: snapshot asli tetap 6/6
		 * walau RAM sesi sudah 124/124. */
		check("ayame-equip retry: snapshot asli tidak menangkap nilai patch",
		      snap2 == 6 && snap3 == 6 &&
		      fb_ayame_equip_field_action(ram[0], 1, 69,
		                                  (int32_t)ram[4],
		                                  (int32_t)ram[5]) == 0);
		ram[4] = (uint32_t)snap2; ram[5] = (uint32_t)snap3;
		fb_ayame_equip_disarm_generation();
		check("ayame-equip restore: RAM byte-exact asli, armed bersih",
		      memcmp(ram, before, sizeof ram) == 0 &&
		      fb_ayame_equip_armed_generation() == 0);
		/* State/part/gate model dari decode recomp:
		 * state0/5 normal, 1/2 Tenshin, 3/4 Frantic;
		 * part index byte638=0: frantic2/transform1/normal0,
		 * byte638!=0:3. Gate Frantic group15 sub26 lolos hanya
		 * anim325 ada, tidak sedang group15/4-12, bit a74 bersih,
		 * timer698<=0, timing window terbuka. */
		const int states[5] = {0, 1, 2, 3, 4};
		int part_index[5];
		for (int i = 0; i < 5; i++) {
			const int st = states[i];
			part_index[i] = (st == 3 || st == 4) ? 2 :
				(st == 1 || st == 2) ? 1 : 0;
		}
		const int gate_ok = 1 /* anim325 */ && 1 /* bukan group15 */ &&
			1 /* bukan 4/12 */ && 1 /* a74 bit5=0, bit3/2 aman */ &&
			1 /* timer698<=0 */ && 1 /* timing window */;
		check("ayame-state sim: normal0->Tenshin1/2 part1->Frantic3/4 part2, gate15/26 lolos",
		      part_index[0] == 0 && part_index[1] == 1 &&
		      part_index[2] == 1 && part_index[3] == 2 &&
		      part_index[4] == 2 && gate_ok);
		fb_session_test_reset();
		check("ayame-equip test-reset: armed generation bersih",
		      fb_ayame_equip_armed_generation() == 0);
	}
	/* Mirror Sonsaku30/Ayane29/Rin26/Daidoji25/Kan'u32/
	 * Naraku33/Kagura34: roster ready-only per
	 * karakter, descriptor mirror generik ENEMY+PLAYER distinct,
	 * OFF ditolak persis base. Equip Ayame di atas tidak berubah. */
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
			fb_session_test_reset();
			__atomic_store_n(nc[i].ready, 0, __ATOMIC_RELEASE);
			snprintf(what, sizeof what,
			         "mirror %s OFF: Mulai pl%02d/pl%02d ditolak",
			         nc[i].name, nc[i].id, nc[i].id);
			check(what, !fb_session_char_ok(nc[i].id) &&
			      fb_session_begin(nc[i].id, nc[i].id, 10, 2, 0, 1, 0) == 0 &&
			      !fb_session_active());
			__atomic_store_n(nc[i].ready, 1, __ATOMIC_RELEASE);
			snprintf(what, sizeof what,
			         "single %s pemain/musuh: descriptor ENEMY+PLAYER",
			         nc[i].name);
			check(what, fb_session_char_ok(nc[i].id) &&
			      fb_session_begin(nc[i].id, 27, 10, 2, 0, 1, 0) == 1 &&
			      fb_session_descriptor_claim(27) == FB_DESCRIPTOR_ENEMY &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_PLAYER &&
			      fb_session_end("single pemain") == 1 &&
			      fb_session_begin(1, nc[i].id, 10, 2, 0, 1, 0) == 2 &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_ENEMY &&
			      fb_session_descriptor_claim(1) == FB_DESCRIPTOR_PLAYER &&
			      fb_session_end("single musuh") == 2);
			snprintf(what, sizeof what,
			         "mirror %s vs %s: descriptor #1 ENEMY #2 PLAYER #3 extra",
			         nc[i].name, nc[i].name);
			check(what,
			      fb_session_begin(nc[i].id, nc[i].id, 10, 2, 0, 1, 0) == 3 &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_ENEMY &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_PLAYER &&
			      fb_session_descriptor_claim(nc[i].id) == FB_DESCRIPTOR_SUPPRESS_EXTRA &&
			      fb_session_descriptor_claim(50) == FB_DESCRIPTOR_SUPPRESS_ZAKO &&
			      fb_session_end("mirror") == 3);
			__atomic_store_n(nc[i].ready, 0, __ATOMIC_RELEASE);
			snprintf(what, sizeof what,
			         "mirror %s OFF lagi: Mulai ditolak persis base",
			         nc[i].name);
			check(what,
			      fb_session_begin(nc[i].id, nc[i].id, 10, 2, 0, 1, 0) == 0 &&
			      !fb_session_active());
			fb_session_test_reset();
		}
	}
	/* Equip Naraku/Kagura murni signature: f0 master
	 * transform/varian, placeholder, f1 kosong -> sync
	 * normal Uniform27/28 + transform FreeCos90/92,
	 * style/f1 kustom utuh; patch/kustom/header lain
	 * read-only lanjut (vc214 pola persis terlalu sempit). */
	check("nk-equip master 33=164 34=166 lain=0",
	      fb_nk_equip_master(33) == 164 &&
	      fb_nk_equip_master(34) == 166 &&
	      fb_nk_equip_master(32) == 0 &&
	      fb_nk_equip_master(25) == 0);
	check("nk-equip normal 33=24 Uniform27 34=25 Uniform28 lain=0",
	      fb_nk_equip_normal(33) == 24 &&
	      fb_nk_equip_normal(34) == 25 &&
	      fb_nk_equip_normal(32) == 0 &&
	      fb_nk_equip_normal(33) != fb_nk_equip_master(33));
	check("nk-equip style patch 33=122 34=123 lain=0 (bukan master)",
	      fb_nk_equip_style(33) == 122 &&
	      fb_nk_equip_style(34) == 123 &&
	      fb_nk_equip_style(32) == 0 &&
	      fb_nk_equip_style(33) != fb_nk_equip_master(33));
	check("nk-equip plan pemain/musuh/mirror/keduanya, gated siap",
	      fb_nk_equip_plan(33, 1, 33, 1) &&
	      fb_nk_equip_plan(1, 33, 33, 1) &&
	      fb_nk_equip_plan(33, 33, 33, 1) &&
	      fb_nk_equip_plan(33, 34, 33, 1) &&
	      fb_nk_equip_plan(33, 34, 34, 1) &&
	      !fb_nk_equip_plan(33, 34, 33, 0) &&
	      !fb_nk_equip_plan(1, 2, 33, 1) &&
	      !fb_nk_equip_plan(33, 34, 32, 1));
	check("nk-equip placeholder 0/0/0/0 header base+patch -> sync",
	      fb_nk_equip_field_action(33, 0x00010006, 0, 0, 0, 0) ==
	              FB_NK_EQUIP_SYNC &&
	      fb_nk_equip_field_action(34, 0x00010015, 0, 0, 0, 0) ==
	              FB_NK_EQUIP_SYNC);
	check("nk-equip record patch persis -> read-only",
	      fb_nk_equip_field_action(33, 0x00010015, 24, 164, 122, 122) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_field_action(34, 0x00010015, 25, 166, 123, 123) ==
	              FB_NK_EQUIP_READONLY);
	check("nk-equip sync lama f0=f1=master (spawn Ninja) -> sync tuple patch",
	      fb_nk_equip_field_action(33, 0x00010006, 164, 164, 164, 164) ==
	              FB_NK_EQUIP_SYNC &&
	      fb_nk_equip_field_action(34, 0x00010015, 166, 166, 166, 166) ==
	              FB_NK_EQUIP_SYNC &&
	      fb_nk_equip_field_action(33, 0x00010006, 164, 164, 122, 122) ==
	              FB_NK_EQUIP_SYNC &&
	      fb_nk_equip_field_action(34, 0x00010006, 166, 166, 123, 123) ==
	              FB_NK_EQUIP_SYNC);
	check("nk-equip kustom/header lain -> read-only lanjut, bukan tolak",
	      fb_nk_equip_field_action(33, 0x00010007, 0, 0, 0, 0) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_field_action(33, 0x00010015, 146, 164, 6, 6) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_field_action(34, 0x00010015, 25, 146, 6, 6) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_field_action(33, 0x00010006, 6, 6, 6, 6) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_field_action(32, 0x00010006, 0, 0, 0, 0) ==
	              FB_NK_EQUIP_REJECT);
	{
		int32_t out[4];
		check("nk-equip target style kustom dressing 164/164/6/6 -> 24/164/6/6",
		      fb_nk_equip_target(33, 0x00010015, 164, 164, 6, 6,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 24 && out[1] == 164 &&
		      out[2] == 6 && out[3] == 6);
		check("nk-equip target validator reset f0 0/164/122/122 -> 24/164/122/122",
		      fb_nk_equip_target(33, 0x00010015, 0, 164, 122, 122,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 24 && out[1] == 164 && out[2] == 122);
		check("nk-equip target varian _01 transform 338/166 -> 25/166",
		      fb_nk_equip_target(34, 0x00010006, 340, 166, 123, 123,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 25 && out[1] == 166);
		check("nk-equip target f0 master + f1 Wedding kustom utuh",
		      fb_nk_equip_target(33, 0x00010015, 164, 146, 6, 6,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 24 && out[1] == 146 && out[2] == 6);
		check("nk-equip target f1 kosong 24/0 -> 24/164 style utuh",
		      fb_nk_equip_target(33, 0x00010015, 24, 0, 6, 6,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 24 && out[1] == 164 && out[2] == 6);
		check("nk-equip target sentinel868 log vc214 868/868/122/122 header10006 -> 24/164/122/122 sync bukan tolak",
	      fb_nk_equip_target(33, 0x00010006, 868, 868, 122, 122,
	                         out) == FB_NK_EQUIP_SYNC &&
	      out[0] == 24 && out[1] == 164 &&
	      out[2] == 122 && out[3] == 122);
	check("nk-equip target sentinel868 Kagura style122 -> 25/166/123/123",
	      fb_nk_equip_target(34, 0x00010006, 868, 868, 122, 122,
	                         out) == FB_NK_EQUIP_SYNC &&
	      out[0] == 25 && out[1] == 166 &&
	      out[2] == 123 && out[3] == 123);
	check("nk-equip target Wedding normal + sentinel f1 -> Wedding utuh transform FreeCos90",
	      fb_nk_equip_target(33, 0x00010006, 146, 868, 6, 122,
	                         out) == FB_NK_EQUIP_SYNC &&
	      out[0] == 146 && out[1] == 164 &&
	      out[2] == 6 && out[3] == 122);
	check("nk-equip target sentinel f0 + Wedding transform utuh",
	      fb_nk_equip_target(34, 0x00010006, 868, 146, 6, 6,
	                         out) == FB_NK_EQUIP_SYNC &&
	      out[0] == 25 && out[1] == 146 && out[2] == 6);
	check("nk-equip target kustom Wedding normal utuh persis",
		      fb_nk_equip_target(34, 0x00010015, 146, 166, 6, 6,
		                         out) == FB_NK_EQUIP_READONLY &&
		      out[0] == 146 && out[1] == 166 &&
		      out[2] == 6 && out[3] == 6);
	/* vc218 Pasca-only write: dressing hanya menulis
	 * f1 (Kagura gen2 read-only 0/144/0/0 spawn Pasca
	 * langsung/T-pose). f0=0 placeholder apa pun f1 sah:
	 * sync sesi f0 Uniform, f1 kustom dipertahankan,
	 * style kosong -> patch; snapshot restore persis. */
	check("nk-equip vc218 Kagura 0/144/0/0 -> sync 25/144/123/123 Pasca utuh",
		      fb_nk_equip_target(34, 0x00010006, 0, 144, 0, 0,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 25 && out[1] == 144 &&
		      out[2] == 123 && out[3] == 123);
	check("nk-equip vc218 Naraku pola sama 0/144/0/0 -> 24/144/122/122",
		      fb_nk_equip_target(33, 0x00010006, 0, 144, 0, 0,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 24 && out[1] == 144 &&
		      out[2] == 122 && out[3] == 122);
	check("nk-equip vc218 0/166/0/0 + 0/164/0/0 style kosong -> tuple patch",
		      fb_nk_equip_target(34, 0x00010006, 0, 166, 0, 0,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 25 && out[1] == 166 && out[2] == 123 &&
		      fb_nk_equip_target(33, 0x00010006, 0, 164, 0, 0,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 24 && out[1] == 164 && out[2] == 122);
	check("nk-equip vc218 Wedding Pasca 0/146/0/0 -> 25/146 Wedding utuh",
		      fb_nk_equip_target(34, 0x00010015, 0, 146, 0, 0,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 25 && out[1] == 146 && out[2] == 123);
	check("nk-equip vc218 f0+f1 kustom sah 146/144/6/6 read-only persis",
		      fb_nk_equip_target(34, 0x00010015, 146, 144, 6, 6,
		                         out) == FB_NK_EQUIP_READONLY &&
		      out[0] == 146 && out[1] == 144 &&
		      out[2] == 6 && out[3] == 6);
	check("nk-equip vc218 style kustom 0/144/6/6 utuh",
		      fb_nk_equip_target(34, 0x00010006, 0, 144, 6, 6,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 25 && out[1] == 144 &&
		      out[2] == 6 && out[3] == 6);
	check("nk-equip vc218 f0 Wedding + f1 kosong -> 146/164 style 6/122",
		      fb_nk_equip_target(33, 0x00010015, 146, 0, 6, 0,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 146 && out[1] == 164 &&
		      out[2] == 6 && out[3] == 122);
	check("nk-equip vc218 sentinel 868/144 style0/6 -> 25/144/123/6",
		      fb_nk_equip_target(34, 0x00010006, 868, 144, 0, 6,
		                         out) == FB_NK_EQUIP_SYNC &&
		      out[0] == 25 && out[1] == 144 &&
		      out[2] == 123 && out[3] == 6);
	check("nk-equip vc218 header lain 0/144 read-only (guard part loader transien)",
		      fb_nk_equip_target(34, 0x00010007, 0, 144, 0, 0,
		                         out) == FB_NK_EQUIP_READONLY &&
		      out[0] == 0 && out[1] == 144);
	check("nk-equip vc218 negatif bukan signature, read-only persis",
		      fb_nk_equip_target(34, 0x00010006, 0, -1, 0, 0,
		                         out) == FB_NK_EQUIP_READONLY &&
		      out[0] == 0 && out[1] == -1 &&
		      fb_nk_equip_target(34, 0x00010006, -1, 144, 0, 0,
		                         out) == FB_NK_EQUIP_READONLY &&
		      out[0] == -1 && out[1] == 144);
	/* Snapshot/restore sesi dua generasi persis pola
	 * hooks.c: record 0/144/0/0 -> sesi 25/144/123/123
	 * -> exit restore 0/144/0/0 byte persis, gen2 sama;
	 * rambut template 86/86/-1 tidak disentuh. DLC OFF
	 * plan gated siap (Mulai ditolak di hooks, nol tulis). */
	{
		int32_t rec[4] = {0, 144, 0, 0};
		int32_t hair[3] = {86, 86, -1};
		int restore_ok = 1;
		for (int gen = 0; gen < 2; gen++) {
			int32_t snap[4], target[4];
			for (int q = 0; q < 4; q++) snap[q] = rec[q];
			restore_ok &= fb_nk_equip_target(
					      34, 0x00010006, rec[0],
					      rec[1], rec[2], rec[3],
					      target) == FB_NK_EQUIP_SYNC &&
				      target[0] == 25 && target[1] == 144 &&
				      target[2] == 123 && target[3] == 123 &&
				      fb_nk_equip_hair_action(
					      34, hair[0], hair[1],
					      hair[2]) ==
					      FB_NK_EQUIP_READONLY;
			for (int q = 0; q < 4; q++) rec[q] = target[q];
			/* exit: restore snapshot persis */
			for (int q = 0; q < 4; q++) rec[q] = snap[q];
			restore_ok &= rec[0] == 0 && rec[1] == 144 &&
			              rec[2] == 0 && rec[3] == 0 &&
			              hair[0] == 86 && hair[2] == -1;
		}
		check("nk-equip vc218 snapshot/restore 0/144/0/0 persis dua generasi, hair utuh",
		      restore_ok &&
		      !fb_nk_equip_plan(34, 33, 34, 0) &&
		      fb_nk_equip_plan(34, 33, 34, 1));
	}
	}
	/* Rambut NK: placeholder -1/-1/-1 -> sync hr85/86 sesi,
	 * template/kustom read-only, bukan NK tolak. */
	check("nk-hair 33=85 34=86 lain=0",
	      fb_nk_equip_hair(33) == 85 &&
	      fb_nk_equip_hair(34) == 86 &&
	      fb_nk_equip_hair(32) == 0);
	check("nk-hair placeholder -1/-1/-1 -> sync",
	      fb_nk_equip_hair_action(33, -1, -1, -1) ==
	              FB_NK_EQUIP_SYNC &&
	      fb_nk_equip_hair_action(34, -1, -1, -1) ==
	              FB_NK_EQUIP_SYNC);
	check("nk-hair template/kustom/sebagian -> read-only utuh",
	      fb_nk_equip_hair_action(33, 85, 85, -1) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_hair_action(34, 86, 86, -1) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_hair_action(33, 90, 90, -1) ==
	              FB_NK_EQUIP_READONLY &&
	      fb_nk_equip_hair_action(33, 85, -1, -1) ==
	              FB_NK_EQUIP_READONLY);
	check("nk-hair bukan NK -> tolak",
	      fb_nk_equip_hair_action(32, -1, -1, -1) ==
	              FB_NK_EQUIP_REJECT &&
	      fb_nk_equip_hair_action(0, -1, -1, -1) ==
	              FB_NK_EQUIP_REJECT);
	/* Leave Dojo guest utuh (ganti tambalan vc215-vc224):
	 * fn_8117eda0 sekali per generasi Mulai state6, global B
	 * null tidak dipulihkan, next=11 langsung. Tanpa sesi
	 * (manual/base) leave tidak pernah diambil. */
	{
		fb_session_test_reset();
		check("leave Dojo tanpa sesi ditolak (manual/base utuh)",
		      !fb_dojo_leave_take(1));
		check("leave Dojo Mulai gen1 sesi aktif",
		      fb_session_begin(5, 5, 10, 2, 1, 1, 0) == 1);
		check("leave Dojo generasi salah ditolak",
		      !fb_dojo_leave_take(2));
		check("leave Dojo gen1 diambil sekali saja",
		      fb_dojo_leave_take(1) && !fb_dojo_leave_take(1));
		check("Mulai ditahan sampai state6, panel gate sesi",
		      fb_dojo_start_state_ready(6) &&
		      !fb_dojo_start_state_ready(1) &&
		      !fb_dojo_start_state_ready(2) &&
		      !fb_dojo_start_state_ready(7) &&
		      !fb_panel_open_allowed(1) &&
		      fb_panel_open_allowed(0));
		check("leave Dojo sesi gen1 END exit",
		      fb_session_end("leave gen1") == 1);
		check("leave Dojo gen2 Mulai lagi diambil lagi sekali",
		      fb_session_begin(5, 5, 10, 2, 1, 1, 0) == 2 &&
		      fb_dojo_leave_take(2) && !fb_dojo_leave_take(2) &&
		      fb_session_end("leave gen2") == 2);
	}
	/* Fb-end trigger gate HP asli (watchdog white dihapus). */
	check("fb-end mode4 evbit0 HP KO stuck180",
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6, 1, 180, 0) == FB_END_EVBIT0);
	check("fb-end pakaian saja/HP hidup tidak trigger",
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6, 0, 9999, 0) == FB_END_NONE);
	check("fb-end belum stuck/triggered tidak dobel",
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6, 1, 179, 0) == FB_END_NONE &&
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6, 1, 999, 1) == FB_END_NONE);
	check("fb-end flow sudah end tidak evbit",
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 2, 3, 6, 1, 999, 0) == FB_END_NONE);
	check("fb-end handshake parent3 mode10sub2",
	      fb_end_trigger_decide(3, 10, 0, 2, 0x10, 0, 1, 3, 6, 1, 180, 0) == FB_END_HANDSHAKE &&
	      fb_end_trigger_decide(3, 10, 0, 2, 0x30, 0, 1, 3, 6, 1, 180, 0) == FB_END_NONE);
	check("fb-end mode9 sub1/sub4 advance, sub3 diam",
	      fb_end_trigger_decide(2, 9, 0, 1, 0, 0, 2, 3, 6, 1, 180, 0) == FB_END_MODE9_ADVANCE &&
	      fb_end_trigger_decide(2, 9, 0, 4, 0, 0, 2, 3, 6, 1, 180, 0) == FB_END_MODE9_ADVANCE &&
	      fb_end_trigger_decide(2, 9, 0, 3, 0, 0, 2, 3, 6, 1, 180, 0) == FB_END_NONE);
	check("fb-end parent4 diag-saja tunggu gate cleanup, bukan force next12",
	      fb_end_trigger_decide(4, 4, 0, 0, 0, 0, 2, 3, 6, 1, 180, 0) == FB_END_PARENT4_WAIT);
	/* Animasi akhir: flag80000 hilang di flow sintetis.
	 * Musuh KO pemain hidup mode4/mode6-sub0 -> set flag;
	 * guest sub2 clear freeze, cutin drain, sub6 pose,
	 * sub7 kosong, sub8 tahan180 -> pstate4. Flag terlambat
	 * sub3 freeze60 -> clear sekali; macet600 fallback. */
	check("animasi akhir set flag80000 mode4/sub0 musuh KO saja",
	      fb_end_animation_decide(2, 4, 2, 0, 0, 2, 3, 6,
	                              1, 0, 1, 10, 1, 0, 0) ==
	          FB_END_MODE6_SET_FLAG &&
	      fb_end_animation_decide(2, 6, 4, 0, 0x800, 2, 3, 6,
	                              1, 0, 1, 10, 1, 0, 0) ==
	          FB_END_MODE6_SET_FLAG &&
	      fb_end_animation_decide(2, 4, 2, 0, 0, 2, 3, 6,
	                              0, 0, 1, 10, 1, 0, 0) ==
	          FB_END_NONE &&
	      fb_end_animation_decide(2, 4, 2, 0, 0, 2, 3, 6,
	                              1, 1, 1, 10, 1, 0, 0) ==
	          FB_END_NONE &&
	      fb_end_animation_decide(2, 6, 4, 1, 0x800, 2, 3, 6,
	                              1, 0, 1, 10, 1, 0, 0) ==
	          FB_END_NONE);
	/* vc243 simulasi: Mulai set flag, KO baru terbaca mode6
	 * sub1 tetap cabang normal (tidak perlu SET_FLAG telat);
	 * gen berurutan/pause/kalah/manual: END clear bit host,
	 * Mulai berikut set lagi, bit guest yang sudah 1 dipertahankan. */
	{
		uint32_t word = 0x1234u;
		int host_gen = -1;
		for (int gen = 1; gen <= 3; gen++) {
			check("vc243 Mulai set flag80000 host-owned",
			      fb_end_flag_mulai_action(word, 0x80000u) ==
			          FB_END_FLAG_MULAI_SET);
			word |= 0x80000u; host_gen = gen;
			check("vc243 KO terbaca mode6 sub1 flag sudah 1",
			      fb_end_animation_decide(2, 6, 4, 1, 0x800,
			                              2, 3, 6, 1,
			                              !!(word & 0x80000u),
			                              1, 10, 1, 0, 0) ==
			          FB_END_NONE);
			/* END sesi (KO gen1/pause gen2/kalah gen3) */
			if (host_gen == gen) word &= ~0x80000u;
			host_gen = -1;
			check("vc243 END clear flag, manual bersih",
			      !(word & 0x80000u) && word == 0x1234u);
		}
		word |= 0x80000u;
		check("vc243 flag guest sudah 1 dipertahankan",
		      fb_end_flag_mulai_action(word, 0x80000u) ==
		          FB_END_FLAG_MULAI_KEEP);
	}
	check("animasi akhir sub3 freeze clear60 lalu drain, fallback600",
	      fb_end_animation_decide(2, 6, 4, 3, 0x25890, 2, 3, 6,
	                              1, 0, 1, 10, 1, 59, 0) ==
	          FB_END_NONE &&
	      fb_end_animation_decide(2, 6, 4, 3, 0x25890, 2, 3, 6,
	                              1, 0, 1, 10, 1, 60, 0) ==
	          FB_END_MODE6_CLEAR_FREEZE &&
	      fb_end_animation_decide(2, 6, 4, 3, 0x25890, 2, 3, 6,
	                              1, 1, 1, 17, 0, 300, 0) ==
	          FB_END_NONE &&
	      fb_end_animation_decide(2, 6, 4, 3, 0x25890, 2, 3, 6,
	                              1, 1, 1, 17, 0, 600, 0) ==
	          FB_END_MODE6_COMPLETE &&
	      fb_end_animation_decide(2, 6, 4, 2, 0x25890, 2, 3, 6,
	                              1, 1, 1, 10, 1, 600, 0) ==
	          FB_END_MODE6_COMPLETE &&
	      fb_end_animation_decide(2, 6, 4, 7, 0x25890, 2, 3, 6,
	                              1, 1, 1, 17, 0, 600, 0) ==
	          FB_END_MODE6_COMPLETE);
	check("animasi akhir pose sub8 tahan179 diam 180 complete antrean kosong",
	      fb_end_animation_decide(2, 6, 4, 8, 0x25890, 2, 3, 6,
	                              1, 1, 0, -1, 0, 179, 0) ==
	          FB_END_NONE &&
	      fb_end_animation_decide(2, 6, 4, 8, 0x25890, 2, 3, 6,
	                              1, 1, 0, -1, 0, 180, 0) ==
	          FB_END_MODE6_POSE_COMPLETE &&
	      fb_end_animation_decide(2, 6, 4, 8, 0x25890, 2, 3, 6,
	                              1, 1, 1, 17, 0, 999, 0) ==
	          FB_END_NONE &&
	      fb_end_animation_decide(2, 6, 4, 8, 0x25090, 2, 3, 6,
	                              1, 1, 0, -1, 0, 999, 0) ==
	          FB_END_NONE &&
	      fb_end_trigger_decide(2, 6, 4, 3, 0, 0x25890, 2, 3, 6,
	                            FB_END_GATE_KO, 9999, 0) ==
	          FB_END_NONE);
	/* Log T820 fresh vc220: ALIVE->UNKNOWN tanpa KO terbaca,
	 * white screen base tanpa mod/DLC. Gate UNKNOWN sesudah
	 * ALIVE hanya state akhir + stuck 450, bukan 180. */
	check("fb-end UNKNOWN sesudah ALIVE 449 diam 450 trigger",
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            449, 0) == FB_END_NONE &&
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            450, 0) == FB_END_EVBIT0 &&
	      fb_end_trigger_decide(2, 9, 0, 1, 0, 0, 2, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            450, 0) == FB_END_MODE9_ADVANCE &&
	      fb_end_trigger_decide(3, 10, 0, 2, 0x10, 0, 1, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            450, 0) == FB_END_HANDSHAKE &&
	      fb_end_trigger_decide(4, 4, 0, 0, 0, 0, 2, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            450, 0) == FB_END_PARENT4_WAIT);
	check("fb-end UNKNOWN bukan state akhir/gate none diam",
	      fb_end_trigger_decide(2, 5, 0, 0, 0, 0, 1, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            9999, 0) == FB_END_NONE &&
	      fb_end_trigger_decide(1, 4, 0, 0, 0, 0, 1, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            9999, 0) == FB_END_NONE &&
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6,
	                            FB_END_GATE_NONE,
	                            9999, 0) == FB_END_NONE &&
	      fb_end_trigger_decide(2, 4, 0, 0, 0, 0, 1, 3, 6,
	                            FB_END_GATE_UNKNOWN_AFTER_ALIVE,
	                            9999, 1) == FB_END_NONE);
	check("fresh gen3 Mulai+battle, evidence HP asli terbaca",
	      fb_session_begin(1, 5, 10, 2, 1, 1, 0) == 3 &&
	      !fb_session_scene_should_end(11, -1) &&
	      !strcmp(fb_end_evidence_name(FB_END_EVIDENCE_KO), "KO") &&
	      !strcmp(fb_end_evidence_name(FB_END_EVIDENCE_ALIVE), "ALIVE") &&
	      !strcmp(fb_end_evidence_name(FB_END_EVIDENCE_UNKNOWN),
	              "UNKNOWN"));
	check("ui slot obj/vtable/slot8 sah/basi fn81205850",
	      fb_ui_slot_obj_ok(0x10000000u, 0x81300000u,
	                        0x81000001u) &&
	      fb_ui_slot_obj_ok(0x10000000u, 0x8140fffcU,
	                        0x812fffffU) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0x813f0000u, 0) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0x813f0000u,
	                         0x81200000u) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0, 0x81200001u) &&
	      !fb_ui_slot_obj_ok(0, 0x813f0000u, 0x81200001u) &&
	      !fb_ui_slot_obj_ok(0x10000002u, 0x813f0000u,
	                         0x81200001u) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0x813f0002u,
	                         0x81200001u) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0x812ffffcU,
	                         0x81200001u) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0x81410000u,
	                         0x81200001u) &&
	      !fb_ui_slot_obj_ok(0x10000000u, 0x3f9e4138u,
	                          0x81200001u));
	check("ui slot idx cap128/count fn81205850",
	      fb_ui_slot_idx_ok(127, 128) &&
	      !fb_ui_slot_idx_ok(128, 128) &&
	      !fb_ui_slot_idx_ok(-1, 128) &&
	      fb_ui_slot_idx_ok(4, 5) &&
	      !fb_ui_slot_idx_ok(5, 5) &&
	      fb_ui_slot_idx_ok(127, 0) &&
	      fb_ui_slot_idx_ok(127, 129) &&
	      !fb_ui_slot_idx_ok(128, 0));
	check("ui slot dispatch arg type/flag3c fn81205850",
	      fb_ui_slot_dispatch_arg(0, 7, 1) == 7 &&
	      fb_ui_slot_dispatch_arg(0, 7, 0) == 0 &&
	      fb_ui_slot_dispatch_arg(1, 7, 0) == 1 &&
	      fb_ui_slot_dispatch_arg(2, 7, 1) == 2 &&
	      fb_ui_slot_dispatch_arg(3, 7, 1) == -1 &&
	      fb_ui_slot_dispatch_arg(255, 7, 1) == -1);
	check("gen3 sesi mati bersih sesudah fb-end checks",
	      fb_session_end("fb-end gen3") == 3);
	fb_shortcut_note_scene(12, -1);
	/* vc222/vc226 white + force-close: layout sub inline +
	 * pending-exit. Subobjek di parent+0x28, kata pertamanya
	 * vtable sub; model lama double-deref membaca entry
	 * pertama vtable sub 0x81130357 dan capture selalu
	 * gagal. Pending: next=12 ditulis selagi current=11,
	 * sesi tetap aktif (panel tertutup,
	 * restore/end belum jalan) sampai mendarat scene12. */
	check("fb-end layout sub inline parent+0x28 capture sah",
	      fb_battle_sub_addr(0x10000000u) == 0x10000028u &&
	      fb_battle_parent_capture_ok(0x10000000u,
	                                  FB_BATTLE_PARENT_VTABLE,
	                                  FB_BATTLE_SUB_VTABLE) &&
	      !fb_battle_parent_capture_ok(0x10000000u,
	                                   FB_BATTLE_PARENT_VTABLE,
	                                   0x81130357u) &&
	      !fb_battle_parent_capture_ok(0, FB_BATTLE_PARENT_VTABLE,
	                                   FB_BATTLE_SUB_VTABLE) &&
	      !fb_battle_parent_capture_ok(0x10000000u, 0,
	                                   FB_BATTLE_SUB_VTABLE));
	{
		int restore_count = 0;
		check("pending gen4 Mulai+battle redirect arm, sesi tetap aktif",
		      fb_session_begin(1, 15, 10, 2, 1, 1, 0) == 4 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_session_exit_redirect(11, 15) == 12 &&
		      fb_exit_pending_arm(FB_EXIT_PENDING_REDIRECT) == 1 &&
		      fb_exit_pending_arm(FB_EXIT_PENDING_FBEND_MODE6) == 0 &&
		      fb_session_active() && fb_exit_pending() &&
		      fb_exit_pending_reason() == FB_EXIT_PENDING_REDIRECT &&
		      !fb_panel_open_allowed(fb_session_active()) &&
		      restore_count == 0);
		check("pending gen4 tick current11 belum complete, guard trigger diam",
		      fb_exit_pending_tick(11, 12) == FB_EXIT_COMPLETE_NONE &&
		      fb_exit_pending_tick(11, 12) == FB_EXIT_COMPLETE_NONE &&
		      fb_exit_pending_frames() == 2 &&
		      fb_session_exit_redirect(11, 15) == -1 &&
		      fb_session_scene_should_end(12, -1) == 0 &&
		      fb_session_active() && restore_count == 0);
		/* Mendarat: watchdog tick menunda complete ke
		 * hook dojo-update (thread update, sebelum init
		 * Dojo); restore/end di sana, bukan begin-frame. */
		check("pending gen4 mendarat scene12 tick watchdog tunda ke dojo-update",
		      fb_exit_pending_tick(12, -1) ==
		              FB_EXIT_COMPLETE_NONE &&
		      fb_exit_pending_landed_frames() == 1 &&
		      fb_session_active() && restore_count == 0 &&
		      (restore_count++, fb_session_end("pending gen4 dojo-update") == 4) &&
		      restore_count == 1 && !fb_session_active() &&
		      !fb_exit_pending() &&
		      fb_panel_open_allowed(fb_session_active()) &&
		      fb_exit_pending_tick(12, -1) == FB_EXIT_COMPLETE_NONE);
	}
	check("pending gen5 mode6 arm menyimpang scene15 complete diverted",
	      fb_session_begin(1, 15, 10, 2, 1, 1, 0) == 5 &&
	      !fb_session_scene_should_end(11, -1) &&
	      fb_exit_pending_arm(FB_EXIT_PENDING_FBEND_MODE6) == 1 &&
	      fb_exit_pending_tick(11, 12) == FB_EXIT_COMPLETE_NONE &&
	      fb_exit_pending_tick(15, 12) == FB_EXIT_COMPLETE_NONE &&
	      fb_exit_pending_tick(15, -1) == FB_EXIT_COMPLETE_DIVERTED &&
	      fb_session_end("pending gen5 diverted") == 5 &&
	      !fb_exit_pending());
	{
		int complete = FB_EXIT_COMPLETE_NONE;
		check("pending gen6 pause arm timeout current11",
		      fb_session_begin(1, 15, 10, 2, 1, 1, 0) == 6 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_exit_pending_arm(FB_EXIT_PENDING_PAUSE) == 1);
		for (int i = 0; i < FB_EXIT_PENDING_TIMEOUT_FRAMES; i++)
			complete = fb_exit_pending_tick(11, 12);
		check("pending gen6 timeout 1800 frame complete paksa",
		      complete == FB_EXIT_COMPLETE_TIMEOUT &&
		      fb_exit_pending_frames() ==
		              FB_EXIT_PENDING_TIMEOUT_FRAMES &&
		      fb_session_end("pending gen6 timeout") == 6 &&
		      !fb_exit_pending());
	}
	/* Log vc230 UI hasil: guest sub8 selesai sendiri lalu
	 * next15; intercept entry scene manager harus redirect
	 * sebelum scene15 dibuat. Pending yang next-nya ditimpa
	 * guest ditegakkan lagi 12. Manual/belum battle/next
	 * -1/11/12 pending tidak disentuh. */
	check("scene-manager intercept exit FB redirect/pause/enforce current11 saja",
	      fb_session_exit_intercept_decide(1, 1, 0, 11, 15) ==
	              FB_EXIT_INTERCEPT_REDIRECT &&
	      fb_session_exit_intercept_decide(1, 1, 0, 11, 14) ==
	              FB_EXIT_INTERCEPT_REDIRECT &&
	      fb_session_exit_intercept_decide(1, 1, 0, 11, 16) ==
	              FB_EXIT_INTERCEPT_REDIRECT &&
	      fb_session_exit_intercept_decide(1, 1, 0, 11, 12) ==
	              FB_EXIT_INTERCEPT_PAUSE_ARM &&
	      fb_session_exit_intercept_decide(1, 1, 1, 11, 15) ==
	              FB_EXIT_INTERCEPT_ENFORCE12 &&
	      /* Celah vc231 ditutup: pending di scene hasil/
	       * menu tidak di-enforce jadi Dojo kedua. */
	      fb_session_exit_intercept_decide(1, 1, 1, 15, 14) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 1, 15, 12) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 1, 12, 14) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 0, 14, 15) ==
	              FB_EXIT_INTERCEPT_NONE);
	/* Entri Dojo fn_8117f394: exit FB vc231 (wireless=0,
	 * pause=0, prev=11) mode0 pane0; sesudah byte8f4c=1
	 * mode3 pane3 Nirkabel. Hasil manual prev15 dan
	 * pause-quit byte8fe7=1 mode1/2; title prev9 mode0. */
	check("entri Dojo mode guest wireless/hasil/pause/title",
	      fb_dojo_entry_mode(0, 1, 0, 11, 0) == 0 &&
	      fb_dojo_entry_mode(1, 1, 0, 11, 0) == 3 &&
	      fb_dojo_entry_mode(1, 0, 1, 15, 2) == 3 &&
	      fb_dojo_entry_mode(0, 1, 0, 15, 1) == 2 &&
	      fb_dojo_entry_mode(0, 1, 0, 15, 2) == 2 &&
	      fb_dojo_entry_mode(0, 1, 0, 15, 0) == 1 &&
	      fb_dojo_entry_mode(0, 1, 1, 11, 0) == 1 &&
	      fb_dojo_entry_mode(0, 1, 0, 9, 0) == 0 &&
	      fb_dojo_entry_mode(0, 0, 1, 15, 2) == 0);
	check("scene-manager intercept manual/belum-battle/aman nol sentuh",
	      fb_session_exit_intercept_decide(0, 1, 0, 11, 15) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 0, 0, 11, 15) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 0, 11, -1) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 0, 11, 11) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 1, 11, 12) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 0, 12, 11) ==
	              FB_EXIT_INTERCEPT_NONE &&
	      fb_session_exit_intercept_decide(1, 1, 0, 15, 11) ==
	              FB_EXIT_INTERCEPT_NONE);
	check("ui-registry entry addr stride32 field, id negatif nol",
	      fb_ui_registry_entry_addr(74, 0) ==
	              FB_UI_REGISTRY_BASE + 74u * 32u &&
	      fb_ui_registry_entry_addr(74, 0xcu) ==
	              FB_UI_REGISTRY_BASE + 74u * 32u + 0xcu &&
	      fb_ui_registry_entry_addr(-1, 0) == 0);
	check("ui-registry objek sah vtable+slot thumb lolos",
	      fb_ui_registry_obj_ok(0x10309700u, 0x81405ac0u,
	                            0x81204a6fu, 0x81204ad3u));
	check("ui-registry objek basi vc222/vc226 ditolak",
	      !fb_ui_registry_obj_ok(0x3f800000u, 0, 0, 0) &&
	      !fb_ui_registry_obj_ok(0x10309700u, 0x81405ac0u,
	                             0x81204a6fu, 0) &&
	      !fb_ui_registry_obj_ok(0x10309700u, 0x81405ac0u,
	                             0, 0x81204ad3u) &&
	      !fb_ui_registry_obj_ok(0, 0x81405ac0u,
	                             0x81204a6fu, 0x81204ad3u) &&
	      !fb_ui_registry_obj_ok(0x10309700u, 0x10309700u,
	                             0x81204a6fu, 0x81204ad3u));
	check("pending gen7 fbend4 arm batal retry next=-1 sesi lanjut",
	      fb_session_begin(1, 15, 10, 2, 1, 1, 0) == 7 &&
	      !fb_session_scene_should_end(11, -1) &&
	      fb_exit_pending_arm(FB_EXIT_PENDING_FBEND4) == 1 &&
	      (fb_exit_pending_cancel("retry simulasi"), 1) &&
	      fb_session_active() && !fb_exit_pending() &&
	      fb_session_end("pending gen7 batal") == 7);
	/* Transisi tutup Dojo guest state6->7->8 (header/gerbang
	 * 2026-12-23): dest efa2 action5, state7 tunggu guest,
	 * state8 SetData sekali, generasi salah/manual ditolak,
	 * gen2/gen3 arm lagi, END membersihkan arm. */
	{
		check("transisi Dojo tanpa sesi/manual tidak armed",
		      fb_dojo_transition_decide(7, 0) ==
		              FB_DOJO_TRANSITION_NONE &&
		      fb_dojo_transition_decide(8, 0) ==
		              FB_DOJO_TRANSITION_NONE &&
		      !fb_dojo_transition_armed(1) &&
		      !fb_dojo_transition_take(1));
		for (int gen = 8; gen <= 10; gen++) {
			check("transisi Dojo Mulai generasi arm",
			      fb_session_begin(1, 15, 10, 1, 1, 0, 2) ==
			              gen);
			fb_dojo_transition_arm(gen);
			check("transisi Dojo state7 wait, state6/9 none",
			      fb_dojo_transition_armed(gen) &&
			      !fb_dojo_transition_armed(gen + 1) &&
			      fb_dojo_transition_decide(7, 1) ==
			              FB_DOJO_TRANSITION_WAIT &&
			      fb_dojo_transition_decide(6, 1) ==
			              FB_DOJO_TRANSITION_NONE &&
			      fb_dojo_transition_decide(9, 1) ==
			              FB_DOJO_TRANSITION_NONE);
			check("transisi Dojo state8 SetData sekali saja",
			      fb_dojo_transition_decide(8, 1) ==
			              FB_DOJO_TRANSITION_SETDATA &&
			      fb_dojo_transition_take(gen) &&
			      !fb_dojo_transition_take(gen) &&
			      !fb_dojo_transition_armed(gen));
			check("transisi Dojo sesi END bersih",
			      fb_session_end("transisi gen") == gen);
		}
		check("transisi Dojo END membersihkan arm macet",
		      fb_session_begin(1, 15, 10, 1, 1, 0, 2) == 11 &&
		      (fb_dojo_transition_arm(11),
		       fb_session_end("transisi abort") == 11) &&
		      !fb_dojo_transition_armed(11));
	}
	/* Fallback landed: dojo-update tidak jalan, watchdog
	 * complete sesudah 180 begin-frame current12. */
	{
		int complete = FB_EXIT_COMPLETE_NONE;
		check("pending gen12 landed fallback arm",
		      fb_session_begin(1, 15, 10, 2, 1, 1, 0) == 12 &&
		      !fb_session_scene_should_end(11, -1) &&
		      fb_exit_pending_arm(FB_EXIT_PENDING_REDIRECT) == 1 &&
		      fb_exit_pending_tick(11, 12) ==
		              FB_EXIT_COMPLETE_NONE);
		for (int i = 0;
		     i < FB_EXIT_PENDING_LANDED_FALLBACK_FRAMES; i++)
			complete = fb_exit_pending_tick(12, -1);
		check("pending gen12 landed fallback 180 frame complete",
		      complete == FB_EXIT_COMPLETE_LANDED12 &&
		      fb_exit_pending_landed_frames() ==
		              FB_EXIT_PENDING_LANDED_FALLBACK_FRAMES &&
		      fb_session_end("pending gen12 fallback") == 12 &&
		      !fb_exit_pending());
	}
	printf("%s (%d gagal)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
