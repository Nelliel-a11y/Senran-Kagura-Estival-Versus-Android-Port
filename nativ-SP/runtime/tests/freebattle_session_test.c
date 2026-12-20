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
#include "freebattle_session.h"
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
	printf("%s (%d gagal)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
