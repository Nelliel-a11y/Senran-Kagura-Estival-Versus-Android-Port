/* Senran Free Battle session scope (v153).
 *
 * Panel Terapkan only writes the 005-freebattle overlay and preferences.
 * It must not change a manual mission.  A session becomes active only in
 * the live Dojo task update after the wireless panel's Mulai counter
 * changes, and it ends when the battle scene is left (or when a later
 * external SetData proves a manual/next mission).  The state is process
 * local, never a persisted setting, so a restart cannot inherit it.
 *
 * Weak storage follows repatch_net_lobby_seq_shared: hooks.c, cheats.c and
 * the two TUs including repatch.h all see one session.  Configuration is
 * snapshotted at Mulai; changing selectors during battle cannot retarget
 * full-max/Practice/descriptor decisions mid-session.
 */
#ifndef FREEBATTLE_SESSION_H
#define FREEBATTLE_SESSION_H
#include <stdint.h>
#include <stdio.h>
#include <time.h>   /* preload Mulai stamp (timeout dari Mulai, bukan dari boot) */

#ifdef __cplusplus
extern "C" {
#endif

#define FB_SESSION_SCENE_BATTLE 11
#define FB_SESSION_SCENE_DOJO 12
#define FB_SESSION_SCENE_MISSION_SELECT 15
#define FB_SESSION_DOJO_VTABLE 0x813f7900u

__attribute__((weak)) int fb_session_state_shared;
__attribute__((weak)) int fb_session_generation_shared;
__attribute__((weak)) int fb_session_player_shared;
__attribute__((weak)) int fb_session_enemy_shared;
__attribute__((weak)) int fb_session_stage_shared;
__attribute__((weak)) int fb_session_level_max_shared;
__attribute__((weak)) int fb_session_hpsp_full_shared;
__attribute__((weak)) int fb_session_practice_shared;
__attribute__((weak)) int fb_session_ai_shared;
__attribute__((weak)) int fb_session_enemy_descriptor_done_shared;
__attribute__((weak)) int fb_session_seen_battle_shared;
__attribute__((weak)) int fb_session_abort_held_frames_shared;
__attribute__((weak)) int fb_session_pending_off_shared; /* v175 OFF saat battle */
__attribute__((weak)) int fb_shortcut_state_shared; /* launcher FREE BATTLE shortcut, sekali jalan */
__attribute__((weak)) int fb_shortcut_auto_shared; /* v180 auto-advance title->Continue->load terbaru */
__attribute__((weak)) int fb_shortcut_inject_shared; /* v180 mask tombol Vita yang diinjeksi (display.c) */
__attribute__((weak)) int fb_shortcut_gen_shared; /* v180 generasi arm (token launch baru) */
__attribute__((weak)) int fb_shortcut_continue_done_shared; /* v180 Continue sudah dipilih sekali */
__attribute__((weak)) int fb_shortcut_token_shared; /* v180 token launch terakhir (proses reuse) */
__attribute__((weak)) int fb_cover_state_shared; /* v181 cover opak boot: 0 tidak ada 1 menutup 2 perlu-manual 3 manual-terbuka 4 masuk-battle */
__attribute__((weak)) int fb_cover_reason_shared; /* v181 alasan manual: 1 timeout 2 tanpa-save 3 dialog-bukan-load 4 apply-gagal */
__attribute__((weak)) int fb_load_verified_shared; /* v181 dialog load terbaru+Yes terbukti dijawab */
__attribute__((weak)) int fb_continue_attempts_shared; /* v181 Continue ditulis ulang sampai dialog load */
__attribute__((weak)) int fb_real_input_shared; /* v181 input asli SESUDAH cover dibuka manual (shield saat cover) */
__attribute__((weak)) int fb_start_applied_shared; /* v181 overlay+counter scene12 tepat sekali per token */
__attribute__((weak)) int fb_save_slot_shared; /* v182 slot save pilihan panel +1 (0 = tidak ada pilihan/tanpa save) */
__attribute__((weak)) long long fb_preload_release_ms_shared; /* preload: monotonic ms Mulai melepas Continue (0 = belum) */
__attribute__((weak)) int fb_preload_title_ready_shared; /* preload: title state9/4 terlihat di belakang panel */
__attribute__((weak)) int fb_boot_skip_generation_shared; /* skip logo/timer: generasi shortcut yang sudah menulis next=9 (0=belum; generasi produksi mulai 1) */

static inline int fb_session_active(void) {
	/* v172: state 2 = begin in progress, snapshot belum terbit;
	 * hanya 1 yang aktif, supaya thread lain tidak membaca
	 * player/enemy/generation basi sesudah CAS begin. */
	return __atomic_load_n(&fb_session_state_shared, __ATOMIC_ACQUIRE) == 1;
}
static inline int fb_session_generation(void) {
	return __atomic_load_n(&fb_session_generation_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_session_player(void) {
	return __atomic_load_n(&fb_session_player_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_session_enemy(void) {
	return __atomic_load_n(&fb_session_enemy_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_session_stage(void) {
	return __atomic_load_n(&fb_session_stage_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_session_level_max(void) {
	return __atomic_load_n(&fb_session_level_max_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_session_hpsp_full(void) {
	return fb_session_active() &&
	       __atomic_load_n(&fb_session_hpsp_full_shared, __ATOMIC_ACQUIRE) != 0;
}
static inline int fb_session_practice(void) {
	return fb_session_active() &&
	       __atomic_load_n(&fb_session_practice_shared, __ATOMIC_ACQUIRE) != 0;
}
/* v171 koreksi Nelliel: exit menang/kalah/pause-abort langsung
 * menu Nirkabel ASLI game, BUKAN panel Free Battle auto-open
 * (v169). Panel hanya bila pengguna memilih Nirkabel lagi.
 * Stub arm/take dipertahankan agar pemanggil lama tidak pernah
 * membuka panel. */
static inline void fb_session_return_arm(void) {}
static inline int fb_session_return_take(int current, int next) {
	(void)current; (void)next;
	return 0;
}
static inline int fb_session_seen_battle(void) {
	return __atomic_load_n(&fb_session_seen_battle_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_session_ai(void) {
	return __atomic_load_n(&fb_session_ai_shared, __ATOMIC_ACQUIRE);
}
/* v175: OFF in-game seperti mod lain. Tanpa sesi pemanggil langsung
 * menulis .off; saat battle hanya pending, sesi berjalan tidak
 * diubah di tengah load, lalu overlay memfinalkan sesudah exit/
 * pause-abort ketika session sudah tidak aktif. */
static inline int fb_session_pending_off(void) {
	return __atomic_load_n(&fb_session_pending_off_shared, __ATOMIC_ACQUIRE);
}
static inline void fb_session_set_pending_off(int on) {
	__atomic_store_n(&fb_session_pending_off_shared, !!on, __ATOMIC_RELEASE);
}
static inline int fb_session_take_pending_off(void) {
	return __atomic_exchange_n(&fb_session_pending_off_shared, 0,
	                           __ATOMIC_ACQ_REL);
}

/* v171 roster: 0..24 + Sayuri pl27 eksperimen terkunci _00
 * (data inti lengkap di base Chunk00); pl25/26/28-34 ditahan
 * karena slot model/motion/effect-nya Chunk16 yang hilang. */
static inline int fb_session_char_ok(int id) {
	return (id >= 0 && id <= 24) || id == 27;
}

/* Returns the new generation, or 0 when already active/invalid. */
static inline int fb_session_begin(int player, int enemy, int stage,
                                   int level_max, int hpsp_full,
                                   int practice, int ai) {
	if (!fb_session_char_ok(player) || !fb_session_char_ok(enemy) ||
	    stage < 0 || stage > 26 || level_max < 0 || level_max > 2 ||
	    ai < 0 || ai > 4)
		return 0;
	int expected = 0;
	if (!__atomic_compare_exchange_n(&fb_session_state_shared, &expected, 2, 0,
	                                 __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return 0;
	__atomic_store_n(&fb_session_player_shared, player, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_enemy_shared, enemy, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_stage_shared, stage, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_level_max_shared, level_max, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_hpsp_full_shared, !!hpsp_full, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_practice_shared, !!practice, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_ai_shared, ai, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_enemy_descriptor_done_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_seen_battle_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_abort_held_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_pending_off_shared, 0,
	                 __ATOMIC_RELAXED);
	const int generation =
		__atomic_add_fetch(&fb_session_generation_shared, 1, __ATOMIC_ACQ_REL);
	/* v172 publish sesudah snapshot+generation lengkap. */
	__atomic_store_n(&fb_session_state_shared, 1, __ATOMIC_RELEASE);
	fprintf(stderr,
	        "    freebattle session: START generation=%d player=pl%d enemy=pl%d "
	        "stage=bg%d level-max=%d hp/sp-full=%d practice=%d ai=%d "
	        "(Mulai only; Terapkan alone inactive, v153)\n",
	        generation, player, enemy, stage, level_max, !!hpsp_full,
	        !!practice, ai);
	return generation;
}

/* Returns the ended generation, or 0 when already idle.  Guest-state
 * restoration is the caller's job and must happen around this call. */
static inline int fb_session_end(const char *reason) {
	int expected = 1;
	if (!__atomic_compare_exchange_n(&fb_session_state_shared, &expected, 0, 0,
	                                 __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return 0;
	const int generation = fb_session_generation();
	/* Audit 2026-12-20: clear the snapshot so no getter can leak a
	 * stale player/enemy/level/practice into a manual mission even
	 * if a caller forgets fb_session_active().  Generation is kept:
	 * it only ever increases, so second-run identity stays unique. */
	__atomic_store_n(&fb_session_player_shared, -1, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_enemy_shared, -1, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_stage_shared, -1, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_level_max_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_hpsp_full_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_practice_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_ai_shared, 2, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_enemy_descriptor_done_shared, 0,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_seen_battle_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_abort_held_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	fprintf(stderr,
	        "    freebattle session: END generation=%d reason=%s "
	        "(full-max/mob/placement scope off, v153)\n",
	        generation, reason ? reason : "unknown");
	return generation;
}

/* Scene watchdog, called from begin-frame.  Returns 1 exactly when the
 * caller should restore guest state and end the session.  Starting is
 * current=Dojo(12), next=battle(11); battle is current=11.  Leaving to
 * mission-select/Dojo/event/result is current!=11 after battle was seen.
 * A diverted start (never reached battle, no longer Dojo) also ends. */
static inline int fb_session_scene_should_end(int current, int next) {
	(void)next;
	if (!fb_session_active()) return 0;
	if (current == FB_SESSION_SCENE_BATTLE) {
		__atomic_store_n(&fb_session_seen_battle_shared, 1, __ATOMIC_RELEASE);
		return 0;
	}
	if (current < 0) return 0;
	if (__atomic_load_n(&fb_session_seen_battle_shared, __ATOMIC_ACQUIRE))
		return 1;
	return current != FB_SESSION_SCENE_DOJO;
}

/* Battle exit redirect (v155): win or lose, a Free Battle session must
 * return straight to Dojo/Nirkabel, skipping mission-select scene15
 * where result/EXP/save and Girl's Heart flow advance run.  The caller
 * observes current=battle,next=mission-select before scene15 is made
 * and rewrites next to Dojo.  Manual missions (no session) and a start
 * that never reached battle are never redirected.  Returns the scene
 * to write, or -1 when next must be left alone. */
static inline int fb_session_exit_redirect(int current, int next) {
	if (!fb_session_active()) return -1;
	if (current != FB_SESSION_SCENE_BATTLE) return -1;
	/* v171 pause-abort: jalur keluar apa pun dari battle sesi
	 * (mission-select/result/Dojo langsung/scene lain) mendarat
	 * menu Nirkabel asli (scene12), bukan panel FB/result.
	 * next=-1 (belum ada transisi) dan next=battle dibiarkan. */
	if (next < 0 || next == FB_SESSION_SCENE_BATTLE ||
	    next == FB_SESSION_SCENE_DOJO)
		return -1;
	if (!__atomic_load_n(&fb_session_seen_battle_shared, __ATOMIC_ACQUIRE))
		return -1;
	return FB_SESSION_SCENE_DOJO;
}

/* The start is valid only from the live Dojo task while it is still the
 * current scene and no other scene transition is already queued.  The
 * caller ends any stale prior session before beginning the new one. */
static inline int fb_session_dojo_start_allowed(uint32_t vtable, int current,
                                                int next, int pending) {
	return pending && vtable == FB_SESSION_DOJO_VTABLE &&
	       current == FB_SESSION_SCENE_DOJO && next == -1;
}

/* fn_810812ba's decoded contract: advance the mission flow until the
 * first battle/end record (type 5 or 6), skipping opening dialogue
 * records such as unit25's type 1.  Hooks call the game's function and
 * use this only as a verified fallback if its index did not land there. */
static inline int fb_session_flow_skip_index(const int16_t *types, int count,
                                             int start) {
	int i = start < 0 ? 0 : start;
	while (i < count && types[i] != 5 && types[i] != 6) i++;
	return i;
}

/* fn_81081610's decoded selected-character contract: if any clear flag
 * for the mission is set, prep keeps save+0xc; only an uncleared mission
 * takes the unit's player field.  Homura mission 1 is cleared on the
 * phone, hence Mulai writes the panel player to save+0xc before prep. */
static inline int fb_session_prep_selected(int clear_any, int selected_before,
                                           int unit_player) {
	return clear_any ? selected_before : unit_player;
}

/* Dialog tengah battle (log v178, Nelliel: dialog Asuka-Homura masih
 * muncul di dalam misi walau flow-skip jalan): flow unit25 hanya
 * (1 dialog awal, 5 battle, 6 end), jadi dialog yang tersisa bukan
 * flow.  Battle scene init fn_811303f6 membuat talk object di
 * scene+0x1985f8 (ctor fn_811356a0 mengosongkan this+4 sepanjang
 * 0x37c, flag this+0x37c=0), lalu hanya untuk mission ctrl type==1
 * (arcade/Girl's Heart) memanggil ActTalk init fn_811356f6(this,
 * group=index/5, sub=index%5, manager).  Free Battle selalu
 * SetData(1,25), jadi selalu group=5 (Homura) sub=0 tanpa membaca
 * pemain/musuh panel: init memuat AdvText.cat (0x193b) +
 * ActTalkSpt.cat (0x1952) leaf 5, this+0x30 = leaf+sub*48 (3 section
 * talk misi 1), flag bit0=1.  Trigger fn_81135a2e(this,event 0..2)
 * dari battle update return 0 bila bit1 playing atau bit0
 * initialized tidak aktif, jadi melewati init membuat ketiga event
 * dialog tengah battle no-op; portrait loader fn_81135794/5824/58f6
 * memeriksa this+0x24 (null sesudah ctor) sehingga act_pl00/pl05
 * talk tidak dimuat.  Battle type selain arcade memang berjalan
 * ctor-only (caller hanya init untuk type1), jadi state ini dikenal
 * game, bukan state rusak.  Leaf3/placement/descriptor/AI/exit tidak
 * disentuh; suara battle karakter panel jalur sound/plXX.awb bukan
 * ActTalk vstr_arcade.awb.  Skip hanya saat sesi Free Battle aktif:
 * Girl's Heart manual (tanpa sesi) tetap dialog aslinya. */
static inline int fb_session_acttalk_skip(int group, int sub) {
	/* Caller terbukti Free Battle = unit25 -> group5/sub0.  Di luar
	 * itu jangan generalisasi: sesi saja sudah membatasi ke unit25,
	 * dan group/sub lain berarti jalur yang belum terbukti. */
	return fb_session_active() && group == 5 && sub == 0;
}

enum {
	FB_DESCRIPTOR_ALLOW = 0,
	FB_DESCRIPTOR_SUPPRESS_ZAKO = 1,
	FB_DESCRIPTOR_PLAYER = 2,
	FB_DESCRIPTOR_ENEMY = 3,
	FB_DESCRIPTOR_REWRITE_ENEMY = 4,
	FB_DESCRIPTOR_SUPPRESS_EXTRA = 5
};

/* Descriptor scope for one session.  Zako are suppressed.  The first
 * non-player character descriptor is the boss: rewritten to the panel
 * enemy when placement did not already do so.  Later non-player
 * character descriptors are extra cast and suppressed, preserving 1vs1.
 * When enemy==player, a descriptor with that id is the placement boss
 * (the player cast is not made by this descriptor on the proven path),
 * so it claims the enemy slot instead of being mistaken for the player. */
static inline int fb_session_descriptor_claim(int param) {
	if (!fb_session_active()) return FB_DESCRIPTOR_ALLOW;
	if (param >= 0x23) return FB_DESCRIPTOR_SUPPRESS_ZAKO;
	if (!fb_session_char_ok(param)) return FB_DESCRIPTOR_SUPPRESS_EXTRA;
	const int player = fb_session_player();
	const int enemy = fb_session_enemy();
	const int done = __atomic_load_n(
		&fb_session_enemy_descriptor_done_shared, __ATOMIC_ACQUIRE);
	/* v172: descriptor karakter pertama adalah boss musuh,
	 * termasuk param==player (boss placement asli Asuka saat
	 * pemain Asuka, atau overlay basi run sebelumnya yang
	 * musuhnya = pemain run ini, mis. run1 musuh Ikaruga ->
	 * run2 pemain Ikaruga musuh Sayuri: descriptor param1
	 * lama salah di-claim PLAYER dan musuh tidak pernah
	 * spawn).  Pemain tidak dibuat lewat descriptor ini di
	 * jalur terbukti; claim PLAYER hanya sesudah slot musuh
	 * terisi, untuk descriptor pemain yang muncul belakangan. */
	if (param == player && enemy != player && done)
		return FB_DESCRIPTOR_PLAYER;
	if (!done) {
		__atomic_store_n(&fb_session_enemy_descriptor_done_shared, 1,
		                 __ATOMIC_RELEASE);
		return param == enemy ? FB_DESCRIPTOR_ENEMY
		                      : FB_DESCRIPTOR_REWRITE_ENEMY;
	}
	return FB_DESCRIPTOR_SUPPRESS_EXTRA;
}

/* Audit 2026-12-20: same-mission retry inside battle (pause -> retry,
 * SetData(1,25) while scene11 current) keeps the session, but the
 * enemy descriptor claim from the first attempt must not suppress
 * the enemy on the retry.  The SetData hook calls this for that
 * exact case; a new Mulai already resets it in fb_session_begin. */
static inline void fb_session_descriptor_reset(const char *reason) {
	if (!fb_session_active()) return;
	__atomic_store_n(&fb_session_enemy_descriptor_done_shared, 0,
	                 __ATOMIC_RELEASE);
	fprintf(stderr,
	        "    freebattle session: enemy descriptor claim reset "
	        "generation=%d reason=%s (retry/second spawn in same "
	        "session, audit 2026-12-20)\n",
	        fb_session_generation(), reason ? reason : "unknown");
}

/* v172 pause-abort leak guard: external SetData saat battle sesi
 * ditahan untuk exit-redirect (hooks.c).  Bila transisi scene
 * tidak pernah datang (abort batal / retry jalur lain), sesi
 * tidak boleh bocor ke misi manual selamanya.  Watchdog
 * begin-frame memanggil tick ini; sesudah batas frame tanpa
 * transisi keluar battle, tick mengembalikan 1 sekali dan
 * pemanggil mengakhiri sesi.  1800 frame ~30-60 dtk, jauh di
 * atas transisi abort normal (beberapa frame). */
#define FB_SESSION_ABORT_HELD_LIMIT 1800
static inline void fb_session_abort_held_arm(void) {
	if (fb_session_active())
		__atomic_store_n(&fb_session_abort_held_frames_shared, 1,
		                 __ATOMIC_RELEASE);
}
static inline void fb_session_abort_held_clear(void) {
	__atomic_store_n(&fb_session_abort_held_frames_shared, 0,
	                 __ATOMIC_RELEASE);
}
static inline int fb_session_abort_held_tick(void) {
	if (!fb_session_active()) return 0;
	const int frames = __atomic_load_n(
		&fb_session_abort_held_frames_shared, __ATOMIC_ACQUIRE);
	if (!frames) return 0;
	if (frames > FB_SESSION_ABORT_HELD_LIMIT) {
		fb_session_abort_held_clear();
		return 1;
	}
	__atomic_store_n(&fb_session_abort_held_frames_shared, frames + 1,
	                 __ATOMIC_RELEASE);
	return 0;
}

/* Audit 2026-12-20: the 005 overlay files are rewritten by Terapkan
 * at any time, including mid-battle from the pause panel.  Dynamic
 * serve must only serve the choice snapshotted at Mulai; a newer
 * Terapkan applies to the next Mulai, never to the running session
 * or a manual mission.  repatch.h reads freebattle.json and checks
 * it against this snapshot before serving a dynamic candidate. */
static inline int fb_session_overlay_matches(int player, int enemy,
                                             int stage) {
	return fb_session_active() && player == fb_session_player() &&
	       enemy == fb_session_enemy() && stage == fb_session_stage();
}


/* Launcher FREE BATTLE shortcut (Nelliel 2026-12-20): intent sekali
 * jalan dari menu launcher tepat di bawah MAIN. Panel TIDAK dibuka di
 * title/boot: overlay_open mempause guest sebelum save dimuat, dan
 * Mulai terbukti hanya jalan dari task Dojo hidup (scene12) sesudah
 * save terbaru (termasuk kostum/aksesori/rambut dressing room) ada di
 * memori. Jadi intent di-arm saat boot, lalu panel mode Free Battle
 * dibuka sendiri begitu scene Dojo pertama tercapai -- pengguna tidak
 * menavigasi menu Dojo dan tidak memilih Nirkabel; pintu Nirkabel
 * tetap ada untuk membuka panel lagi. State proses-lokal, tidak
 * pernah disimpan: MAIN biasa (tanpa intent) tidak membuka panel,
 * dan sesudah panel diambil/ditutup intent habis (exit battle tidak
 * membuka panel lagi, sesuai koreksi v171).
 * 0=tidak ada, 1=armed menunggu Dojo, 2=siap dibuka overlay, 3=habis. */
enum {
	FB_SHORTCUT_NONE = 0,
	FB_SHORTCUT_ARMED = 1,
	FB_SHORTCUT_READY = 2,
	FB_SHORTCUT_DONE = 3
};
static inline int fb_shortcut_state(void) {
	return __atomic_load_n(&fb_shortcut_state_shared, __ATOMIC_ACQUIRE);
}
/* 1 bila intent baru di-arm; arm kedua dalam proses yang sama ditolak
 * supaya intent tidak bisa hidup lagi sesudah dipakai. */
static inline int fb_shortcut_arm(void) {
	int expected = FB_SHORTCUT_NONE;
	return __atomic_compare_exchange_n(&fb_shortcut_state_shared, &expected,
	                                   FB_SHORTCUT_ARMED, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
/* Dipanggil watchdog scene (hooks.c, begin-frame). Mengembalikan 1
 * tepat sekali saat transisi armed->ready (scene Dojo pertama, save
 * sudah dimuat game), 0 selain itu. Scene lain (title/battle/dressing
 * sebelum Dojo) tidak menghabiskan intent. */
static inline int fb_shortcut_note_scene(int current, int next) {
	(void)next;
	if (current != FB_SESSION_SCENE_DOJO) return 0;
	int expected = FB_SHORTCUT_ARMED;
	return __atomic_compare_exchange_n(&fb_shortcut_state_shared, &expected,
	                                   FB_SHORTCUT_READY, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
/* Overlay mengambil permintaan buka panel tepat sekali. */
static inline int fb_shortcut_take_panel_open(void) {
	int expected = FB_SHORTCUT_READY;
	return __atomic_compare_exchange_n(&fb_shortcut_state_shared, &expected,
	                                   FB_SHORTCUT_DONE, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
/* Pengguna menutup panel (Kembali) sebelum Mulai: intent habis, panel
 * tidak dibuka lagi sendiri; Nirkabel tetap pintu manualnya. */
static inline void fb_shortcut_cancel(void) {
	int state = fb_shortcut_state();
	while (state == FB_SHORTCUT_ARMED || state == FB_SHORTCUT_READY) {
		if (__atomic_compare_exchange_n(&fb_shortcut_state_shared, &state,
		                                FB_SHORTCUT_DONE, 0,
		                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			break;
	}
}

/* ---- preload Free Battle (panel native + boot di belakang) ----
 * Ketuk FREE BATTLE di launcher langsung start game: panel
 * Free Battle NATIVE tampil sejak frame pertama (FB_COVER_
 * PRELOAD) sambil boot jalan di belakangnya -- guest TIDAK
 * dipause (overlay.cpp apply_pause mengecualikan preload),
 * input asli di-shield display.c, backdrop opak panel menutup
 * logo/movie/title. Pemain/musuh/tempat/fullmax/Practice/AI +
 * slot save (default terbaru dari launcher) dipilih di panel
 * native itu.
 * Keputusan slot save: Continue DITAHAN sampai Mulai. Dialog
 * load bisa datang sebelum pengguna selesai memilih (skip
 * logo/timer membuat boot ke title makin cepat), dan load
 * yang sudah terverifikasi tidak bisa dibatalkan tanpa
 * restart -- slot yang diganti sesudahnya pasti terlambat.
 * Menahan di title (state9 tekan-tombol / state4 dispatch:
 * nol tulis choice, nol pulse Cross, dialog load tidak
 * dijawab) membuat perubahan slot kapan pun sebelum Mulai
 * selalu berlaku, tanpa balapan dan tanpa kunci mendadak.
 * Harga: Continue+load+Dojo berjalan sesudah Mulai di
 * belakang cover singkat (FB_COVER_COVERING), lalu scene12
 * apply+counter sekali -> Homura misi1. Timeout auto dihitung
 * dari Mulai, bukan dari boot, jadi memilih lama tidak
 * memicu Lanjut manual. Kembali dari panel preload =
 * fb_shortcut_cancel_all + quit ke launcher (overlay.cpp):
 * battle tidak start, Dojo manual tidak bocor, save tidak
 * disentuh (load belum pernah dijawab).
 * Urutan boot terbukti log v176-v180: scene3 Marvelous -> 5 ->
 * 4 Tamsoft -> 6 net-check -> 7 -> 8 OpMovie -> 9 title ->
 * save dialog load -> 12 Dojo. Title fn_81181390: state
 * this+0x28, choice this+0x4a4; state4 dispatch 0=New Game
 * fn_810827ca, 1=Continue fn_81082a14, 2=Share; state9
 * tekan-tombol, state10 next=12.
 * v181 Continue di-retry + diverifikasi: choice apa pun selain
 * 1 di state4 selama cover/auto ditulis ulang jadi 1 (choice
 * bisa reset 0/-1 sesudah tulis pertama; choice0 TANPA input
 * asli bukan New Game karena input di-shield). v182: choice=1
 * saja terbukti stuck di title (v181) -- Cross di-pulse
 * sesudah choice=1 sampai dialog load terbukti. Selesai hanya
 * bila dialog load terbukti dijawab (baris exists slot save
 * PILIHAN panel, default terbaru di UI, + Yes slot itu) atau
 * scene12 tercapai; slot pilihan absen = Lanjut manual. Timeout 75 dtk, tanpa
 * save, atau dialog bukan-load: cover tetap, tombol Lanjut
 * manual tampil; sesudah dibuka manual input asli dicatat dan
 * New Game pilihan pengguna membatalkan start tertunda.
 * Save/overwrite/delete tidak pernah dijawab otomatis.
 * Scene12: overlay apply overlay sekali + counter sekali
 * (fb_start_take_apply), hooks Dojo memulai sesi -> scene11,
 * cover lepas di battle. MAIN tanpa token: nol cover/panel. */
enum {
	FB_SHORTCUT_BTN_START = 0x0008,
	FB_SHORTCUT_BTN_CROSS = 0x4000,
	FB_SHORTCUT_AUTO_TIMEOUT_MS = 75000,
	FB_SHORTCUT_TITLE_STATE_DISPATCH = 4,
	FB_SHORTCUT_TITLE_STATE_PRESS = 9,
	FB_SHORTCUT_CHOICE_NEW_GAME = 0,
	FB_SHORTCUT_CHOICE_CONTINUE = 1
};
enum {
	FB_COVER_NONE = 0,
	FB_COVER_COVERING = 1,       /* opak, auto-advance jalan */
	FB_COVER_MANUAL_NEEDED = 2,  /* opak + tombol Lanjut manual */
	FB_COVER_REVEALED = 3,       /* dibuka manual, start tertunda tetap */
	FB_COVER_STARTING = 4,       /* scene12 apply+counter, menuju battle */
	FB_COVER_PRELOAD = 5         /* panel native memilih, boot di belakang, Continue ditahan */
};
enum {
	FB_MANUAL_NONE = 0,
	FB_MANUAL_TIMEOUT = 1,
	FB_MANUAL_NO_SAVE = 2,
	FB_MANUAL_NONLOAD_DIALOG = 3,
	FB_MANUAL_APPLY_FAILED = 4,
	FB_MANUAL_SLOT_MISSING = 5, /* v182 slot pilihan tidak ada di list load game */
	FB_MANUAL_PRELOAD_HOLD = 6  /* dialog ditahan sampai Mulai panel preload (bukan manual) */
};
static inline int fb_shortcut_auto_active(void) {
	return __atomic_load_n(&fb_shortcut_auto_shared, __ATOMIC_ACQUIRE) != 0;
}
static inline int fb_shortcut_generation(void) {
	return __atomic_load_n(&fb_shortcut_gen_shared, __ATOMIC_ACQUIRE);
}
static inline uint32_t fb_shortcut_inject_mask(void) {
	return (uint32_t)__atomic_load_n(&fb_shortcut_inject_shared,
	                                 __ATOMIC_ACQUIRE);
}
static inline void fb_shortcut_set_inject(uint32_t mask) {
	__atomic_store_n(&fb_shortcut_inject_shared, (int)mask,
	                 __ATOMIC_RELEASE);
}
static inline int fb_cover_state(void) {
	return __atomic_load_n(&fb_cover_state_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_cover_reason(void) {
	return __atomic_load_n(&fb_cover_reason_shared, __ATOMIC_ACQUIRE);
}
/* Cover opak tampil (termasuk perlu-manual + masuk-battle).
 * PRELOAD bukan cover: yang tampil panel native di atas
 * backdrop opak-nya sendiri (overlay.cpp), bukan cover ini. */
static inline int fb_cover_visible(void) {
	const int c = fb_cover_state();
	return c == FB_COVER_COVERING || c == FB_COVER_MANUAL_NEEDED ||
	       c == FB_COVER_STARTING;
}
/* Panel preload sedang memilih: boot jalan, Continue ditahan. */
static inline int fb_preload_choosing(void) {
	return fb_cover_state() == FB_COVER_PRELOAD;
}
static inline int fb_preload_title_ready(void) {
	return __atomic_load_n(&fb_preload_title_ready_shared,
	                       __ATOMIC_ACQUIRE) != 0;
}
static inline long long fb_preload_release_ms(void) {
	return __atomic_load_n(&fb_preload_release_ms_shared,
	                       __ATOMIC_ACQUIRE);
}
/* Input asli di-shield selama cover opak DAN panel preload:
 * tombol/stick pengguna tidak sampai guest (hanya injeksi
 * movie/title sesudah Mulai yang lewat) dan tidak dihitung
 * input asli. Sentuhan panel sendiri lewat overlay ImGui,
 * bukan jalur guest ini. */
static inline int fb_cover_shield_active(void) {
	return fb_cover_visible() || fb_preload_choosing();
}
static inline int fb_load_verified(void) {
	return __atomic_load_n(&fb_load_verified_shared, __ATOMIC_ACQUIRE) != 0;
}
static inline int fb_continue_attempts(void) {
	return __atomic_load_n(&fb_continue_attempts_shared, __ATOMIC_ACQUIRE);
}
static inline int fb_real_input_seen(void) {
	return __atomic_load_n(&fb_real_input_shared, __ATOMIC_ACQUIRE) != 0;
}
/* Slot save pilihan panel preload (default terbaru dari
 * launcher, snapshot freebattle_save_slot + env launch, bisa
 * diganti di panel native sampai Mulai). Disimpan
 * +1 supaya 0 (weak zero-init) = tidak ada pilihan: dialog load
 * lalu TIDAK dijawab slot lain diam-diam, cover Lanjut manual. */
static inline int fb_selected_save_slot(void) {
	return __atomic_load_n(&fb_save_slot_shared, __ATOMIC_ACQUIRE) - 1;
}
static inline void fb_set_selected_save_slot(int slot) {
	__atomic_store_n(&fb_save_slot_shared,
	                 slot >= 0 && slot < 256 ? slot + 1 : 0,
	                 __ATOMIC_RELEASE);
}
/* Arm ulang token launch BARU (ketuk FREE BATTLE launcher;
 * proses :game dipakai ulang tetap generasi baru walau DONE
 * lama). Panel preload langsung tampil sebelum frame pertama
 * dipresent, boot di belakangnya, Continue ditahan Mulai. */
static inline int fb_shortcut_rearm(int token) {
	__atomic_store_n(&fb_shortcut_token_shared, token, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_continue_done_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_load_verified_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_continue_attempts_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_real_input_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_start_applied_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_boot_skip_generation_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_cover_reason_shared, FB_MANUAL_NONE,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_preload_release_ms_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_preload_title_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	fb_set_selected_save_slot(-1);   /* overlay memasang slot default terbaru sesudah rearm */
	fb_shortcut_set_inject(0);
	__atomic_store_n(&fb_cover_state_shared, FB_COVER_PRELOAD,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_auto_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_state_shared, FB_SHORTCUT_ARMED,
	                 __ATOMIC_RELEASE);
	return __atomic_add_fetch(&fb_shortcut_gen_shared, 1,
	                          __ATOMIC_ACQ_REL);
}
/* Mulai di panel preload: lepas tahan Continue tepat sekali.
 * Panel -> cover singkat, auto title/dialog jalan dengan slot
 * save terpilih saat ini juga, timeout dihitung dari sini.
 * 0 bila bukan preload (Mulai ganda / sudah manual / MAIN). */
static inline int fb_preload_mulai_at(long long now_ms) {
	int expected = FB_COVER_PRELOAD;
	if (!__atomic_compare_exchange_n(&fb_cover_state_shared, &expected,
	                                 FB_COVER_COVERING, 0,
	                                 __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return 0;
	__atomic_store_n(&fb_preload_release_ms_shared, now_ms,
	                 __ATOMIC_RELEASE);
	fb_shortcut_set_inject(0);
	return 1;
}
static inline int fb_preload_mulai(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return fb_preload_mulai_at((long long)ts.tv_sec * 1000ll +
	                           ts.tv_nsec / 1000000ll);
}
/* Auto berhenti, cover tetap + Lanjut manual (timeout/tanpa
 * save/dialog bukan-load/apply gagal). Start tertunda tetap:
 * sesudah manual sampai Dojo, apply+counter tetap sekali.
 * Selama panel preload memilih ini NO-OP: dialog/timeout
 * tidak boleh mencabut panel atau mematikan auto sebelum
 * Mulai -- dialog yang datang lebih dulu ditahan, lalu
 * dijawab sesudah Mulai pada poll berikutnya. */
/* Auto selesai normal di Dojo: cover tetap sampai battle. */
static inline void fb_shortcut_auto_done(void) {
	fb_shortcut_set_inject(0);
	__atomic_store_n(&fb_shortcut_auto_shared, 0, __ATOMIC_RELEASE);
}
static inline int fb_cover_need_manual(int reason) {
	if (fb_preload_choosing()) return 0;
	fb_shortcut_set_inject(0);
	const int was_auto = __atomic_exchange_n(&fb_shortcut_auto_shared, 0,
	                                         __ATOMIC_ACQ_REL);
	int expected = FB_COVER_COVERING;
	if (__atomic_compare_exchange_n(&fb_cover_state_shared, &expected,
	                                FB_COVER_MANUAL_NEEDED, 0,
	                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		__atomic_store_n(&fb_cover_reason_shared, reason,
		                 __ATOMIC_RELEASE);
		return 1;
	}
	if (fb_cover_state() == FB_COVER_MANUAL_NEEDED) return 0;
	return was_auto;
}
/* Pengguna menekan Lanjut manual di cover: game terlihat,
 * input asli mulai dicatat, start tertunda tetap armed. */
static inline int fb_cover_reveal_manual(void) {
	int expected = FB_COVER_MANUAL_NEEDED;
	return __atomic_compare_exchange_n(&fb_cover_state_shared, &expected,
	                                   FB_COVER_REVEALED, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
static inline void fb_note_real_input(void) {
	if (fb_cover_state() == FB_COVER_REVEALED)
		__atomic_store_n(&fb_real_input_shared, 1, __ATOMIC_RELEASE);
}
/* Dialog load terbukti: list baris exists terbaru dijawab
 * dan/atau Yes konfirmasi load. */
static inline void fb_note_load_verified(void) {
	__atomic_store_n(&fb_load_verified_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_continue_done_shared, 1,
	                 __ATOMIC_RELEASE);
}
/* Scene12 apply+counter tepat sekali per token. Overlay
 * memanggil ini sesudah READY; gagal apply -> manual. */
static inline int fb_start_take_apply(void) {
	if (fb_preload_choosing()) return 0;   /* apply+counter hanya sesudah Mulai */
	if (fb_shortcut_state() != FB_SHORTCUT_READY) return 0;   /* Kembali/MAIN tidak pernah apply */
	int expected = 0;
	if (!__atomic_compare_exchange_n(&fb_start_applied_shared, &expected,
	                                 1, 0, __ATOMIC_ACQ_REL,
	                                 __ATOMIC_ACQUIRE))
		return 0;
	__atomic_store_n(&fb_cover_state_shared, FB_COVER_STARTING,
	                 __ATOMIC_RELEASE);
	return 1;
}
static inline void fb_start_apply_failed(void) {
	__atomic_store_n(&fb_start_applied_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_cover_state_shared, FB_COVER_COVERING,
	                 __ATOMIC_RELEASE);
	fb_cover_need_manual(FB_MANUAL_APPLY_FAILED);
}
/* Battle tercapai: cover lepas (exit nanti menu Nirkabel asli,
 * tanpa panel/cover lagi). */
static inline int fb_cover_battle_reached(void) {
	int state = fb_cover_state();
	while (state == FB_COVER_COVERING || state == FB_COVER_STARTING ||
	       state == FB_COVER_REVEALED || state == FB_COVER_PRELOAD) {
		if (__atomic_compare_exchange_n(&fb_cover_state_shared, &state,
		                                FB_COVER_NONE, 0,
		                                __ATOMIC_ACQ_REL,
		                                __ATOMIC_ACQUIRE)) {
			fb_shortcut_set_inject(0);
			__atomic_store_n(&fb_shortcut_auto_shared, 0,
			                 __ATOMIC_RELEASE);
			return 1;
		}
	}
	return 0;
}
/* Batalkan auto saja (legacy): kini berarti perlu-manual. */
static inline int fb_shortcut_auto_cancel(void) {
	return fb_cover_need_manual(FB_MANUAL_TIMEOUT);
}
/* Batalkan semuanya (New Game manual sesudah cover dibuka /
 * MAIN di proses reuse): cover lepas, start tidak jalan. */
static inline void fb_shortcut_cancel_all(void) {
	fb_shortcut_set_inject(0);
	__atomic_store_n(&fb_shortcut_auto_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_preload_release_ms_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_preload_title_ready_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_cover_state_shared, FB_COVER_NONE,
	                 __ATOMIC_RELEASE);
	fb_shortcut_cancel();
}
static inline int fb_shortcut_auto_timed_out(long long start_ms,
                                             long long now_ms) {
	/* Memilih di panel preload boleh selama apa pun: timeout
	 * hanya sesudah Mulai melepas Continue, dihitung dari
	 * stamp Mulai (start_ms hooks = awal boot, termasuk lama
	 * memilih, tidak dipakai lagi sesudah release). */
	if (fb_preload_choosing()) return 0;
	const long long release = fb_preload_release_ms();
	if (release > 0)
		return now_ms - release > FB_SHORTCUT_AUTO_TIMEOUT_MS;
	return start_ms > 0 && now_ms - start_ms >
	                           FB_SHORTCUT_AUTO_TIMEOUT_MS;
}
/* Pulse skip OpMovie scene8 di belakang cover: START dulu
 * (terbukti log v179), lalu Cross bergantian, 150 ms tiap
 * 3 dtk mulai 500 ms. Scene lain = nol. */
static inline uint32_t fb_shortcut_movie_mask(int scene, int next,
                                              long long ms_in_scene) {
	if (scene != 8 || next != -1 || ms_in_scene < 500) return 0;
	const long long t = ms_in_scene - 500;
	if (t % 3000 >= 150) return 0;
	return ((t / 3000) % 2) ? FB_SHORTCUT_BTN_CROSS
	                        : FB_SHORTCUT_BTN_START;
}
/* Skip logo/timer khusus Free Battle armed (cover/auto aktif):
 * timeline log boot 2 -> 3 Marvelous -> 5 -> 4 Tamsoft ->
 * 6 net-check -> 7 DLC/addcont -> 8 OpMovie -> 9 title.
 * Pada current=2,next=-1 pemanggil (watchdog begin-frame
 * hooks.c) menulis next=9 tepat sekali per generasi shortcut.
 * v184 membuktikan itu saja tidak cukup: title scene9 yang
 * dibuat awal state 0->1->2 lalu mengantre next=3, boot balik
 * 3->5->4->6->7->9 (~20,98 dtk). v185 menahan antrean itu
 * (fb_shortcut_boot_hold_next) sebelum scene manager
 * mengonsumsinya; title yang sama lanjut state3->4 dan
 * Continue/dialog terbukti jalan di log v184. Title/Continue/
 * dialog load slot pilihan/scene12 apply/Homura misi1/exit
 * Nirkabel sesudahnya persis jalur v181/v182. MAIN manual
 * (tanpa token: auto mati, state NONE), cover yang sudah
 * dibuka manual/timeout (auto mati), dan next yang sudah
 * terisi guest tidak pernah ditimpa -- klaim sekali-jalan juga
 * tidak dikonsumsi oleh next terisi, hanya oleh tulis 9 ini.
 * Bila guest menimpa 9 sebelum scene manager mengonsumsinya,
 * boot lanjut normal tanpa percobaan kedua (aman, log scene
 * membuktikan 2->9 atau 2->3). Bila penahanan next=3
 * terlewat dan scene logo terlanjur dibuat, tidak ada
 * pemotongan paksa ke 9 (title kedua berosilasi di log v184);
 * boot normal aman dan log membuktikan penahanan terlewat.
 * Risiko yang BELUM terbukti
 * aman di HP: scene6 menjalankan NP/net-check mode3 dan
 * scene7 enumerasi addcont/DLC (log v179/v178), keduanya
 * ikut ter-skip; bila log HP menunjukkan DLC/Nirkabel rusak,
 * fallback-nya next=7 (DLC tetap) atau next=6 (net+DLC tetap),
 * bukan mengulang tulis ini. Mengembalikan scene untuk
 * ditulis pemanggil, atau -1 bila next dibiarkan. */
enum {
	FB_BOOT_SKIP_FROM_SCENE = 2,
	FB_BOOT_SKIP_TO_SCENE = 9   /* title */
};
static inline int fb_boot_skip_generation(void) {
	return __atomic_load_n(&fb_boot_skip_generation_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_shortcut_boot_skip_next(int current, int next) {
	if (current != FB_BOOT_SKIP_FROM_SCENE || next != -1)
		return -1;
	if (!fb_shortcut_auto_active() ||
	    fb_shortcut_state() != FB_SHORTCUT_ARMED)
		return -1;
	const int generation = fb_shortcut_generation();
	if (generation <= 0) return -1;
	int done = fb_boot_skip_generation();
	while (done != generation) {
		if (__atomic_compare_exchange_n(
			    &fb_boot_skip_generation_shared, &done,
			    generation, 0, __ATOMIC_ACQ_REL,
			    __ATOMIC_ACQUIRE))
			return FB_BOOT_SKIP_TO_SCENE;
	}
	return -1;
}
/* v185 penahan balik-logo: hanya sesudah skip 2->9 generasi
 * ini benar-benar tertulis, current=9 dan title mengantre
 * next=3, auto masih aktif, load belum terbukti. Pemanggil
 * menulis next=-1. Diulang bila title mengantre lagi.
 * MAIN manual (boot-skip generation 0 / auto mati), scene
 * lain, next lain (termasuk 12 sesudah load), dan sesudah
 * load terbukti tidak disentuh. */
static inline int fb_shortcut_boot_hold_next(int current, int next) {
	if (current != FB_BOOT_SKIP_TO_SCENE || next != 3) return 0;
	if (!fb_shortcut_auto_active() ||
	    fb_shortcut_state() != FB_SHORTCUT_ARMED) return 0;
	if (fb_load_verified()) return 0;
	return fb_boot_skip_generation() == fb_shortcut_generation() &&
	       fb_shortcut_generation() > 0;
}
enum {
	FB_TITLE_ACT_NONE = 0,
	FB_TITLE_ACT_CONTINUE = 1,   /* tulis choice=1 (retry) + pulse Cross */
	FB_TITLE_ACT_PRESS = 2,      /* state9: injeksi Cross */
	FB_TITLE_ACT_WAIT_VERIFY = 3,/* choice=1, pulse Cross sampai dialog load terbukti */
	FB_TITLE_ACT_NEW_GAME = -1   /* New Game input asli manual */
};
static inline int fb_shortcut_title_action(int title_state, int choice) {
	/* Preload: tahan Continue sampai Mulai. Title state9/4 di
	 * belakang panel dicatat siap, tapi nol tulis choice dan
	 * nol pulse Cross -- dispatch tidak pernah terkonfirmasi,
	 * New Game tidak pernah dalam permainan, slot save masih
	 * bebas diganti. Sesudah Mulai jalur retry v181/v182. */
	if (fb_preload_choosing()) {
		if (title_state == FB_SHORTCUT_TITLE_STATE_PRESS ||
		    title_state == FB_SHORTCUT_TITLE_STATE_DISPATCH)
			__atomic_store_n(&fb_preload_title_ready_shared, 1,
			                 __ATOMIC_RELEASE);
		return FB_TITLE_ACT_NONE;
	}
	/* New Game hanya bila cover sudah dibuka manual DAN ada
	 * input asli sesudahnya. Choice0 di belakang cover (kursor
	 * awal/reset) bukan pilihan pengguna. */
	if (title_state == FB_SHORTCUT_TITLE_STATE_DISPATCH &&
	    choice == FB_SHORTCUT_CHOICE_NEW_GAME &&
	    fb_cover_state() == FB_COVER_REVEALED && fb_real_input_seen() &&
	    fb_shortcut_state() == FB_SHORTCUT_ARMED)
		return FB_TITLE_ACT_NEW_GAME;
	if (!fb_shortcut_auto_active()) return FB_TITLE_ACT_NONE;
	if (title_state == FB_SHORTCUT_TITLE_STATE_DISPATCH) {
		if (choice == FB_SHORTCUT_CHOICE_CONTINUE)
			return fb_load_verified() ? FB_TITLE_ACT_NONE
			                          : FB_TITLE_ACT_WAIT_VERIFY;
		/* Retry: reset choice sesudah tulis pertama tidak
		 * menghentikan Continue; tulis lagi sampai dialog
		 * load terbukti / timeout manual. */
		__atomic_add_fetch(&fb_continue_attempts_shared, 1,
		                   __ATOMIC_ACQ_REL);
		return FB_TITLE_ACT_CONTINUE;
	}
	if (title_state == FB_SHORTCUT_TITLE_STATE_PRESS)
		return FB_TITLE_ACT_PRESS;
	return FB_TITLE_ACT_NONE;
}
/* v182 akar stuck v181: choice=1 saja tidak mengonfirmasi
 * Continue -- title state4 menunggu Cross, dan v181 hanya
 * menginjeksi Cross di state9, jadi boot berhenti di title di
 * belakang cover ("Memuat save terbaru..." diam). Pulse Cross
 * sesudah choice dipaksa 1 (hook menulis choice SEBELUM update
 * asli jalan, jadi dispatch frame itu juga melihat choice=1,
 * tidak pernah New Game) sampai dialog load terbukti / scene
 * berubah. Ritme aman: 6 frame tekan, 39 frame lepas (mask
 * benar-benar 0 antar pulse, edge baru tiap pulse; ~0,75-1,5
 * dtk per pulse pada update 60/30 Hz), bukan spam tiap frame.
 * Input asli tetap di-shield display.c selama cover. */
enum {
	FB_TITLE_CROSS_HOLD_FRAMES = 6,
	FB_TITLE_CROSS_PERIOD_FRAMES = 45
};
static inline uint32_t fb_shortcut_title_cross_mask(unsigned frame) {
	return (frame % FB_TITLE_CROSS_PERIOD_FRAMES) <
	               FB_TITLE_CROSS_HOLD_FRAMES
	               ? FB_SHORTCUT_BTN_CROSS : 0;
}
static inline int fb_title_action_pulses_cross(int act) {
	return act == FB_TITLE_ACT_CONTINUE ||
	       act == FB_TITLE_ACT_WAIT_VERIFY ||
	       act == FB_TITLE_ACT_PRESS;
}
/* Keputusan jawab save dialog. kind: 1=list, 2=yes/no.
 * disp: 1=save, 2=load, 3=delete. selected_row = indeks baris
 * exists dengan id slot PILIHAN panel (v182), -1 bila slot itu
 * tidak ada di list / tidak ada pilihan. Hanya baris slot
 * terpilih + Yes konfirmasi load UNTUK slot terpilih
 * (confirm_slot_ok) yang dijawab; slot terpilih absen = -999
 * (cover Lanjut manual, tidak pernah slot lain diam-diam).
 * Overwrite/save/delete tidak pernah dijawab. */
#define FB_SAVEDLG_NO_ANSWER (-999)
static inline int fb_shortcut_savedlg_decision(int disp, int kind,
                                               int load_confirm_msg,
                                               int selected_row,
                                               int confirm_slot_ok) {
	if (!fb_shortcut_auto_active()) return FB_SAVEDLG_NO_ANSWER;
	/* Dialog datang sebelum Mulai: tahan, jangan jawab slot
	 * mana pun. Poll dialog berikutnya sesudah Mulai menjawab
	 * slot terpilih saat itu (perubahan slot berlaku). */
	if (fb_preload_choosing()) return FB_SAVEDLG_NO_ANSWER;
	if (disp != 2) return FB_SAVEDLG_NO_ANSWER;
	if (kind == 1) return selected_row >= 0 ? selected_row
	                                        : FB_SAVEDLG_NO_ANSWER;
	if (kind == 2 && load_confirm_msg && confirm_slot_ok &&
	    fb_selected_save_slot() >= 0)
		return 1;
	return FB_SAVEDLG_NO_ANSWER;
}
static inline int fb_shortcut_savedlg_manual_reason(int disp, int kind,
                                                    int load_confirm_msg,
                                                    int selected_row,
                                                    int any_exists,
                                                    int confirm_slot_ok) {
	if (fb_preload_choosing()) return FB_MANUAL_PRELOAD_HOLD;
	if (disp == 2 && kind == 1) {
		if (!any_exists) return FB_MANUAL_NO_SAVE;
		if (selected_row < 0) return FB_MANUAL_SLOT_MISSING;
	}
	if (disp == 2 && kind == 2 && load_confirm_msg && !confirm_slot_ok)
		return FB_MANUAL_SLOT_MISSING;
	return FB_MANUAL_NONLOAD_DIALOG;
}

/* Host-test reset only; production sessions end through fb_session_end. */
static inline void fb_session_test_reset(void) {
	__atomic_store_n(&fb_session_state_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_session_generation_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_session_enemy_descriptor_done_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_session_seen_battle_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_session_abort_held_frames_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_session_pending_off_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_state_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_auto_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_inject_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_gen_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_continue_done_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_shortcut_token_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_cover_state_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_cover_reason_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_load_verified_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_continue_attempts_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_real_input_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_start_applied_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_save_slot_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_boot_skip_generation_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_preload_release_ms_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_preload_title_ready_shared, 0,
	                 __ATOMIC_RELEASE);
}

#ifdef __cplusplus
}
#endif
#endif
