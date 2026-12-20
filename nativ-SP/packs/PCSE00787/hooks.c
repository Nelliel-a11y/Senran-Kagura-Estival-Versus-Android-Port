/*
 * Senran Kagura: Estival Versus (PCSE00787) hooks, built into this game alone
 * (runtime/build.py RECOMP_PACK_SOURCES). pack.toml's HOOKS= places them.
 *
 * Native 60 (v82): the guest paces itself to 30 fps in its present function
 * (fn_81225f4a busy-waits on sceKernelGetProcessTimeLow until
 * 60/(swap+1) fps), so capping the vblank waits alone never produced 60
 * unique guest frames. The one global swap interval [0x81b609d8] drives both
 * that pacing target and the display callback's WaitSetFrameBufMulti(swap+1);
 * the game's init (fn_81225486) is its only writer and writes 1 (30 fps).
 * The engine is elapsed-time: begin-frame (fn_81225bee) measures
 * delta60 = elapsed_us * 1e-6 * 60 into [0x81b609f0] (~2.0 at 30 fps, ~1.0
 * at 60), and gameplay timers/animation read it, so swap=0 gives 60 unique
 * updates/s at normal game speed for delta-based systems. This hook runs at
 * begin-frame entry every frame and follows the effective rate, so toggling
 * the setting mid-game and the movie fallback (effective 30) retime pacing
 * automatically. At 30 it writes 1: the game's own behaviour, untouched.
 * RECOMP_SENRAN_NATIVE60_OFF=1 forces swap=1 for bisection.
 *
 * Native 45 (v90): swap=0 as at 60 (the guest has no 45 target: 60/(swap+1)
 * is 60 or 30), and display.c's host grid paces SetFrameBuf at an absolute
 * 22.222 ms, so delta60 reads ~1.333 and frame_dt hands a fixed 1/45.
 * Movie fallback (effective 30) writes swap=1 back, as at 60.
 */
#include "hooks.h"
#include <time.h>   /* v84 anim-cadence log clock */


/* v153 Free Battle session start (Nelliel phone v152 + simulation):
 * v152 started SetData/prep/scene11 from begin-frame while the Dojo task
 * stayed alive, so the wireless menu drew over battle; it also left the
 * selected character at Homura (prep fn_81081610 keeps save+0xc for a
 * cleared mission) and never called flow-skip fn_810812ba, so the
 * Asuka-Homura dialogue flow type1 still ran.
 *
 * Scene table decoded from eboot: Dojo=12 ctor fn_8117e93c vtable
 * 0x813f7900 update fn_8117f65c; battle=11 ctor fn_8113a838;
 * mission-select=15 ctor fn_81139300.  Scene manager fn_8101661e adds
 * the next scene but does not delete the old one; the task dispatcher
 * deletes a task only when its update returns 3.  Therefore Mulai is
 * consumed in the live Dojo update: snapshot panel, selected=panel,
 * SetData(1,25), prep, flow-skip, next=11, fn_81228bb2(this,0), return
 * 3 (skip original update).  No five story/event resets and no
 * mission-select leave on the Dojo object.
 *
 * Full-max/mob/placement scope is the process-local session in
 * freebattle_session.h, active only from this Mulai until battle exit
 * or an external/manual SetData.  Terapkan alone changes no mission. */
#include "freebattle_session.h"
#include "senran_camera.h"   /* v174 global kamera basi gen2 */
#include "startup_timing.h"   /* v174 elapsed scene startup log-only */
void fn_8107fb14(Cpu *c);
void fn_81081610(Cpu *c);
void fn_810812ba(Cpu *c);
void fn_81228bb2(Cpu *c);
/* v173 akar gen2 force-close (log v172 11:05:58, Imu vs Mirai stok):
 * owner part count 2/4/6 tetapi parts=0.  Rantai guest terdecode:
 * fn_811c2b2a -> fn_810f1328(owner,desc,parts=0) -> alokasi parts
 * fn_812278d2(align16,count*0x2f0,file,tag,line) -> bila tabel
 * debug-alloc penuh fungsi itu return 0 -> owner+0x28=0 ->
 * fn_810f1622 part-create diskip guard -> accessor fn_810f4e74 ->
 * caller fn_8116a906 [part+0xb8] vtable+0xa8 = 0, call-to-0
 * lr 0x8116a97f.  Tabel debug-alloc: init fn_812266cc(0x800) dari
 * fn_8122a2bc, entry 0xcc byte, tabel [0x81b609f4], kapasitas
 * [0x81b609f8]; alloc return 0 bila tidak ada slot kosong, free
 * fn_81227a16 mengosongkan slot.  Kapasitas asli hanya 2048 entri
 * untuk seluruh proses: dressing + battle gen1 (termasuk retry
 * spawn zako yang disuppress) menghabiskannya, load gen2 gagal
 * alokasi parts kecil (1504/3008/4512 byte) walau RAM cukup.
 * Fix lifecycle: naikkan kapasitas tabel saat init ke 8192 entri
 * (memblock ~1,7 MB, semantik alloc/free sama persis) + log
 * used/capacity tiap Mulai/exit/part-skip supaya log HP berikutnya
 * membuktikan tabel tidak lagi penuh di gen2/gen3.  Guard part
 * dipertahankan sebagai jaring terakhir, bukan fix utama. */
#define SENRAN_DBGALLOC_TABLE 0x81b609f4u
#define SENRAN_DBGALLOC_CAP   0x81b609f8u
#define SENRAN_DBGALLOC_STRIDE 0xccu
#define SENRAN_DBGALLOC_CAP_V173 8192
static void senran_dbgalloc_stats(const char *where) {
	const uint32_t table = RD32(SENRAN_DBGALLOC_TABLE);
	const int cap = (int32_t)RD32(SENRAN_DBGALLOC_CAP);
	int used = 0;
	if (table && cap > 0 && cap <= 65536)
		for (int i = 0; i < cap; i++)
			if (RD32(table + (uint32_t)i * SENRAN_DBGALLOC_STRIDE)) used++;
	fprintf(stderr,
	        "    dbgalloc: %s table=%#x used=%d capacity=%d generation=%d (v173 tabel debug-alloc guest)\n",
	        where, table, used, cap,
	        fb_session_active() ? fb_session_generation() : 0);
}
void recomp_hook_senran_dbgalloc_init(Cpu *c) {   /* fn_812266cc entry */
	if (c->r[0] == 0x800u) {
		c->r[0] = SENRAN_DBGALLOC_CAP_V173;
		fprintf(stderr,
		        "    dbgalloc: kapasitas tabel debug-alloc 2048 -> %d entri (v173, cegah parts=0 gen2)\n",
		        SENRAN_DBGALLOC_CAP_V173);
	}
}
/* v174 akar crash gen2 log v173 (call-to-0 lr 0x81085a9f sebelum
 * cast, dbgalloc tidak penuh, nol part-guard): global kamera
 * [0x8140e378] masih menunjuk objek di blok Dojo terhapus sesudah
 * exit gen1 + dressing; load battle gen2 memakai ulang wilayah
 * itu sebelum setter fn_81085f68 memasang kamera battle, jadi
 * update fn_81085a5c membaca vtable/entry 0 lalu blx 0. Fix
 * sempit: kosongkan global saat Mulai diterima (sesudah
 * prep/flow-skip, sebelum next-scene=11/Dojo return3) supaya
 * update kamera mengambil jalur null bawaan game 0x81085f3c
 * sampai setter battle jalan. Setter di-log old->new hanya saat
 * berubah. Detail decode: runtime/core/senran_camera.h. */
static void senran_camera_clear_for_battle(int generation,
                                           uint32_t dojo_task) {
	const uint32_t old = RD32(SENRAN_CAMERA_GLOBAL);
	if (senran_camera_should_clear(old))
		WR32(SENRAN_CAMERA_GLOBAL, 0);
	fprintf(stderr,
	        "    camera: global [0x8140e378] %#x -> 0 generation=%d dojo=%#x %s (v174 cegah kamera basi blok Dojo terhapus, jalur null fn_81085a5c->0x81085f3c sampai setter battle)\n",
	        old, generation, dojo_task,
	        old ? "cleared" : "already-null");
}
void recomp_hook_senran_camera_set(Cpu *c) {   /* fn_81085f68 entry */
	const uint32_t old = RD32(SENRAN_CAMERA_GLOBAL);
	const uint32_t new_obj = c->r[0];
	if (old != new_obj)
		fprintf(stderr,
		        "    camera: setter fn_81085f68 %#x -> %#x ra=%#x session=%d generation=%d (v174 log berubah saja)\n",
		        old, new_obj, c->r[14], fb_session_active(),
		        fb_session_active() ? fb_session_generation() : 0);
}
static int senran_fb_last_counter = -1;
static int senran_fb_internal_setdata;
static int senran_fb_unit_patched;
static int senran_fb_saved_selected, senran_fb_saved_partner1;
static int senran_fb_saved_partner2, senran_fb_have_saved_selected;
static uint32_t senran_fb_unit25(uint32_t *base_out) {
	const uint32_t raw = RD32(0x819b9b7cu + 0x104u);
	for (int k = 0; k < 2; k++) {
		const uint32_t b = k ? raw - 4u : raw;
		if (!b || RD32(b) != 175u) continue;
		const uint32_t u = b + RD32(b + 4u + 25u * 24u);
		if ((int16_t)RD16(u) == 25 && (int16_t)RD16(u + 2) == 5 &&
		    (int16_t)RD16(u + 4) == 0) {
			if (base_out) *base_out = b;
			return u;
		}
	}
	if (base_out) *base_out = 0;
	return 0;
}
static void senran_fb_restore_guest(const char *reason) {
	if (senran_fb_have_saved_selected) {
		const int cur = (int32_t)RD32(0x81933e9cu);
		WR32(0x81933e9cu, (uint32_t)senran_fb_saved_selected);
		WR32(0x81933ea0u, (uint32_t)senran_fb_saved_partner1);
		WR32(0x81933ea4u, (uint32_t)senran_fb_saved_partner2);
		fprintf(stderr,
		        "    freebattle session: selected pl%d -> pl%d, partners %d/%d restored (%s, v153)\n",
		        cur, senran_fb_saved_selected, senran_fb_saved_partner1,
		        senran_fb_saved_partner2, reason);
		senran_fb_have_saved_selected = 0;
	}
	if (senran_fb_unit_patched) {
		const uint32_t unit = senran_fb_unit25(NULL);
		if (unit) {
			const int stage = (int16_t)RD16(unit + 16);
			const int player = (int16_t)RD16(unit + 32);
			WR16(unit + 16, 10); WR16(unit + 32, 5);
			fprintf(stderr,
			        "    freebattle session: unit25 stage bg%d->bg10 player pl%d->pl5 restored (%s, v153)\n",
			        stage, player, reason);
		}
		senran_fb_unit_patched = 0;
	}
}
static void senran_cast_registry_clear(const char *reason);
static void senran_fb_end_session(const char *reason) {
	if (!fb_session_active()) return;
	senran_dbgalloc_stats("session end");   /* v173 bukti lifecycle tabel */
	senran_cast_registry_clear(reason);   /* v171: cast basi run ini mati */
	senran_fb_restore_guest(reason);
	fb_session_end(reason);
}
static int senran_fb_counter_pending(int *counter_out) {
	const int counter = settings_int("freebattle_cpu_counter", 0);
	if (counter_out) *counter_out = counter;
	if (senran_fb_last_counter < 0) {
		senran_fb_last_counter = counter; /* boot: old setting never starts */
		return 0;
	}
	return settings_int("freebattle_cpu_start", 0) &&
	       counter != senran_fb_last_counter;
}
static void senran_fb_scene_watchdog(void) {
	(void)senran_fb_counter_pending(NULL); /* initialize at boot */
	/* v156 exit-freeze evidence (Nelliel: white screen on pressing exit
	 * again, audio still playing, texture budget 160): log every scene
	 * transition and any begin-frame gap >500 ms, session or not, so the
	 * next log separates guest stall (no begin-frame) from present stall
	 * (begin-frame runs, scene stuck) and names the transition duration.
	 * Audio continuing only proves the CRI thread lives. */
	{ static int lc = -999, ln = -999; static uint64_t last_us, trans_us;
	  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	  const uint64_t now = (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000;
	  const int cur = (int32_t)RD32(0x81426128u), nxt = (int32_t)RD32(0x8142612cu);
	  if (last_us && now - last_us > 500000ull)
		fprintf(stderr, "    scene-freeze: begin-frame gap %.2f s current=%d next=%d session=%d (v156 exit counter)\n",
		        (now - last_us) / 1e6, cur, nxt, fb_session_active());
	  if (cur != lc || nxt != ln) {
		fprintf(stderr, "    scene: current %d->%d next %d->%d session=%d transition-age %.2f s startup-elapsed %.3f s (v156/v174)\n",
		        lc, cur, ln, nxt, fb_session_active(), trans_us ? (now - trans_us) / 1e6 : 0.0,
		        startup_elapsed_s());
		lc = cur; ln = nxt; trans_us = now;
	  }
	  last_us = now; }
	const int current = (int32_t)RD32(0x81426128u);
	int next = (int32_t)RD32(0x8142612cu);
	/* Skip logo/timer Free Battle armed saja: current=2,
	 * next=-1 -> tulis next=9 (title) sekali per generasi.
	 * v184: title awal itu mengantre next=3 dan boot balik
	 * logo/net/DLC, jadi antrean 9->3 ditahan di bawah.
	 * MAIN manual/auto mati
	 * dan next terisi tidak disentuh (fb_shortcut_boot_skip_next).
	 * Cover/save picker/Continue/scene12/Homura misi1/exit
	 * Nirkabel sesudah title tidak berubah. Log scene frame
	 * berikut membuktikan konsumsi 2->9 (atau guest menimpa
	 * jadi 2->3 = boot normal, tanpa tulis kedua). */
	{ const int boot_skip = fb_shortcut_boot_skip_next(current, next);
	  if (boot_skip >= 0) {
		WR32(0x8142612cu, (uint32_t)boot_skip);
		fprintf(stderr,
		        "    freebattle cover auto: skip logo/timer current=%d next %d->%d generation=%d cover=%d save-slot=%d, antrean balik 9->3 akan ditahan, title/Continue/save picker tetap (armed saja, sekali per generasi)\n",
		        current, next, boot_skip, fb_shortcut_generation(),
		        fb_cover_state(), fb_selected_save_slot());
		next = boot_skip;
	  } }
	/* v185 tahan balik-logo: title scene9 awal mengantre
	 * next=3 (log v184 1,660 dtk, dikonsumsi frame berikut).
	 * Watchdog begin-frame melihatnya sebelum konsumsi dan
	 * menulis -1; title yang sama lanjut state3->4. Bila
	 * terlewat (current sudah 3), boot normal aman, tidak
	 * dipotong paksa ke title kedua. */
	if (fb_shortcut_boot_hold_next(current, next)) {
		static int hold_gen = -1; static unsigned holds;
		if (hold_gen != fb_shortcut_generation()) {
			hold_gen = fb_shortcut_generation(); holds = 0;
		}
		WR32(0x8142612cu, (uint32_t)-1);
		if (++holds <= 3 || holds % 60 == 0)
			fprintf(stderr,
			        "    freebattle cover auto: tahan balik-logo current=9 next 3->-1 hold=%u generation=%d cover=%d save-slot=%d load-verified=%d (v185 title awal tidak mengantre logo/movie/net/DLC)\n",
			        holds, fb_shortcut_generation(),
			        fb_cover_state(), fb_selected_save_slot(),
			        fb_load_verified());
		next = -1;
	}
	/* v181: panel sudah dipilih di launcher; Dojo pertama =
	 * overlay apply overlay sekali + counter sekali, langsung
	 * battle tanpa Mulai kedua/panel. MAIN tidak pernah armed. */
	if (fb_shortcut_note_scene(current, next))
		fprintf(stderr,
		        "    freebattle cover: scene12 Dojo current=%d next=%d load-verified=%d continue-attempts=%d, overlay apply+counter sekali (save terbaru, kostum dressing ikut)\n",
		        current, next, fb_load_verified(),
		        fb_continue_attempts());
	if (current == FB_SESSION_SCENE_BATTLE &&
	    fb_cover_battle_reached())
		fprintf(stderr,
		        "    freebattle cover: battle scene11 tercapai, cover lepas generation=%d (exit nanti menu Nirkabel asli)\n",
		        fb_shortcut_generation());
	/* v181 boot di belakang cover opak: skip logo/timer 2->9
	 * di atas (bila jendela current=2 terlewat, logo/net-check
	 * jalan sendiri dan OpMovie scene8 pulse START/Cross
	 * seperti sebelumnya), title Continue
	 * retry+verifikasi dialog load, input asli di-shield.
	 * Timeout = cover Lanjut manual (bukan uncover diam-diam). */
	{ static int auto_scene = -999, auto_gen = -1;
	  static uint64_t auto_start_ms, scene_start_ms;
	  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	  const uint64_t now_ms = (uint64_t)ts.tv_sec * 1000ull +
	                          (uint64_t)ts.tv_nsec / 1000000ull;
	  if (current != auto_scene) {
		auto_scene = current; scene_start_ms = now_ms;
		if (fb_shortcut_auto_active())
			fprintf(stderr,
			        "    freebattle cover auto: scene=%d next=%d generation=%d cover=%d load-verified=%d (v181 di belakang cover)\n",
			        current, next, fb_shortcut_generation(),
			        fb_cover_state(), fb_load_verified());
	  }
	  if (fb_shortcut_auto_active()) {
		if (auto_gen != fb_shortcut_generation()) {
			auto_gen = fb_shortcut_generation();
			auto_start_ms = now_ms;
		}
		if (current == FB_SESSION_SCENE_DOJO) {
			/* auto selesai; cover tetap sampai battle */
			fb_shortcut_auto_done();
			fprintf(stderr,
			        "    freebattle cover auto: Dojo tercapai, auto selesai generation=%d load-verified=%d, apply+counter overlay\n",
			        auto_gen, fb_load_verified());
		} else if (fb_shortcut_auto_timed_out(
		                   (long long)auto_start_ms,
		                   (long long)now_ms)) {
			fb_cover_need_manual(FB_MANUAL_TIMEOUT);
			fprintf(stderr,
			        "    freebattle cover auto: TIMEOUT %d ms scene=%d next=%d generation=%d save-slot=%d load-verified=%d continue-attempts=%d cover=%d, cover Lanjut manual tampil (start tertunda tetap, Nirkabel tetap ada)\n",
			        FB_SHORTCUT_AUTO_TIMEOUT_MS, current, next,
			        auto_gen, fb_selected_save_slot(),
			        fb_load_verified(), fb_continue_attempts(),
			        fb_cover_state());
		} else if (current == 8) {
			const uint32_t mask = fb_shortcut_movie_mask(
				current, next,
				(long long)(now_ms - scene_start_ms));
			if (mask != fb_shortcut_inject_mask()) {
				fb_shortcut_set_inject(mask);
				if (mask)
					fprintf(stderr,
					        "    freebattle cover auto: injeksi %s scene8 OpMovie t=%llu ms generation=%d\n",
					        mask == FB_SHORTCUT_BTN_START
					                ? "START" : "Cross",
					        (unsigned long long)(now_ms -
					                             scene_start_ms),
					        auto_gen);
			}
		} else if (current != 9 && fb_shortcut_inject_mask()) {
			fb_shortcut_set_inject(0);
		}
	  } else if (fb_shortcut_inject_mask() && current != 9) {
		fb_shortcut_set_inject(0);
	  } }
	if (!fb_session_active()) return;
	/* v172 pause-abort leak guard: SetData eksternal ditahan
	 * tetapi transisi keluar battle tidak pernah datang ->
	 * akhiri sesi supaya tidak bocor ke misi manual. */
	if (current == FB_SESSION_SCENE_BATTLE &&
	    fb_session_abort_held_tick()) {
		senran_fb_end_session("pause-abort ditahan tanpa transisi "
		                      "keluar battle, sesi diakhiri anti-bocor (v172)");
		return;
	}
	/* v171: TIDAK ada panel Free Battle auto-open sesudah exit
	 * (koreksi Nelliel). Menang/kalah/pause-abort mendarat menu
	 * Nirkabel asli game; panel hanya bila Nirkabel dipilih lagi. */
	static int last_current = -999, last_next = -999, last_generation = -1;
	const int generation = fb_session_generation();
	if (generation != last_generation) {
		last_generation = generation; last_current = -999; last_next = -999;
	}
	if (current != last_current || next != last_next) {
		fprintf(stderr,
		        "    freebattle session: scene generation=%d current=%d next=%d (v153 watchdog)\n",
		        generation, current, next);
		last_current = current; last_next = next;
	}
	const int redirect = fb_session_exit_redirect(current, next);
	if (redirect >= 0) {
		/* v155: menang/kalah langsung Dojo/Nirkabel.  Scene15
		 * mission-select tidak pernah dibuat, jadi layar hasil,
		 * EXP/save dialog, SetData(1,26) dan preview cast tidak
		 * jalan; EXP/save tidak berubah dan run berikutnya mulai
		 * dari Dojo bersih seperti run pertama. */
		static unsigned redirects;
		WR32(0x8142612cu, (uint32_t)redirect);
		fprintf(stderr,
		        "    freebattle session: battle exit next %d->%d redirect #%u generation=%d; hasil misi/EXP/save diskip, langsung menu Nirkabel asli tanpa panel FB (v171)\n",
		        next, redirect, ++redirects, generation);
		senran_fb_end_session("battle exit redirect menu Nirkabel asli, skip hasil/EXP, tanpa panel FB (v171)");
		return;
	}
	if (fb_session_scene_should_end(current, next)) {
		char reason[96];
		snprintf(reason, sizeof reason, "battle exit scene current=%d next=%d",
		         current, next);
		senran_fb_end_session(reason);
	}
}
int recomp_hook_senran_dojo_update(Cpu *c) { /* fn_8117f65c entry; 1=skip */
	const uint32_t self = c->r[0];
	const uint32_t vtable = self ? RD32(self) : 0;
	const int current = (int32_t)RD32(0x81426128u);
	const int next = (int32_t)RD32(0x8142612cu);
	int counter = 0;
	const int pending = senran_fb_counter_pending(&counter);
	static unsigned calls;
	if (++calls <= 3 || calls % 600 == 0)
		fprintf(stderr,
		        "    freebattle hook: dojo-update call #%u this=%#x vtable=%#x current=%d next=%d pending=%d session=%d (v153 hook inserted)\n",
		        calls, self, vtable, current, next, pending, fb_session_active());
	if (!pending) {
		if (fb_session_active())
			senran_fb_end_session("Dojo update without Mulai (stale session)");
		return 0;
	}
	if (!fb_session_dojo_start_allowed(vtable, current, next, pending)) {
		fprintf(stderr,
		        "    freebattle session: Mulai counter=%d REJECTED this=%#x vtable=%#x current=%d next=%d (need live Dojo scene12, no queued scene; v153)\n",
		        counter, self, vtable, current, next);
		senran_fb_last_counter = counter; /* never start stale later */
		return 0;
	}
	if (!settings_int("freebattle_active", 0)) {
		fprintf(stderr,
		        "    freebattle session: Mulai counter=%d REJECTED panel not applied/active (v153)\n",
		        counter);
		senran_fb_last_counter = counter;
		return 0;
	}
	if (fb_session_active())
		senran_fb_end_session("new Mulai replaces stale session");
	const int player = settings_int("freebattle_player", 1);
	const int enemy = settings_int("freebattle_enemy", 15);
	const int stage = settings_int("freebattle_stage", 10);
	const int level_max = settings_int("freebattle_level_max", 1);
	const int hpsp_full = settings_int("freebattle_hpsp_full", 1);
	const int practice = settings_int("freebattle_practice", 0);
	const int ai = settings_int("freebattle_ai", 2);
	/* v172: registry cast dibersihkan di begin juga (bukan hanya
	 * end), supaya cast gen0/manual sebelum Mulai tidak ikut
	 * terbaca sebagai cast sesi ini oleh cheat HP/SP. */
	senran_cast_registry_clear("begin Mulai baru (v172)");
	senran_dbgalloc_stats("begin Mulai");   /* v173: used/capacity sebelum load gen berikutnya */
	senran_fb_saved_selected = (int32_t)RD32(0x81933e9cu);
	senran_fb_saved_partner1 = (int32_t)RD32(0x81933ea0u);
	senran_fb_saved_partner2 = (int32_t)RD32(0x81933ea4u);
	senran_fb_have_saved_selected = 1;
	const int generation = fb_session_begin(player, enemy, stage, level_max,
	                                        hpsp_full, practice, ai);
	if (!generation) {
		senran_fb_have_saved_selected = 0;
		senran_fb_last_counter = counter;
		fprintf(stderr,
		        "    freebattle session: Mulai counter=%d REJECTED invalid panel player=%d enemy=%d stage=%d (v153)\n",
		        counter, player, enemy, stage);
		return 0;
	}
	uint32_t saved[16];
	for (int i = 0; i < 16; i++) saved[i] = c->r[i];
	/* Prep keeps save+0xc on a cleared mission: panel player must be
	 * there before SetData/prep.  Partners start empty; prep writes
	 * unit25's -1/-1.  Originals restore at session end. */
	WR32(0x81933e9cu, (uint32_t)player);
	WR32(0x81933ea0u, 0xffffffffu);
	WR32(0x81933ea4u, 0xffffffffu);
	fprintf(stderr,
	        "    freebattle mode: Mulai counter=%d generation=%d Dojo task=%#x selected pl%d->pl%d, SetData(1,25)+prep+flow-skip+scene11 (v153)\n",
	        counter, generation, self, senran_fb_saved_selected, player);
	senran_fb_internal_setdata = 1;
	c->r[0] = 1; c->r[1] = 25; c->r[14] = 0x8117f65cu;
	fn_8107fb14(c);
	senran_fb_internal_setdata = 0;
	c->r[14] = 0x8117f65cu;
	fn_81081610(c);
	const uint32_t ctrl = 0x819b9b7cu;
	const int flow_count = (int32_t)RD32(ctrl + 0x40u);
	const int flow_before = (int32_t)RD32(ctrl + 0x48u);
	const uint32_t flow_base = RD32(ctrl + 0x11cu);
	const int flow_type_before = flow_base && flow_before >= 0 &&
		flow_before < flow_count
		? (int16_t)RD16(flow_base + (uint32_t)flow_before * 8u) : -999;
	c->r[14] = 0x8117f65cu;
	fn_810812ba(c); /* native mission-confirm dialogue skip */
	int flow_after = (int32_t)RD32(ctrl + 0x48u);
	int flow_type_after = flow_base && flow_after >= 0 && flow_after < flow_count
		? (int16_t)RD16(flow_base + (uint32_t)flow_after * 8u) : -999;
	if (flow_base && flow_count > 0 && flow_count <= 64 &&
	    flow_type_after != 5 && flow_type_after != 6) {
		int16_t types[64];
		for (int i = 0; i < flow_count; i++)
			types[i] = (int16_t)RD16(flow_base + (uint32_t)i * 8u);
		const int want = fb_session_flow_skip_index(types, flow_count, flow_before);
		WR32(ctrl + 0x48u, (uint32_t)want);
		fprintf(stderr,
		        "    freebattle dialog: native flow-skip landed index=%d type=%d, fallback index=%d (v153)\n",
		        flow_after, flow_type_after, want);
		flow_after = want;
		flow_type_after = flow_after < flow_count ? types[flow_after] : -999;
	}
	fprintf(stderr,
	        "    freebattle dialog: flow index %d(type%d)->%d(type%d) count=%d; Girl Heart/Asuka-Homura dialogue skipped, panel voices untouched (v153)\n",
	        flow_before, flow_type_before, flow_after, flow_type_after, flow_count);
	fprintf(stderr,
	        "    freebattle mode: prep ctrl type=%d index=%d mission-id=%d selected=pl%d partners=%d/%d stage=bg%d (v153)\n",
	        (int32_t)RD32(ctrl + 4u), (int32_t)RD32(ctrl + 0x1cu),
	        (int32_t)RD32(0x819b3e90u), (int32_t)RD32(0x81933e9cu),
	        (int32_t)RD32(0x81933ea0u), (int32_t)RD32(0x81933ea4u), stage);
	senran_camera_clear_for_battle(generation, self);   /* v174 */
	WR32(0x8142612cu, FB_SESSION_SCENE_BATTLE);
	c->r[0] = self; c->r[1] = 0; c->r[14] = 0x8117f65cu;
	fn_81228bb2(c); /* parent transition request; returns 3 */
	const int request_result = (int32_t)c->r[0];
	for (int i = 1; i < 16; i++) c->r[i] = saved[i];
	c->r[0] = 3; /* dispatcher deletes Dojo task: menu cannot remain */
	senran_fb_last_counter = counter;
	fprintf(stderr,
	        "    freebattle mode: Dojo update return=3 request-result=%d next-scene=11; wireless menu task deleted, battle scene requested (v153)\n",
	        request_result);
	return 1;
}
/* Dialog tengah battle Free Battle (log v178): flow-skip di atas hanya
 * membuang ADV awal type1.  Battle init fn_811303f6 lalu tetap
 * menginisialisasi ActTalk Homura misi1 karena ctrl type1/index25
 * (group=25/5=5, sub=25%5=0), dan trigger fn_81135a2e event 0/1/2
 * memainkan dialog Asuka-Homura di tengah battle (log v178 cast
 * Ikaruga vs Ryoki tetap memuat act_pl00/pl05_tex + vstr_arcade.awb).
 * Melewati init fn_811356f6 hanya saat sesi aktif meninggalkan talk
 * object state ctor fn_811356a0 (flag this+0x37c bit0=0, this+0x24
 * null): trigger return 0, portrait talk tidak dimuat.  Battle type
 * selain arcade memang ctor-only.  Manual Girl's Heart tanpa sesi
 * tidak disentuh; leaf3/placement/descriptor/AI/exit dan suara
 * panel sound/plXX.awb tidak disentuh.  Return 1 = skip fn asli. */
int recomp_hook_senran_acttalk_init(Cpu *c) { /* fn_811356f6 entry; 1=skip */
	static int logged_generation = -1;
	const int group = (int32_t)c->r[1];
	const int sub = (int32_t)c->r[2];
	if (!fb_session_acttalk_skip(group, sub)) return 0;
	const int generation = fb_session_generation();
	if (logged_generation != generation) {
		logged_generation = generation;
		fprintf(stderr,
		        "    freebattle dialog: ActTalk init group=%d sub=%d this=%#x dilewati generation=%d; flag initialized tetap 0, trigger event 0/1/2 no-op, dialog Asuka-Homura tengah battle tidak masuk, leaf3/descriptor/suara panel tidak disentuh (acttalk-init-skip-session)\n",
		        group, sub, c->r[0], generation);
	}
	return 1;
}
/* v181/v182 title update fn_81181390 di belakang cover:
 * Continue di-retry (choice reset 0/-1/2 ditulis ulang 1)
 * DAN Cross di-pulse sesudah choice=1 sampai dialog load
 * slot pilihan terbukti/scene berubah. Akar stuck v181:
 * choice=1 saja tidak mengonfirmasi Continue (state4
 * menunggu Cross; v181 hanya injeksi Cross state9), jadi
 * title menunggu diam di belakang cover. Hook ini jalan di
 * entry update SEBELUM update asli: choice ditulis 1 dulu,
 * baru mask Cross dipasang, jadi dispatch frame itu melihat
 * choice=1+Cross -- New Game (choice0) tidak pernah
 * terkonfirmasi. Pulse 6 frame tekan/39 lepas
 * (fb_shortcut_title_cross_mask), mask dilepas antar pulse
 * dan saat act berhenti. Input asli di-shield display.c.
 * New Game hanya sesudah Lanjut manual + input asli.
 * Update asli jalan utuh. */
void recomp_hook_senran_title_update(Cpu *c) { /* fn_81181390 entry */
	const uint32_t self = c->r[0];
	/* v183 akar stuck sebenarnya: ctor fn_8117ff8c menulis
	 * vptr 0x813f7970+8=0x813f7978, cek lama 0x813f7970 tidak
	 * pernah lolos (log v180 nol baris title hook) sehingga
	 * Continue tidak pernah jalan. Terima vptr asli + log
	 * sekali bila tidak cocok, jangan gagal diam lagi. */
	if (!self || RD32(self) != 0x813f7978u) {
		static int vt_logged;
		if (self && !vt_logged &&
		    (fb_shortcut_state() == FB_SHORTCUT_ARMED ||
		     fb_shortcut_auto_active())) {
			vt_logged = 1;
			fprintf(stderr,
			        "    freebattle cover auto: title hook vtable=%#x ditolak (harap 0x813f7978) generation=%d\n",
			        RD32(self), fb_shortcut_generation());
		}
		return;
	}
	if (fb_shortcut_state() != FB_SHORTCUT_ARMED &&
	    !fb_shortcut_auto_active())
		return;
	const int state = (int32_t)RD32(self + 0x28u);
	const int choice = (int32_t)RD32(self + 0x4a4u);
	static int last_state = -999, last_choice = -999, last_gen = -1;
	static unsigned pulse_frame, pulses;
	if (fb_shortcut_generation() != last_gen) {
		pulse_frame = 0; pulses = 0;
		last_state = last_choice = -999;
	}
	if (state != last_state || choice != last_choice ||
	    fb_shortcut_generation() != last_gen) {
		last_state = state; last_choice = choice;
		last_gen = fb_shortcut_generation();
		fprintf(stderr,
		        "    freebattle cover auto: title state=%d choice=%d generation=%d auto=%d cover=%d load-verified=%d attempts=%d save-slot=%d (v182 fn_81181390)\n",
		        state, choice, last_gen, fb_shortcut_auto_active(),
		        fb_cover_state(), fb_load_verified(),
		        fb_continue_attempts(), fb_selected_save_slot());
	}
	const int act = fb_shortcut_title_action(state, choice);
	if (act == FB_TITLE_ACT_CONTINUE) {
		WR32(self + 0x4a4u, FB_SHORTCUT_CHOICE_CONTINUE);
		if (fb_continue_attempts() <= 3 ||
		    fb_continue_attempts() % 60 == 0)
			fprintf(stderr,
			        "    freebattle cover auto: Continue retry attempt=%d choice %d -> 1 (New Game tidak disentuh) generation=%d\n",
			        fb_continue_attempts(), choice,
			        fb_shortcut_generation());
	} else if (act == FB_TITLE_ACT_NEW_GAME) {
		fb_shortcut_set_inject(0);
		fb_shortcut_cancel_all();
		fprintf(stderr,
		        "    freebattle cover: New Game dipilih manual sesudah Lanjut+input asli, start tertunda dibatalkan generation=%d\n",
		        fb_shortcut_generation());
		return;
	}
	if (fb_title_action_pulses_cross(act)) {
		/* choice sudah 1 di guest memory pada titik ini
		 * (sudah 1, atau baru ditulis di atas). */
		const uint32_t mask =
			fb_shortcut_title_cross_mask(pulse_frame++);
		if (mask != fb_shortcut_inject_mask()) {
			fb_shortcut_set_inject(mask);
			if (mask && (++pulses <= 3 || pulses % 10 == 0))
				fprintf(stderr,
				        "    freebattle cover auto: pulse Cross #%u title state=%d choice=1 konfirmasi Continue generation=%d save-slot=%d load-verified=%d (6 frame tekan/39 lepas)\n",
				        pulses, state,
				        fb_shortcut_generation(),
				        fb_selected_save_slot(),
				        fb_load_verified());
		}
	} else if (fb_shortcut_inject_mask() == FB_SHORTCUT_BTN_CROSS &&
	           (int32_t)RD32(0x81426128u) == 9) {
		/* act berhenti (load terbukti/state lain): mask
		 * Cross title tidak boleh nyangkut ke scene berikut */
		fb_shortcut_set_inject(0);
		pulse_frame = 0;
	}
}
void recomp_hook_senran_swap(Cpu *c) {   /* 0x81225bee: begin-frame entry */
	senran_fb_scene_watchdog();
	static int off = -1;
	if (off < 0) { const char *e = getenv("RECOMP_SENRAN_NATIVE60_OFF"); off = e && *e && *e != '0'; }
	const uint32_t want = (!off && display_frame_rate_native()) ? 0u : 1u;   /* v90: Native 45 opens the swap too; display.c paces 22.222 ms */
	const uint32_t cur = RD32(0x81b609d8u);
	if (cur != want) {
		WR32(0x81b609d8u, want);
		fprintf(stderr, "    native60: guest swap interval %u -> %u (present target %d fps, effective %d)\n",
		        cur, want, want == 0 ? display_frame_rate() : 30, display_frame_rate());
	}
	/* Senran v84 animation-cadence evidence: Nelliel reports movement does not
	 * feel like true 60. This hook is begin-frame entry, so delta60 sampled
	 * here is the previous frame's engine step (~1.0 = 60 Hz step, ~2.0 = 30 Hz
	 * step). If begin-frame runs ~60/s with delta60 ~1, delta-based animation
	 * advances every frame and the remaining unsmoothness is pacing/GPU;
	 * delta60 ~2 or begin-frame ~30/s would prove a 30 Hz update. Log-only. */
	{ static uint64_t calls, near1, near133, near2, other, last_log_us; static double sum;   /* v90 near133: delta60 ~1.333 = Native 45 step */
	  const float d = rdf(0x81b609f0u);
	  calls++; sum += d;
	  if (d > 1.15f && d < 1.55f) near133++; else if (d > 0.7f && d < 1.15f) near1++; else if (d > 1.6f && d < 2.6f) near2++; else other++;
	  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	  const uint64_t now = (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000;
	  if (!last_log_us) last_log_us = now;
	  else if (now - last_log_us >= 5000000ull) {
		const double sec = (now - last_log_us) / 1e6;
		fprintf(stderr, "    anim-cadence: begin-frame %.1f/s delta60 mean %.2f near1 %.0f%% near133 %.0f%% near2 %.0f%% other %.0f%% swap %u effective %d\n",
		        calls / sec, calls ? sum / (double)calls : 0.0,
		        calls ? 100.0 * (double)near1 / (double)calls : 0.0,
		        calls ? 100.0 * (double)near133 / (double)calls : 0.0,
		        calls ? 100.0 * (double)near2 / (double)calls : 0.0,
		        calls ? 100.0 * (double)other / (double)calls : 0.0,
		        RD32(0x81b609d8u), display_frame_rate());
		calls = near1 = near133 = near2 = other = 0; sum = 0; last_log_us = now;
	  } }
}

/* v129 cheat baru: global player-obj lama (0x8141058c) terbukti 0 terus di
 * log v128 battle, jadi cast didaftarkan dari init cast fn_810b0c04 (r0 =
 * base cast, field HP/SP di base yang sama). cheats.c membaca registry ini.
 *
 * v132 Free Battle level/stat maks + Practice AI (logika + bukti offset di
 * runtime/core/senran_cheats.h): hook init yang sama memaksa argumen level
 * r1 = 49 (indeks maks, level 50) untuk pemain/musuh sesuai setting panel
 * Game > FREE BATTLE, jadi game sendiri mengisi stat dari tabel parameter
 * karakternya. Init HP musuh fn_810b0dce di-hook juga karena ia menimpa
 * HP/level musuh sesudah init umum. Practice menulis descriptor spawn
 * musuh di fn_811011a4 (r1 = descriptor: +0x00 param id, +0x28 level,
 * +0x2c enum AI 0..4) sebelum descriptor itu dipakai fn_81101362.
 * Semua hanya saat Free Battle aktif; setting dibaca per spawn/init,
 * jadi ganti di panel berlaku load misi berikutnya. */
#include "senran_cheats.h"   /* senran_fb_* / senran_practice_* (header-only) */
static int senran_fb_is_active(void) {
	/* v153: Terapkan/freebattle_active is only panel preference.  Hooks
	 * run solely in the Mulai session, never in a manual mission. */
	return fb_session_active();
}
static const char *const senran_practice_names[] = {
	"Diam", "Pasif", "Normal", "Agresif", "Maks"
};
/* Paksa level init cast bila setting meminta; log tiap pemaksaan supaya
 * Upload log membuktikan aktivasi (bukan setting mati). */
static void senran_fb_force_level(Cpu *c, int enemy_init, const char *site) {
	const uint32_t base = c->r[0];
	if (!base || !senran_fb_is_active()) return;
	const uint32_t type = RD32(base + 0x1c), id = RD32(base + 0x1f80);
	const uint32_t param = RD32(base + 0x628);
	/* v146: log v145 cast pertama type=1 level-arg=8 id=0, nol
	 * player descriptor ->49: pemain tidak dibuat lewat descriptor
	 * fn_811011a4 dan field id cast pemain = 0 (bukan id karakter),
	 * jadi guard cast_id==player tidak pernah kena. Type 1 = cast
	 * pemain (60 cast type 2 = musuh/zako di log yang sama), jadi
	 * type 1 dipaksa langsung saat Free Battle + level-max pemain. */
	if (type == 1 && !enemy_init) {
		/* v147: param cast+0x628 TIDAK lagi dipaksa. Log v146
		 * (importer146 vc148 upload 15:12): param 5->1 tercatat,
		 * tapi file pl05 Homura sudah termuat sebelum cast-init
		 * (model tetap Homura) dan pemain langsung mati saat
		 * spawn. Param hanya indeks tabel stat di fn_810b0c04,
		 * bukan model/moveset. Pemain+stage diganti di hook
		 * SetData misi di bawah, sebelum file karakter/stage
		 * dimuat; di sini hanya level maks. */
		const int orig1 = (int32_t)c->r[1];
		if (senran_fb_level_mode(fb_session_level_max()) >= SENRAN_FB_LEVEL_PLAYER &&
		    orig1 != SENRAN_LEVEL_MAX_INDEX) {
			c->r[1] = SENRAN_LEVEL_MAX_INDEX;
			fprintf(stderr, "    freebattle level: player cast type=1 id=%u param=%u level %d -> %d (v153 session-only cast-init type1, stat tabel parameter indeks 49 = level 50)\n",
			        id, param, orig1, SENRAN_LEVEL_MAX_INDEX);
		}
		return;
	}
	if (type != 1 || (id > 24 && id != 27)) return;   /* v171 Sayuri pl27 */
	const int is_enemy = enemy_init || param >= 0x23;
	const int orig = (int32_t)c->r[1];
	const int want = senran_fb_init_level(
		1, fb_session_level_max(), fb_session_practice(), fb_session_ai(),
		is_enemy, (int)id, (int)param,
		fb_session_player(), fb_session_enemy(), orig);
	if (want < 0) return;
	if (want == orig) {
		fprintf(stderr, "    freebattle level: %s cast id=%u param=%u level already %d (maks, %s)\n",
		        is_enemy ? "enemy" : "player", id, param, orig, site);
		return;
	}
	c->r[1] = (uint32_t)want;
	fprintf(stderr, "    freebattle level: %s cast id=%u param=%u level %d -> %d "
	        "(%s; stat dari tabel parameter game, indeks maks 49 = level 50)\n",
	        is_enemy ? "enemy" : "player", id, param, orig, want, site);
}
static uint32_t senran_practice_player_cast, senran_practice_enemy_cast;
static int senran_practice_enemy_cast_gen = -1;   /* v174 anti cast basi */
/* v171 audit run2: registry cast basi antar-run. Tiap entri
 * ditag generation sesi saat cast-init (0 = manual/tanpa sesi);
 * get hanya mengembalikan entri generation berjalan, dan
 * registry dibersihkan saat sesi berakhir. HP/SP tidak lagi
 * menulis guest memory cast run sebelumnya saat loading gen2. */
static uint32_t senran_cast_registry[64];
static int senran_cast_registry_gen[64];
static int senran_cast_registry_n;
static void senran_cast_registry_clear(const char *reason) {
	if (senran_cast_registry_n)
		fprintf(stderr, "    cheat-cast: registry cleared n=%d reason=%s (v171 anti cast basi antar-run)\n",
		        senran_cast_registry_n, reason ? reason : "unknown");
	senran_cast_registry_n = 0;
}
void recomp_hook_senran_cast_init(Cpu *c) {   /* fn_810b0c04 entry */
	/* v144: hook ini + enemy/spawn tidak pernah disisipkan ke recomp
	 * lama (hanya senran_swap di game_part10), jadi full max/registry
	 * tidak pernah jalan walau pack.toml/hooks.c ada sejak v129/v132.
	 * Counter = bukti aktivasi di log HP. */
	static unsigned calls;
	/* v154: in a Mulai session log every early cast with type/param
	 * so the phone log proves whether the panel enemy cast was
	 * created at all (v153: exactly one type1 player cast, no enemy
	 * cast/descriptor in 3 runs). */
	if (++calls <= 3 || calls % 100 == 0 ||
	    (fb_session_active() && calls <= 16))
		fprintf(stderr, "    freebattle hook: cast-init call #%u base=%#x level-arg=%d type=%u id=%u param=%u fb-session=%d generation=%d (v154)\n",
		        calls, c->r[0], (int32_t)c->r[1],
		        c->r[0] ? RD32(c->r[0] + 0x1c) : 0,
		        c->r[0] ? RD32(c->r[0] + 0x1f80) : 0,
		        c->r[0] ? RD32(c->r[0] + 0x628) : 0,
		        fb_session_active(), fb_session_generation());
	senran_fb_force_level(c, 0, "fn_810b0c04");
	{ /* v156 Practice: first distinct type1 cast in a Mulai session is the
	   * player, the second is the panel enemy (enemy==player included). */
	  static int gen_seen = -1;
	  if (fb_session_active() && c->r[0] && RD32(c->r[0] + 0x1c) == 1) {
		if (gen_seen != fb_session_generation()) {
			gen_seen = fb_session_generation();
			senran_practice_player_cast = senran_practice_enemy_cast = 0;
			senran_practice_enemy_cast_gen = -1;
		}
		if (!senran_practice_player_cast) senran_practice_player_cast = c->r[0];
		else if (c->r[0] != senran_practice_player_cast && !senran_practice_enemy_cast) {
			senran_practice_enemy_cast = c->r[0];
			senran_practice_enemy_cast_gen = gen_seen;
			fprintf(stderr, "    practice ai: enemy cast identified %#x param=%u generation=%d (v156 brain gate armed)\n",
			        c->r[0], RD32(c->r[0] + 0x628), gen_seen);
		}
	  } }
	const uint32_t base = c->r[0];
	if (!base) return;
	const int gen = fb_session_active() ? fb_session_generation() : 0;
	/* v172: entri generation lain (gen0 manual lama / sesi
	 * sebelumnya) dibuang saat register, supaya registry tidak
	 * menumpuk cast basi sampai penuh 64 lalu menolak cast baru. */
	{ int w = 0;
	  for (int i = 0; i < senran_cast_registry_n; i++)
		if (senran_cast_registry_gen[i] == gen) {
			senran_cast_registry[w] = senran_cast_registry[i];
			senran_cast_registry_gen[w++] = gen;
		}
	  if (w != senran_cast_registry_n)
		fprintf(stderr, "    cheat-cast: registry purge basi n=%d->%d generation=%d (v172)\n",
		        senran_cast_registry_n, w, gen);
	  senran_cast_registry_n = w; }
	for (int i = 0; i < senran_cast_registry_n; i++)
		if (senran_cast_registry[i] == base &&
		    senran_cast_registry_gen[i] == gen) return;
	if (senran_cast_registry_n < 64) {
		senran_cast_registry[senran_cast_registry_n] = base;
		senran_cast_registry_gen[senran_cast_registry_n++] = gen;
		fprintf(stderr, "    cheat-cast: registered %#x type=%u id=%u generation=%d n=%d\n",
		        base, RD32(base + 0x1c), RD32(base + 0x1f80), gen,
		        senran_cast_registry_n);
	}
}
void recomp_hook_senran_cast_init_enemy(Cpu *c) {   /* fn_810b0dce entry: init HP musuh */
	senran_fb_force_level(c, 1, "fn_810b0dce enemy-hp");
}
/* Practice: descriptor spawn musuh (fn_811011a4, r1 = descriptor).
 * Hanya param id musuh (>= 0x23: boss aiNN + zako); pemain (< 0x23)
 * tidak disentuh. Counter di log = bukti berapa spawn yang diubah. */
/* Return 1 = lewati fn_811011a4 seluruhnya (spawn dibatalkan);
 * game_part5 entry memeriksa nilai ini (v146). */
int recomp_hook_senran_enemy_spawn(Cpu *c) {
	static unsigned calls, suppressed;
	const uint32_t desc = c->r[1];
	if (++calls <= 5 || calls % 100 == 0 ||
	    (fb_session_active() && calls <= 24))
		fprintf(stderr, "    freebattle hook: spawn-descriptor call #%u desc=%#x param=%d level=%d fb-session=%d generation=%d (v154 session-only)\n",
		        calls, desc, desc ? (int32_t)RD32(desc) : -999,
		        desc ? (int32_t)RD32(desc + 0x28) : -999,
		        fb_session_active(), fb_session_generation());
	if (!desc || !fb_session_active()) return 0; /* manual mission untouched */
	const int param = (int32_t)RD32(desc);
	const int level_mode = senran_fb_level_mode(fb_session_level_max());
	const int claim = fb_session_descriptor_claim(param);
	if (claim == FB_DESCRIPTOR_SUPPRESS_ZAKO ||
	    claim == FB_DESCRIPTOR_SUPPRESS_EXTRA) {
		if (++suppressed <= 3 || suppressed % 50 == 0)
			fprintf(stderr, "    freebattle mobs: suppressed %s descriptor #%u param=%d generation=%d (v153 session-only true 1vs1)\n",
			        claim == FB_DESCRIPTOR_SUPPRESS_ZAKO ? "zako" : "extra-character",
			        suppressed, param, fb_session_generation());
		return 1;
	}
	if (claim == FB_DESCRIPTOR_PLAYER) {
		/* v153 player model comes from selected save+0xc before prep.
		 * Never rewrite param5 here: in a manual mission that could be
		 * the real Homura enemy, and v152 proved no player descriptor
		 * was called on this path.  Level only, session only. */
		if (level_mode >= SENRAN_FB_LEVEL_PLAYER) {
			const int orig_level = (int32_t)RD32(desc + 0x28);
			if (orig_level != SENRAN_LEVEL_MAX_INDEX) {
				WR32(desc + 0x28, SENRAN_LEVEL_MAX_INDEX);
				fprintf(stderr, "    freebattle level: player descriptor param=%d level %d -> %d generation=%d (v153 session-only)\n",
				        param, orig_level, SENRAN_LEVEL_MAX_INDEX,
				        fb_session_generation());
			}
		}
		return 0;
	}
	/* First non-player character descriptor is the one enemy.  Rewrite
	 * original Asuka (or any first boss) to panel enemy; later character
	 * descriptors were suppressed above.  Enemy==player claims here. */
	const int want_enemy = fb_session_enemy();
	if (param != want_enemy) {
		WR32(desc, (uint32_t)want_enemy);
		fprintf(stderr, "    freebattle enemy-spawn: descriptor param %d -> %d generation=%d (panel enemy, v153 session-only)\n",
		        param, want_enemy, fb_session_generation());
	}
	const int orig_level = (int32_t)RD32(desc + 0x28);
	if (fb_session_practice()) {
		/* v173 Nelliel: AI hanya perilaku brain; Practice tidak
		 * mengubah level. Level hanya Level/stat maks Keduanya
		 * (indeks 49/display 50) atau asli. Descriptor +0x2c tidak
		 * dibaca boss karakter, jadi tidak ditulis lagi. */
		const int ai = senran_practice_ai(fb_session_ai());
		const int level = level_mode == SENRAN_FB_LEVEL_BOTH
		    ? SENRAN_LEVEL_MAX_INDEX : orig_level;
		if (level != orig_level) WR32(desc + 0x28, (uint32_t)level);
		fprintf(stderr, "    practice ai: boss descriptor param=%d ai=%s(%d) level %d -> %d generation=%d (v173 AI perilaku saja, level tidak diskala Practice)\n",
		        want_enemy, senran_practice_names[ai], ai, orig_level, level,
		        fb_session_generation());
	} else if (level_mode == SENRAN_FB_LEVEL_BOTH &&
	           orig_level != SENRAN_LEVEL_MAX_INDEX) {
		WR32(desc + 0x28, SENRAN_LEVEL_MAX_INDEX);
		fprintf(stderr, "    freebattle level: enemy boss descriptor param=%d level %d -> %d generation=%d (v153 session-only)\n",
		        want_enemy, orig_level, SENRAN_LEVEL_MAX_INDEX,
		        fb_session_generation());
	}
	return 0;
}
/* v177 identitas brain musuh + difficulty row asli dari
 * SetAIData fn_810e2604(brain, aidata, row): log v176 gen1
 * Normal (prev) dan Pasif (current) hanya "brain gate armed",
 * nol wait/engage/near-miss -- gate lama tidak pernah engage
 * dan relevansi near-miss menuntut identitas yang sama
 * melesetnya, jadi diam total. Di sini identitas dicatat dari
 * cast brain sendiri (type1, cast+0x628==musuh panel, bukan
 * cast pemain); row difficulty misi asli (brain+0x15c, stride
 * aidata 132) di-log apa adanya dan tidak diubah (arah/batas
 * baris belum terbukti, nilai difficulty tidak dikarang).
 * Reset tiap generation berubah: tidak ada sisa identitas/
 * scaling Maks/Agresif antar-Mulai. */
static uint32_t senran_brain_id_brain, senran_brain_id_cast;
static int senran_brain_id_generation = -1, senran_brain_id_row = -1;
static unsigned senran_brain_id_calls;
static uint32_t senran_brain_scaled_brain;
static int senran_brain_scaled_generation = -1;
void recomp_hook_senran_setaidata(Cpu *c) {   /* fn_810e2604 entry */
	if (!fb_session_active() || !fb_session_practice()) return;
	const uint32_t brain = c->r[0], aidata = c->r[1];
	const int row = (int32_t)c->r[2];
	const uint32_t cast = brain ? RD32(brain + 0x10) : 0;
	const int cast_type = cast ? (int)RD32(cast + 0x1c) : -1;
	const int cast_param = cast ? (int)RD32(cast + 0x628) : -999;
	const int gen = fb_session_generation();
	if (senran_brain_id_generation != gen) {
		senran_brain_id_brain = senran_brain_id_cast = 0;
		senran_brain_id_generation = gen;
		senran_brain_id_row = -1;
		senran_brain_id_calls = 0;
	}
	senran_brain_id_calls++;
	const int ai = senran_practice_ai(fb_session_ai());
	if (senran_practice_brain_identity(1, cast_type, cast_param,
	                                   fb_session_enemy(),
	                                   cast == senran_practice_player_cast)) {
		senran_brain_id_brain = brain;
		senran_brain_id_cast = cast;
		senran_brain_id_row = row;
		senran_brain_scaled_brain = 0; senran_brain_scaled_generation = -1; /* v188 rescale sesudah reset SetAIData */
		fprintf(stderr,
		        "    practice ai: setaidata musuh panel brain=%#x brain-vt=%#x cast=%#x cast-param=%d enemy=pl%d aidata=%#x difficulty-row-asli=%d session-ai=%s(%d) generation=%d call#%u (v178 identitas brain dicatat, row difficulty misi tidak diubah)\n",
		        brain, brain ? RD32(brain) : 0, cast, cast_param, fb_session_enemy(), aidata,
		        row, senran_practice_names[ai], ai, gen,
		        senran_brain_id_calls);
	} else if (senran_brain_id_calls <= 8) {
		fprintf(stderr,
		        "    practice ai: setaidata bukan-musuh-panel brain=%#x cast=%#x type=%d cast-param=%d enemy=pl%d aidata=%#x difficulty-row=%d session-ai=%s(%d) generation=%d call#%u (v177)\n",
		        brain, cast, cast_type, cast_param, fb_session_enemy(),
		        aidata, row, senran_practice_names[ai], ai, gen,
		        senran_brain_id_calls);
	}
}
/* v157 Practice brain gate: fn_810e6726 enemy brain update.
 * Descriptor +0x2c was dead for character boss (see senran_cheats.h).
 * Only in a Mulai session with Practice on, only the panel enemy boss:
 * brain+0x130 param == session enemy, cast type1, cast+0xb84 aidata
 * non-null (human player is 0 and never enters this function), zako
 * filtered by param/type. Diam skips the update and once writes
 * cast+0x60a=1 (spawn move flag). Pasif/Agresif/Maks scale brain
 * wait-timer +0x16c and engage distance +0xf8 ONCE per brain+generation
 * (SetAIData resets parameters each spawn; per-frame would compound).
 * Counter log proves activation. */
int recomp_hook_senran_practice_brain(Cpu *c) {
	static unsigned skipped, normal_calls;
	static int skipped_generation = -1, normal_generation = -1;
	/* v174 near-miss: log v173 gen1 Sayuri Pasif tidak punya log
	 * brain sama sekali. Syarat gate tidak diubah; penolakan
	 * untuk brain musuh teridentifikasi / param musuh panel
	 * di-log sekali per generation+alasan dengan semua field
	 * syarat, supaya log HP berikutnya menyebut akar persis
	 * (param beda / cast-param beda / aidata null / type beda),
	 * atau ketiadaan log ini membuktikan fn_810e6726 tidak
	 * pernah dipanggil untuk musuh itu. Zako tidak di-log. */
	static int near_generation = -1;
	static unsigned near_reasons;
	if (!fb_session_active() || !fb_session_practice()) return 0;
	const uint32_t brain = c->r[0];
	const uint32_t cast = brain ? RD32(brain + 0x10) : 0;
	const int cast_type = cast ? (int)RD32(cast + 0x1c) : -1;
	const int param = brain ? (int)RD32(brain + 0x130) : -999;
	const int cast_param = cast ? (int)RD32(cast + 0x628) : -999;
	const uint32_t cast_aidata = cast ? RD32(cast + 0xb84) : 0;
	const uint32_t brain_aidata = brain ? RD32(brain + 0x158) : 0;
	/* v177: identitas SetAIData (brain+cast+generation) adalah
	 * bukti musuh panel; gate tebakan param/aidata lama hanya
	 * fallback + near-miss log. */
	const int identity = senran_practice_brain_identity_match(
		brain, cast, fb_session_generation(),
		senran_brain_id_brain, senran_brain_id_cast,
		senran_brain_id_generation);
	const int gate = identity ? SENRAN_BRAIN_GATE_OK
		: senran_practice_brain_gate(
			1, brain != 0, cast != 0, cast_type, param,
			fb_session_enemy(), cast_param, cast_aidata != 0,
			brain_aidata != 0);
	if (gate != SENRAN_BRAIN_GATE_OK) {
		if (near_generation != fb_session_generation()) {
			near_generation = fb_session_generation();
			near_reasons = 0;
		}
		const int relevant = cast &&
			((cast == senran_practice_enemy_cast &&
			  senran_practice_enemy_cast_gen ==
			  fb_session_generation()) ||
			 param == fb_session_enemy() ||
			 cast_param == fb_session_enemy());
		if (relevant && !(near_reasons & (1u << gate))) {
			near_reasons |= 1u << gate;
			fprintf(stderr,
			        "    practice ai: brain near-miss alasan=%s brain=%#x cast=%#x enemy-cast=%#x type=%d param=%d enemy=pl%d cast-param=%d cast-aidata=%#x brain-aidata=%#x ai=%s generation=%d (v174 syarat tidak diubah, sekali per generation+alasan)\n",
			        senran_practice_brain_gate_name(gate), brain,
			        cast, senran_practice_enemy_cast, cast_type,
			        param, fb_session_enemy(), cast_param,
			        cast_aidata, brain_aidata,
			        senran_practice_names[senran_practice_ai(fb_session_ai())],
			        near_generation);
		}
		return 0;
	}
	const int ai = senran_practice_ai(fb_session_ai());
	if (ai == SENRAN_PRACTICE_DIAM) {
		if (skipped_generation != fb_session_generation()) {
			skipped_generation = fb_session_generation();
			skipped = 0;
		}
		if (senran_brain_scaled_brain != brain || senran_brain_scaled_generation != fb_session_generation()) {
			senran_brain_scaled_brain = brain; senran_brain_scaled_generation = fb_session_generation();
			WR8(cast + 0x60a, 1);
			fprintf(stderr, "    practice ai: brain Diam armed cast=%#x param=%d generation=%d ra=%#x cast+0x60a=1 (v178 update fn810e6726/think fn810dbf64)\n",
			        cast, param, senran_brain_scaled_generation, c->r[14]);
		}
		skipped++;
		if (skipped == 1 || skipped % 600 == 0)
			fprintf(stderr, "    practice ai: brain Diam skip #%u cast=%#x param=%d generation=%d ra=%#x (v178 update/think, musuh tidak bergerak/menyerang)\n",
			        skipped, cast, param, fb_session_generation(), c->r[14]);
		return 1;
	}
	if (senran_brain_scaled_brain != brain || senran_brain_scaled_generation != fb_session_generation()) {
		senran_brain_scaled_brain = brain; senran_brain_scaled_generation = fb_session_generation();
		float *wait_f = (float *)G(brain + 0x16c);
		float *engage_f = (float *)G(brain + 0xf8);
		const float wait0 = *wait_f, engage0 = *engage_f;
		*wait_f = senran_practice_brain_wait_target(ai);
		*engage_f = senran_practice_brain_engage_target(ai);
		fprintf(stderr, "    practice ai: brain %s wait %.3f->%.3f (x%.2f) engage %.2f->%.2f (x%.2f) cast=%#x param=%d generation=%d difficulty-row-asli=%d identitas=%d ra=%#x (v188 target absolut sesudah SetAIData, rescale tiap SetAIData, level49 tetap)\n",
		        senran_practice_names[ai], wait0, *wait_f, wait0 ? *wait_f / wait0 : 0,
		        engage0, *engage_f, engage0 ? *engage_f / engage0 : 0, cast, param, senran_brain_scaled_generation,
		        senran_brain_id_row, identity, c->r[14]);
	}
	return 0;
}
/* v153 unit25 RAM patch is session-only.  SetData type1=arcade
 * (ctrl+0x104, count175), type4=network (ctrl+0x108, count2).  The
 * internal Mulai SetData(1,25) patches stage/player from the session
 * snapshot.  Any external/manual SetData ends the session first,
 * except a same-mission retry while battle scene11 is current. */
void recomp_hook_senran_mission_setdata(Cpu *c) {   /* fn_8107fb14 entry */
	static int calls;
	calls++;
	const int battle_type = (int32_t)c->r[0];
	const int index = (int32_t)c->r[1];
	const int current = (int32_t)RD32(0x81426128u);
	if (fb_session_active() && !senran_fb_internal_setdata &&
	    current == FB_SESSION_SCENE_BATTLE && fb_session_seen_battle() &&
	    !(battle_type == 1 && index == 25)) {
		/* v171 pause-abort: SetData eksternal saat battle sesi
		 * masih current TIDAK membunuh sesi lebih dulu (kalau
		 * mati, redirect exit kalah dan result/EXP lolos).
		 * Sesi dipertahankan sampai watchdog scene melihat
		 * transisi keluar battle lalu redirect ke menu
		 * Nirkabel asli + end/restore. */
		fprintf(stderr, "    freebattle session: external SetData type=%d index=%d saat battle generation=%d ditahan untuk exit-redirect pause-abort (v171)\n",
		        battle_type, index, fb_session_generation());
		fb_session_abort_held_arm();   /* v172 leak guard */
		fb_session_descriptor_reset("pause-abort SetData eksternal (v172)");
	} else if (fb_session_active() && !senran_fb_internal_setdata &&
	    current == FB_SESSION_SCENE_BATTLE && battle_type == 1 && index == 25) {
		/* v172 retry misi sama di dalam battle: sesi tetap,
		 * claim descriptor musuh harus dibuka lagi supaya
		 * musuh spawn ulang tidak disuppress sebagai extra.
		 * descriptor_reset sebelumnya tidak pernah dipanggil. */
		fb_session_abort_held_clear();
		fb_session_descriptor_reset("retry SetData(1,25) di battle (v172)");
	} else if (fb_session_active() && !senran_fb_internal_setdata &&
	    !(current == FB_SESSION_SCENE_BATTLE && battle_type == 1 && index == 25)) {
		char reason[96];
		snprintf(reason, sizeof reason,
		         "external/manual SetData type=%d index=%d current=%d",
		         battle_type, index, current);
		senran_fb_end_session(reason);
	}
	uint32_t base = 0;
	const uint32_t unit = senran_fb_unit25(&base);
	if (!unit) {
		if (calls <= 8) {
			const uint32_t raw = RD32(0x819b9b7cu + 0x104u);
			fprintf(stderr, "    freebattle mission: SetData call #%d battleType=%d index=%d raw=0x%x count_raw=%u count_raw-4=%u guard FAIL (v153)\n",
			        calls, battle_type, index, raw,
			        raw ? RD32(raw) : 0, raw > 4 ? RD32(raw - 4u) : 0);
		}
		return;
	}
	if (calls <= 8)
		fprintf(stderr, "    freebattle mission: SetData call #%d battleType=%d index=%d base=0x%x unit25 ok session=%d generation=%d (v153)\n",
		        calls, battle_type, index, base, fb_session_active(),
		        fb_session_generation());
	const int old_stage = (int16_t)RD16(unit + 16);
	const int old_player = (int16_t)RD16(unit + 32);
	if (!fb_session_active()) {
		if (senran_fb_unit_patched && (old_stage != 10 || old_player != 5)) {
			WR16(unit + 16, 10); WR16(unit + 32, 5);
			senran_fb_unit_patched = 0;
			fprintf(stderr, "    freebattle mission: unit25 restored stage bg%d->bg10 player pl%d->pl5 (manual mission, v153 session-only)\n",
			        old_stage, old_player);
		}
		return;
	}
	const int want_player = fb_session_player();
	const int want_stage = fb_session_stage();
	if (old_stage != want_stage || old_player != want_player) {
		WR16(unit + 16, (uint16_t)want_stage);
		WR16(unit + 32, (uint16_t)want_player);
		fprintf(stderr, "    freebattle mission: SetData battleType=%d index=%d unit25 stage bg%d->bg%d player pl%d->pl%d generation=%d (v153 session snapshot)\n",
		        battle_type, index, old_stage, want_stage,
		        old_player, want_player, fb_session_generation());
	} else {
		fprintf(stderr, "    freebattle mission: SetData battleType=%d index=%d unit25 already stage bg%d player pl%d generation=%d (v153)\n",
		        battle_type, index, old_stage, old_player, fb_session_generation());
	}
	senran_fb_unit_patched = 1;
}

/* v171 part-create guard (fn_810f1622): fungsi ini memanggil
 * virtual [part+0xc4] vtable+8/+0x80, [part+0xc0] vtable+8 dan
 * [part+0xc8] vtable+0x10 TANPA cek null. Log v170 gen2 crash
 * call-to-0 lr 0x810f19a1 r0=0 r2=1: [part+0xc4]==0. Guard ini
 * hanya melewati part yang objek/vtable-nya terbukti rusak
 * (log terhitung), part sehat tidak disentuh. Ini jaring
 * pengaman; akar aset patch ditahan asset-base di repatch.h.
 *
 * v172 (log v171 gen2 Ikaruga vs Sayuri bg23): guard v171
 * melewati 8 part-create dari 3 owner segar yang parts
 * array-nya masih 0 (count 2/4/6, desc di stack), lalu caller
 * memakai part yang belum dibangun lewat fn_810f4e74
 * (owner,index,arg): obj=[[owner+0x28]+index*0x188+0xb8]=0,
 * vtable=[obj]=0, entry=[vtable+0xa8]=0, blx 0 lr 0x810f4e8f
 * r6=owner 0x2c893a58.  Akarnya owner belum terinisialisasi
 * parts/subobj-nya di run kedua (Sayuri pemain gen1 aman;
 * bukan bukti descriptor musuh pl27 tidak bisa diinisialisasi,
 * jadi Sayuri musuh TIDAK diblokir).  Menjaga konstruktor saja
 * memindahkan crash ke accessor pertama, jadi keluarga
 * accessor part (4c8e/4cfc/4d20/4d46/4d6c/4d92/4e60/4e74/4e90,
 * semua deref subobj part + virtual tanpa cek, kecuali 4e90
 * yang cbz obj tapi entry tidak dicek) dan size-calc
 * fn_810f11e2(desc) (deref [desc]+0xbc/+0xc0 tanpa cek, call
 * [[desc+4]] vtable+0x18) ikut divalidasi.  Heap ceiling
 * dilonggarkan ke heap guest asli 0x10000000..0x80000000.
 * Return skip mengikuti jalur null game sendiri bila ada
 * (4e90=-1, vec getter=q0 nol seperti index ee<0), selain itu
 * 0.  Log menyebut alasan + ra + isi desc supaya run berikut
 * membuktikan owner mana yang kosong. */
#include "part_guard.h"
static uint32_t senran_part_vt_entry(uint32_t obj, uint32_t off,
                                     uint32_t *vt_out) {
	uint32_t vt = 0, entry = 0;
	if (part_guard_ptr_ok(obj)) vt = RD32(obj);
	if (part_guard_vt_ok(vt)) entry = RD32(vt + off);
	if (vt_out) *vt_out = vt;
	return entry;
}
/* v178 relokasi buffer parts menimpa owner (log v177 gen2
 * Ikaruga vs Ryoki Maks: tiga owner, buffer sama 0x15c68ea0,
 * size1=752 size2=16, pool2 fn_810575e6 memberi 8 kandidat
 * menimpa owner berturut-turut untuk tiap owner lalu crash
 * lr81106887 -- pool2 sendiri rusak/penuh wilayah itu, jadi
 * pengganti dari pool yang sama tidak akan pernah bebas).
 * Pengganti kini dari guest debug malloc fn_812278d2 (jalur
 * arena CAT v166 saat pool penuh), divalidasi bebas overlap
 * owner + align16. Blok asli dibiarkan teralokasi. Pengganti
 * dicatat registry: bila game membebaskannya lewat pool free
 * fn_8105766c, hook di bawah membebaskannya lewat
 * guest free fn_81227a16 dan melewati pool free (mismatch
 * allocator tidak masuk free-list pool2). Bila guest malloc
 * gagal/menimpa, konstruktor asli TIDAK dijalankan di atas
 * owner hidup: r2/r6/[owner+0x178]=0 dan hook part-create/
 * accessor guard yang sudah ada menangani parts kosong
 * (log GAGAL menyebutnya), bukan memset menimpa owner. */
void fn_810f11e2(Cpu *c);
void fn_812278d2(Cpu *c);   /* guest debug malloc align,size,file,tag,line */
void fn_81227a16(Cpu *c);   /* guest debug free */
static uint32_t senran_part_repl[8192];   /* v179 registry guest-malloc pool+part */
static int senran_part_repl_n;
static unsigned senran_pool_redirected_total; /* v186 log total, bukan hanya 8 pertama */
static pthread_mutex_t senran_part_repl_mu = PTHREAD_MUTEX_INITIALIZER; /* v186 serialisasi registry+guest alloc/free redirect */
static uint32_t senran_part_guest_alloc_align(Cpu *c, uint32_t align,
                                              uint32_t size) {
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	uint64_t vsaved[32]; memcpy(vsaved, c->vfp.d, sizeof vsaved);
	c->r[13] -= 16u; WR32(c->r[13], 0xb44u);       /* line arg [sp] */
	c->r[0] = align ? align : 16; c->r[1] = size;
	c->r[2] = 0x81376880u;                          /* file string game */
	c->r[3] = 0x813768c8u;                          /* tag string game */
	c->r[14] = 0x81106803u;
	fn_812278d2(c);
	const uint32_t ptr = c->r[0];
	memcpy(c->r, saved, sizeof saved);
	memcpy(c->vfp.d, vsaved, sizeof vsaved);
	return ptr;
}
static uint32_t senran_part_guest_alloc(Cpu *c, uint32_t size) {
	return senran_part_guest_alloc_align(c, 16, size);
}
static void senran_part_guest_free(Cpu *c, uint32_t ptr) {
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	c->r[0] = ptr; c->r[14] = 0x81106803u;
	fn_81227a16(c);
	memcpy(c->r, saved, sizeof saved);
}
/* v187 koreksi semantik pool (decode wrapper game_part1 + lender
 * game_part10, log v186 gen2 stuck sebelum boss spawn):
 *   fn_810575a8(type,size)       alloc align16 terkunci -> lender
 *                                fn_812241ac (109 call-site)
 *   fn_810575e6(type,align,size) alloc terkunci -> fn_812241ac
 *   fn_8105762c(type,size)       alloc align16 -> fn_812243d2
 *   fn_8105764c(type,align,size) alloc -> fn_812243d2
 *   fn_8105766c(type,ptr)        free asli -> fn_812245c4
 * v178-v186 salah mengira 5762c/5764c free dan tidak meng-hook
 * 575a8: hanya 1 dari 4 jalur alloc dialihkan, jalur lain terus
 * mengisi tabel node 4096 (redirect pertama gen2 langsung
 * used=4063, bukan 4032) sampai node-full mengorupsi list/blok
 * dan boss descriptor tidak pernah terbit. Kini keempat jalur
 * alloc lewat helper yang sama; free hanya 5766c. */
static int senran_part_pool_free(Cpu *c, uint32_t ptr) {
	pthread_mutex_lock(&senran_part_repl_mu);
	for (int i = 0; i < senran_part_repl_n; i++) {
		if (senran_part_repl[i] != ptr) continue;
		senran_part_repl[i] = senran_part_repl[--senran_part_repl_n];
		fprintf(stderr,
		        "    part-relocate: pengganti %#x dibebaskan guest-free, pool-free dilewati ra=%#x (v178 mismatch allocator dicegat)\n",
		        ptr, c->r[14]);
		senran_part_guest_free(c, ptr);
		c->r[0] = 0; /* v186 hasil free setara asli */
		pthread_mutex_unlock(&senran_part_repl_mu);
		return 1;
	}
	pthread_mutex_unlock(&senran_part_repl_mu);
	return 0;
}
int recomp_hook_senran_pool_free3(Cpu *c) {   /* fn_8105766c entry, free asli */
	return senran_part_pool_free(c, c->r[1]);
}
/* v179+v187: cegat SEMUA alloc pool sebelum tabel node lender
 * 4096 penuh (akar crash/stuck gen2, detail part_guard.h).
 * Di bawah ambang alloc asli tidak disentuh; sesudah ambang
 * guest debug malloc dinolkan + registry, free 5766c dicegat
 * di atas. via = wrapper asal untuk log penentu. */
static int senran_pool_alloc_redirect(Cpu *c, const char *via,
                                      uint32_t type, uint32_t align,
                                      uint32_t size) {
	if (!size || !part_guard_pool_type_ok(type)) return 0;
	const uint32_t desc = part_guard_pool_desc(type);
	pthread_mutex_lock(&senran_part_repl_mu);
	int used = 0;
	for (int i = 0; i < PART_GUARD_POOL_NODES; i++)
		if (RD32(desc + 0x14u + (uint32_t)i * 0x10u)) used++;
	if (!part_guard_pool_should_redirect(used)) {
		pthread_mutex_unlock(&senran_part_repl_mu);
		return 0;
	}
	const uint32_t ptr = senran_part_guest_alloc_align(c, align, size);
	if (!ptr) {
		fprintf(stderr,
		        "    pool-node: GAGAL guest-malloc via=%s type=%u align=%u size=%u used=%d/%d ra=%#x gen=%d (v187 tabel node lender hampir penuh)\n",
		        via, type, align, size, used, PART_GUARD_POOL_NODES,
		        c->r[14], fb_session_active() ? fb_session_generation() : 0);
		c->r[0] = 0;
		pthread_mutex_unlock(&senran_part_repl_mu);
		return 1;
	}
	memset(G(ptr), 0, size);   /* v185 blok redirect dinolkan */
	if (senran_part_repl_n < 8192)
		senran_part_repl[senran_part_repl_n++] = ptr;
	if (++senran_pool_redirected_total <= 8 || senran_pool_redirected_total % 64 == 0)
		fprintf(stderr,
		        "    pool-node: alloc #%u via=%s type=%u align=%u size=%u used=%d/%d -> guest-malloc %#x ra=%#x gen=%d player=%d enemy=%d (v187 empat jalur alloc dialihkan, used harus plateau <4096)\n",
		        senran_pool_redirected_total, via, type, align, size, used,
		        PART_GUARD_POOL_NODES, ptr, c->r[14],
		        fb_session_active() ? fb_session_generation() : 0,
		        fb_session_player(), fb_session_enemy());
	c->r[0] = ptr;
	pthread_mutex_unlock(&senran_part_repl_mu);
	return 1;
}
int recomp_hook_senran_pool_alloc_a8(Cpu *c) {   /* fn_810575a8 entry */
	return senran_pool_alloc_redirect(c, "575a8", c->r[0], 16, c->r[1]);
}
int recomp_hook_senran_pool_alloc(Cpu *c) {   /* fn_810575e6 entry */
	return senran_pool_alloc_redirect(c, "575e6", c->r[0], c->r[1], c->r[2]);
}
int recomp_hook_senran_pool_alloc_62c(Cpu *c) {   /* fn_8105762c entry, alloc bukan free */
	return senran_pool_alloc_redirect(c, "5762c", c->r[0], 16, c->r[1]);
}
int recomp_hook_senran_pool_alloc_64c(Cpu *c) {   /* fn_8105764c entry, alloc bukan free */
	return senran_pool_alloc_redirect(c, "5764c", c->r[0], c->r[1], c->r[2]);
}
void recomp_hook_senran_part_install(Cpu *c) {   /* fn_810f1328 entry */
	const uint32_t owner = c->r[0], desc = c->r[1];
	const uint32_t buffer = c->r[2], size1 = c->r[3];
	if (!part_guard_relocate_parts(c->r[14], owner, buffer, size1))
		return;
	uint32_t saved[16];
	for (int i = 0; i < 16; i++) saved[i] = c->r[i];
	c->r[0] = desc + 0x20u; c->r[14] = 0x81106803u;
	fn_810f11e2(c);
	const uint32_t size2 = c->r[0];
	const uint32_t total = size1 + size2;
	for (int i = 0; i < 16; i++) c->r[i] = saved[i];
	uint32_t replacement = 0;
	int leaked = 0;
	for (int attempt = 0; attempt < 4 && total; attempt++) {
		const uint32_t cand = senran_part_guest_alloc(c, total);
		if (!cand) break;
		if ((cand & 15u) == 0 &&
		    !part_guard_ranges_overlap(owner, PART_GUARD_OWNER_SIZE,
		                              cand, total)) {
			replacement = cand;
			break;
		}
		leaked++;   /* kandidat menimpa owner: jangan di-free */
	}
	if (!replacement) {
		c->r[2] = 0; c->r[6] = 0;
		WR32(owner + 0x178, 0);
		fprintf(stderr,
		        "    part-relocate: GAGAL owner=%#x buffer=%#x size1=%u size2=%u leaked=%d gen=%d (v178 guest malloc gagal, buffer dikosongkan, memset owner dicegah, part-guard menangani)\\n",
		        owner, buffer, size1, size2, leaked,
		        fb_session_active() ? fb_session_generation() : 0);
		return;
	}
	if (senran_part_repl_n < 8192)
		senran_part_repl[senran_part_repl_n++] = replacement;
	c->r[2] = replacement;
	c->r[6] = replacement;
	WR32(owner + 0x178, replacement);
	fprintf(stderr,
	        "    part-relocate: buffer parts menimpa owner owner=%#x buffer-asli=%#x -> pengganti=%#x sumber=guest-malloc size1=%u size2=%u total=%u leaked=%d gen=%d player=%d enemy=%d (v178 sebelum memset fn_810f1328, blok asli dibiarkan teralokasi, pool2 tidak dipakai)\\n",
	        owner, buffer, replacement, size1, size2, total, leaked,
	        fb_session_active() ? fb_session_generation() : 0,
	        fb_session_player(), fb_session_enemy());
}
/* v186 dressing: placeholder index6/7 kembali diskip + size0 persis v180. Dummy TMD v182-v185 terbukti call-to-0 fn_8105a2f8 dan slot itu aksesoris kosong, bukan rambut; jangan bangun objek palsu. */
int recomp_hook_senran_part_create(Cpu *c) {   /* fn_810f1622 entry; 1=skip */
	static unsigned skipped, calls;
	calls++;
	const uint32_t owner = c->r[0], index = c->r[1], desc = c->r[2];
	uint32_t count = 0, parts = 0, sb = 0, c0 = 0, c4 = 0, c8 = 0;
	uint32_t vt0 = 0, vt4 = 0, vt8 = 0, e_c4_8 = 0, e_c0_8 = 0, e_c4_80 = 0, e_c8_10 = 0;
	uint32_t tmd = 0, sub = 0, sub_entry = 0;
	if (part_guard_ptr_ok(desc)) {
		tmd = RD32(desc); sub = RD32(desc + 4);
		sub_entry = senran_part_vt_entry(sub, 0x18, NULL);
	}
	if (part_guard_ptr_ok(owner)) {
		count = RD32(owner + 0x24); parts = RD32(owner + 0x28);
		if (part_guard_ptr_ok(parts) && index < count && count <= 512) {
			sb = parts + index * 0x188u;
			c0 = RD32(sb + 0xc0); c4 = RD32(sb + 0xc4); c8 = RD32(sb + 0xc8);
			e_c0_8 = senran_part_vt_entry(c0, 8, &vt0);
			e_c4_8 = senran_part_vt_entry(c4, 8, &vt4);
			if (part_guard_vt_ok(vt4)) e_c4_80 = RD32(vt4 + 0x80);
			e_c8_10 = senran_part_vt_entry(c8, 0x10, &vt8);
		}
	}
	if (part_guard_owner_parts_overlap(owner, parts, count)) {
		const uint32_t ownervt = RD32(owner);
		const uint32_t entry108 = part_guard_vt_ok(ownervt) ? RD32(ownervt + 0x108) : 0;
		fprintf(stderr, "    part-overlap: owner di dalam buffer parts owner=%#x ownervt=%#x entry108=%#x parts=%#x count=%u index=%u buffer=%#x ra=%#x gen=%d player=%d enemy=%d (v177 relokasi fn_810f1328 tidak mencegah jalur ini, konstruktor tidak diskip)\n",
		        owner, ownervt, entry108, parts, count, index, c->r[3], c->r[14],
		        fb_session_active() ? fb_session_generation() : 0,
		        fb_session_player(), fb_session_enemy());
	}
	/* v187 instrumentasi dressing (log saja): semua part preview
	 * owner dressing count44 sekali per owner+index, supaya log
	 * berikut mengidentifikasi index rambut + descriptornya
	 * (Miyabi ON vs OFF), bukan menebak index6/7. */
	if (part_guard_ptr_ok(owner) && RD32(owner) == 0x813f4d68u && count == 44u && index < 44u) {
		static uint32_t dress_owner; static uint64_t dress_seen;
		if (dress_owner != owner) { dress_owner = owner; dress_seen = 0; }
		if (!(dress_seen & (1ull << index))) {
			dress_seen |= 1ull << index;
			fprintf(stderr, "    dressing-part: index=%u desc=%#x tmd=%#x sub=%#x desc14=%d desc16=%d c0=%#x c4=%#x c8=%#x ra=%#x (v187 log saja)\n",
			        index, desc, tmd, sub,
			        part_guard_ptr_ok(desc) ? (int)(int16_t)RD16(desc + 0x14) : 0,
			        part_guard_ptr_ok(desc) ? (int)(int16_t)RD16(desc + 0x16) : 0,
			        c0, c4, c8, c->r[14]);
		}
	}
	int reason = part_guard_reason(owner, index, desc, count, parts,
	                               c0, c4, c8, vt0, vt4, vt8,
	                               e_c0_8, e_c4_8, e_c4_80, e_c8_10);
	if (reason == PART_GUARD_OK)
		reason = part_guard_desc_reason(desc, tmd, sub, sub_entry);
	if (reason == PART_GUARD_OK) return 0;
	if (reason == PART_GUARD_DESC_SUB) {
		/* sub sampah dibuang, konstruktor asli jalan tanpa
		 * sub (preseden joint-grow v162 zero-sub); size dan
		 * part tetap dibangun dari tmd yang sehat. */
		WR32(desc + 4, 0);
		fprintf(stderr, "    part-guard: desc-sub dibuang fn_810f1622 owner=%#x index=%u desc=%#x tmd=%#x sub=%#x ra=%#x (v172, konstruktor jalan tanpa sub)\n",
		        owner, index, desc, tmd, sub, c->r[14]);
		return 0;
	}
	if (++skipped <= 8 || skipped % 50 == 0) {
		senran_dbgalloc_stats("part-guard skip");   /* v173: penuh atau bukan */
		fprintf(stderr, "    part-guard: skip part rusak #%u/%u alasan=%s owner=%#x ownervt=%#x index=%u count=%u desc=%#x tmd=%#x sub=%#x desc14=%d desc16=%d parts=%#x c0=%#x c4=%#x c8=%#x vt=%#x/%#x/%#x ra=%#x gen=%d (v172 fn_810f1622)\n",
		        skipped, calls, part_guard_reason_name(reason), owner,
		        part_guard_ptr_ok(owner) ? RD32(owner) : 0, index, count,
		        desc, tmd, sub,
		        part_guard_ptr_ok(desc) ? (int)(int16_t)RD16(desc + 0x14) : 0,
		        part_guard_ptr_ok(desc) ? (int)(int16_t)RD16(desc + 0x16) : 0,
		        parts, c0, c4, c8, vt0, vt4, vt8, c->r[14],
		        fb_session_active() ? fb_session_generation() : 0);
	}
	return 1;
}
int recomp_hook_senran_part_size(Cpu *c) {   /* fn_810f11e2 entry; 1=skip, r0=size */
	static unsigned skipped;
	const uint32_t desc = c->r[0];
	uint32_t tmd = 0, sub = 0, sub_entry = 0;
	if (part_guard_ptr_ok(desc)) {
		tmd = RD32(desc); sub = RD32(desc + 4);
		sub_entry = senran_part_vt_entry(sub, 0x18, NULL);
	}
	const int reason = part_guard_desc_reason(desc, tmd, sub, sub_entry);
	if (reason == PART_GUARD_OK) return 0;
	if (reason == PART_GUARD_DESC_SUB) {
		WR32(desc + 4, 0);
		fprintf(stderr, "    part-guard: desc-sub dibuang fn_810f11e2 desc=%#x tmd=%#x sub=%#x ra=%#x (v172, size tanpa sub)\n",
		        desc, tmd, sub, c->r[14]);
		return 0;
	}
	if (++skipped <= 8 || skipped % 50 == 0)
		fprintf(stderr, "    part-guard: size0 fn_810f11e2 #%u alasan=%s desc=%#x tmd=%#x sub=%#x ra=%#x (v172, cegah deref/call-to-0)\n",
		        skipped, part_guard_reason_name(reason), desc, tmd, sub,
		        c->r[14]);
	c->r[0] = 0;
	return 1;
}
/* Accessor part bersama: obj_off = offset subobj di part,
 * entry_off = offset virtual (0xffffffff = tanpa entry, 4e60).
 * Return 1 = skip, r0 sudah diisi nilai aman pemanggil. */
static int senran_part_accessor_guard(Cpu *c, const char *site,
                                      uint32_t obj_off, uint32_t entry_off,
                                      uint32_t skip_r0, int zero_vec) {
	static unsigned skipped;
	const uint32_t owner = c->r[0], index = c->r[1];
	uint32_t count = 0, parts = 0, obj = 0, vt = 0, entry = 0x810f0001u;
	if (part_guard_ptr_ok(owner)) {
		count = RD32(owner + 0x24); parts = RD32(owner + 0x28);
		if (part_guard_ptr_ok(parts) && index < count && count <= 512)
			obj = RD32(parts + index * 0x188u + obj_off);
	}
	if (entry_off != 0xffffffffu)
		entry = senran_part_vt_entry(obj, entry_off, &vt);
	else if (part_guard_ptr_ok(obj))
		vt = RD32(obj);
	const int reason = part_guard_accessor_reason(owner, index, count,
	                                              parts, obj, vt, entry);
	if (reason == PART_GUARD_OK) return 0;
	if (++skipped <= 8 || skipped % 50 == 0)
		fprintf(stderr, "    part-guard: skip accessor %s #%u alasan=%s owner=%#x ownervt=%#x index=%u count=%u parts=%#x obj=%#x vt=%#x entry=%#x ra=%#x gen=%d (v172, cegah call-to-0 lr810f4e8f)\n",
		        site, skipped, part_guard_reason_name(reason), owner,
		        part_guard_ptr_ok(owner) ? RD32(owner) : 0, index, count,
		        parts, obj, vt, entry_off == 0xffffffffu ? 0 : entry,
		        c->r[14],
		        fb_session_active() ? fb_session_generation() : 0);
	c->r[0] = skip_r0;
	if (zero_vec) { c->vfp.d[0] = 0; c->vfp.d[1] = 0; }
	return 1;
}
int recomp_hook_senran_part_acc_4c8e(Cpu *c) {  /* c4 vt+0x74/0x7c/0x60, return bool */
	/* Fungsi asli memanggil [owner] vtable+0xa8 lebih dulu,
	 * lalu c4 vtable+0x74/+0x7c/+0x60; ketiganya divalidasi. */
	const uint32_t owner = c->r[0];
	uint32_t vt = 0;
	const uint32_t e_owner = senran_part_vt_entry(owner, 0xa8, &vt);
	if (!part_guard_fn_ok(e_owner)) {
		fprintf(stderr, "    part-guard: skip accessor fn_810f4c8e alasan=entry-virtual-rusak owner=%#x vt=%#x entry=%#x ra=%#x (v172)\n",
		        owner, vt, e_owner, c->r[14]);
		c->r[0] = 0;
		return 1;
	}
	if (senran_part_accessor_guard(c, "fn_810f4c8e", 0xc4, 0x74, 0, 0))
		return 1;
	/* entry +0x7c/+0x60 pada vtable c4 yang sama */
	const uint32_t parts = RD32(owner + 0x28);
	const uint32_t c4 = RD32(parts + c->r[1] * 0x188u + 0xc4);
	uint32_t vt4 = 0;
	const uint32_t e7c = senran_part_vt_entry(c4, 0x7c, &vt4);
	const uint32_t e60 = part_guard_vt_ok(vt4) ? RD32(vt4 + 0x60) : 0;
	if (!part_guard_fn_ok(e7c) || !part_guard_fn_ok(e60)) {
		fprintf(stderr, "    part-guard: skip accessor fn_810f4c8e alasan=entry-virtual-rusak owner=%#x c4=%#x vt=%#x e7c=%#x e60=%#x ra=%#x (v172)\n",
		        owner, c4, vt4, e7c, e60, c->r[14]);
		c->r[0] = 0;
		return 1;
	}
	return 0;
}
int recomp_hook_senran_part_acc_4cfc(Cpu *c) {  /* c4 vt+0x74 */
	return senran_part_accessor_guard(c, "fn_810f4cfc", 0xc4, 0x74, 0, 0);
}
int recomp_hook_senran_part_acc_4d20(Cpu *c) {  /* cc vt+0x24, vec q0 */
	return senran_part_accessor_guard(c, "fn_810f4d20", 0xcc, 0x24, 0, 1);
}
int recomp_hook_senran_part_acc_4d46(Cpu *c) {  /* cc vt+0x28, vec q0 */
	return senran_part_accessor_guard(c, "fn_810f4d46", 0xcc, 0x28, 0, 1);
}
int recomp_hook_senran_part_acc_4d6c(Cpu *c) {  /* cc vt+0x1c, vec q0 */
	return senran_part_accessor_guard(c, "fn_810f4d6c", 0xcc, 0x1c, 0, 1);
}
int recomp_hook_senran_part_acc_4d92(Cpu *c) {  /* cc vt+0x20, vec q0 */
	return senran_part_accessor_guard(c, "fn_810f4d92", 0xcc, 0x20, 0, 1);
}
int recomp_hook_senran_part_acc_4e60(Cpu *c) {  /* [b8]+0xc0 field */
	return senran_part_accessor_guard(c, "fn_810f4e60", 0xb8, 0xffffffffu, 0, 0);
}
int recomp_hook_senran_part_acc_4e74(Cpu *c) {  /* b8 vt+0xa8, crash v171 lr810f4e8f */
	return senran_part_accessor_guard(c, "fn_810f4e74", 0xb8, 0xa8, 0, 0);
}
int recomp_hook_senran_part_acc_4e90(Cpu *c) {  /* b8 vt+0xac, null path asli -1 */
	return senran_part_accessor_guard(c, "fn_810f4e90", 0xb8, 0xac,
	                                  0xffffffffu, 0);
}
int senran_cast_registry_get(uint32_t *out, int max) {
	const int gen = fb_session_active() ? fb_session_generation() : 0;
	int n = 0;
	for (int i = 0; i < senran_cast_registry_n && n < max; i++)
		if (senran_cast_registry_gen[i] == gen)
			out[n++] = senran_cast_registry[i];
	return n;
}
