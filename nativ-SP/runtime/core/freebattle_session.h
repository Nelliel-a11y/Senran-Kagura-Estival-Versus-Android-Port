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
/* Entri Dojo guest fn_8117f394 (decode ELF 2026-12-23):
 * byte 0x819b8f4c != 0 -> mode this+0x30=3, pane aktif
 * tabel[3] (Nirkabel, pane aktif saat Mulai di log vc231);
 * dest wireless fn_8117efa2 action4 menyetel byte ini=1
 * sebelum leave scene10, update Dojo state1 fn_8117f65c
 * membersihkannya sesudah pane dibuka. Mulai host melewati
 * dest action4/scene10, jadi byte=0 sepanjang battle
 * (diag byte8f4c=0 log vc231) dan exit menang/kalah yang
 * hanya menulis next=12 mendarat mode0/pane0 menu utama
 * dengan sisa state battle, bukan pane Nirkabel guest --
 * panel/karakter Pilih Misi + hub berantakan sesudah exit
 * vc231 walau intercept bersih sekali dan misi manual
 * tidak bocor. Intercept exit menyetel byte ini=1 persis
 * dest wireless guest; guest sendiri yang membuka pane3
 * dan membersihkan byte di state1. Nol panel auto-open:
 * panel tetap hanya dari net-check pilihan Nirkabel manual. */
#define FB_GUEST_WIRELESS_RETURN_ADDR 0x819b8f4cu
#define FB_GUEST_PAUSE_RETURN_ADDR 0x819b8fe7u
#define FB_GUEST_RETURN_MODE_ADDR 0x81426134u
#define FB_GUEST_PREV_SCENE_ADDR 0x81426130u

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
__attribute__((weak)) int fb_session_player_descriptor_done_shared; /* mirror: descriptor param sama kedua = pemain */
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
__attribute__((weak)) int fb_exit_wireless_armed_gen_shared; /* exit FB: generasi yang menunggu entri Nirkabel asli sesudah scene12 (0=tidak ada) */
__attribute__((weak)) int fb_exit_wireless_fired_gen_shared; /* exit FB: generasi terakhir yang entri Nirkabelnya sudah ditembak sekali */
__attribute__((weak)) int fb_exit_pending_gen_shared; /* pending-exit: generasi yang next=12-nya sudah ditulis tetapi guest belum mendarat scene12 (0=tidak ada) */
__attribute__((weak)) int fb_exit_pending_reason_shared; /* pending-exit: FB_EXIT_PENDING_* */
__attribute__((weak)) int fb_exit_pending_frames_shared; /* pending-exit: begin-frame current=11 sesudah arm */
__attribute__((weak)) int fb_exit_pending_landed_frames_shared; /* pending-exit: begin-frame current=12 menunggu complete dojo-update */
__attribute__((weak)) int fb_adhoc_connected_gen_shared; /* popup koneksi vc234: generasi exit FB yang adhoc-nya dilaporkan CONNECTED selama mendarat pane3 (0=tidak ada) */
__attribute__((weak)) int fb_ayame_equip_armed_gen_shared; /* Ayame equip snapshot generasi aktif (0=tidak ada) */
/* Leave Dojo guest utuh fn_8117eda0 sekali per generasi Mulai
 * (pengganti cleanup pane manual vc218 + restore global B vc219-
 * vc220 yang engage tetapi header tetap nempel vc218-vc227). */
__attribute__((weak)) int fb_dojo_leave_gen_shared;
/* Transisi tutup Dojo guest state7 (header/gerbang 2026-12-23):
 * generasi yang dest-nya sudah dipilih guest fn_8117efa2 dan
 * menunggu state8 untuk SetData sintetis sebelum leave guest
 * fn_8117eda0 menulis next=11 sendiri (0=tidak ada). */
__attribute__((weak)) int fb_dojo_transition_gen_shared;
/* Entri Nirkabel asli game = sceNetCheckDialogInit mode1 yang
 * di-intercept apputil.c -> repatch_wireless_cpu_signal (repatch.h,
 * weak): sinyal yang sama persis dengan pengguna memilih Nirkabel
 * Lokal di Dojo. Weak extern: TU/test tanpa repatch.h tidak link
 * error dan tidak menembak apa pun. */
__attribute__((weak)) extern void repatch_wireless_cpu_signal(void);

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
/* Exit FB (koreksi diagnosis 2026-12-20): redirect 15->12 hanya
 * mendarat di menu Dojo, BUKAN menu Nirkabel -- scene12 adalah
 * Dojo, Nirkabel adalah entri menu di dalamnya. Exit
 * menang/kalah/pause-abort mendarat menu asli scene12;
 * arm di sini hanya bookkeeping pendaratan per generasi.
 * vc219 (log T820/T612 + Nelliel 17:38-17:39): menembak
 * repatch_wireless_cpu_signal() sintetis di frame pertama
 * scene12 = panel auto-kebuka sebelum Nirkabel dipilih,
 * Mulai gen2 stall (dojo-update tidak jalan) / crash
 * call-to-0. Panel HANYA dari pilihan Nirkabel manual
 * (guest net check mode1), nol sinyal dari exit. Misi
 * manual tidak pernah meng-arm. Arm batal bila
 * scene menyimpang ke selain battle/Dojo sebelum scene12 (exit
 * gagal/manual mengambil alih) dan dibersihkan Mulai baru.
 * Stub arm/take lama dipertahankan agar pemanggil lama tidak
 * membuka panel lewat jalur v169. */
static inline int fb_exit_wireless_armed_generation(void) {
	return __atomic_load_n(&fb_exit_wireless_armed_gen_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_exit_wireless_fired_generation(void) {
	return __atomic_load_n(&fb_exit_wireless_fired_gen_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline void fb_exit_wireless_arm(void) {
	const int generation = fb_session_generation();
	if (generation <= 0 ||
	    fb_exit_wireless_fired_generation() == generation)
		return;
	if (__atomic_exchange_n(&fb_exit_wireless_armed_gen_shared,
	                        generation, __ATOMIC_ACQ_REL) != generation)
		fprintf(stderr,
		        "    freebattle session: exit generation=%d arm entri "
		        "menu asli sesudah scene12 tanpa panel auto-open (redirect 15->12 "
		        "mendarat Dojo, bukan Nirkabel; pause-abort sama, misi "
		        "manual tidak terpengaruh)\n", generation);
}
static inline void fb_exit_wireless_cancel(const char *why) {
	const int generation = __atomic_exchange_n(
		&fb_exit_wireless_armed_gen_shared, 0, __ATOMIC_ACQ_REL);
	if (generation > 0)
		fprintf(stderr,
		        "    freebattle session: exit generation=%d arm entri "
		        "Nirkabel dibatalkan (%s)\n",
		        generation, why ? why : "unknown");
}
/* Popup "Koneksi terputus" sesudah exit FB (log vc233 12.19,
 * vc234): pane Nirkabel dipaksa tampil (wireless-return
 * byte8f4c) padahal sesi adhoc/RUDP guest sudah di-terminate
 * sejak Mulai, jadi guest benar menurut state-nya menganggap
 * koneksi putus. Selama mendarat pane3 sesudah exit FB saja,
 * sceNetCtlAdhocGetState dilaporkan CONNECTED (3, nilai yang
 * sama dengan Inet di net.c); di luar jendela itu jawaban
 * offline asli (DISCONNECTED 0) tidak berubah. Jendela dibuka
 * saat exit benar-benar mendarat scene12 (fb_exit_wireless_
 * note_scene fired) dan ditutup saat panel dibuka manual
 * (repatch_wireless_cpu_signal), scene pindah dari Dojo, atau
 * Mulai baru. Misi manual tidak pernah meng-arm. Mekanisme
 * popup persis belum terbukti (satu-satunya caller
 * AdhocGetState fn_81213b6c dari update battle network);
 * log arm/clear + query pertama membuktikan engage-nya di
 * log HP berikutnya, popup hilang/tidak yang memutuskan. */
static inline int fb_adhoc_connected_generation(void) {
	return __atomic_load_n(&fb_adhoc_connected_gen_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_adhoc_connected_active(void) {
	return fb_adhoc_connected_generation() > 0;
}
static inline void fb_adhoc_connected_arm(int generation) {
	if (generation <= 0) return;
	if (__atomic_exchange_n(&fb_adhoc_connected_gen_shared,
	                        generation, __ATOMIC_ACQ_REL) != generation)
		fprintf(stderr,
		        "    freebattle session: exit generation=%d adhoc CONNECTED selama mendarat pane Nirkabel (popup koneksi vc234; tutup saat panel dibuka/scene pindah/Mulai baru)\n",
		        generation);
}
static inline void fb_adhoc_connected_clear(const char *why) {
	const int generation = __atomic_exchange_n(
		&fb_adhoc_connected_gen_shared, 0, __ATOMIC_ACQ_REL);
	if (generation > 0)
		fprintf(stderr,
		        "    freebattle session: exit generation=%d adhoc CONNECTED selesai (%s), AdhocGetState kembali DISCONNECTED asli\n",
		        generation, why ? why : "unknown");
}
/* Dipanggil tiap begin-frame lewat fb_shortcut_note_scene (watchdog
 * pack memanggilnya sebelum early-return sesi tidak aktif, jadi
 * tembakan sesudah sesi mati di redirect tetap jalan tanpa edit
 * pack). Mengembalikan generasi yang ditembak, atau 0. */
static inline int fb_exit_wireless_note_scene(int current, int next) {
	(void)next;
	const int generation = fb_exit_wireless_armed_generation();
	if (generation <= 0) return 0;
	if (current == FB_SESSION_SCENE_BATTLE) return 0; /* transisi keluar belum mendarat */
	if (current != FB_SESSION_SCENE_DOJO) {
		if (current >= 0)
			fb_exit_wireless_cancel("scene menyimpang sebelum Dojo");
		return 0;
	}
	int expected = generation;
	if (!__atomic_compare_exchange_n(&fb_exit_wireless_armed_gen_shared,
	                                 &expected, 0, 0,
	                                 __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return 0;   /* sudah ditembak/dibatalkan thread lain: sekali saja */
	__atomic_store_n(&fb_exit_wireless_fired_gen_shared, generation,
	                 __ATOMIC_RELEASE);
	fb_adhoc_connected_arm(generation); /* vc234 popup koneksi */
	/* vc219 akar auto-open/stall/crash panel kedua: sinyal
	 * sintetis di frame pertama scene12 membuka panel sebelum
	 * pengguna memilih Nirkabel dan sebelum task Dojo update
	 * berjalan (log T820 dojo-update berhenti di 6176, Mulai
	 * gen2 tidak pernah START; T612 call-to-0 lr8106ae1b).
	 * Standing direction Nelliel: exit mendarat menu asli,
	 * panel HANYA bila dia memilih Nirkabel lagi (guest
	 * sceNetCheckDialogInit mode1 -> sinyal, jalur manual
	 * gen1 terbukti state6). Di sini nol sinyal. */
	fprintf(stderr,
	        "    freebattle session: exit generation=%d scene12 Dojo "
	        "tercapai -> menu Nirkabel asli, panel TIDAK auto-open "
	        "(nol sinyal sintetis; panel hanya bila Nirkabel dipilih "
	        "lagi manual, vc219-fix)\n", generation);
	return generation;
}
/* Pending-exit (log vc222/vc226 2026-12-22): redirect normal,
 * fb-end parent-state4/mode6 dan redirect semuanya menulis
 * next=12 selagi current masih 11, lalu kode lama langsung
 * END/restore guest sebelum scene manager mengonsumsi
 * transisi. Itu melepas draw-block Dojo, gate sesi, dan
 * mengubah selected/unit/equip selagi teardown battle +
 * init Dojo belum jalan; kedua log force-close call-to-0
 * sesudah mendarat scene12. Pola aman yang sudah terbukti
 * adalah pause-abort: sesi tetap aktif sampai current
 * benar-benar 12. Pending-exit menyatukan semua jalur ke
 * pola itu: arm hanya menulis next + arm Nirkabel, sesi
 * tetap aktif (panel tetap
 * tertutup, gate descriptor/overlay/cheat tetap seperti
 * battle, selected/unit/equip tetap nilai sesi), dan
 * END/restore sebenarnya baru jalan saat mendarat.
 * Timeout 1800 begin-frame current=11 (sama
 * FB_SESSION_ABORT_HELD_LIMIT) mencegah sesi bocor ke misi
 * manual bila transisi tidak pernah dikonsumsi. */
enum {
	FB_EXIT_PENDING_NONE = 0,
	FB_EXIT_PENDING_REDIRECT = 1, /* guest next=15 -> host 12 */
	FB_EXIT_PENDING_FBEND4 = 3,   /* fb-end parent state4 */
	FB_EXIT_PENDING_PAUSE = 4,    /* guest antre next=12 sendiri */
	FB_EXIT_PENDING_FBEND_MODE6 = 5 /* fb-end mode6 akhir macet vc227 */
};
enum {
	FB_EXIT_COMPLETE_NONE = 0,
	FB_EXIT_COMPLETE_LANDED12 = 1,
	FB_EXIT_COMPLETE_DIVERTED = 2, /* current selain 11/12 */
	FB_EXIT_COMPLETE_TIMEOUT = 3   /* current=11 terlalu lama */
};
#define FB_EXIT_PENDING_TIMEOUT_FRAMES 1800
/* Mendarat scene12: complete END/restore utama di hook
 * dojo-update (thread update, sebelum init fn_8117f394
 * membaca selected/equip), bukan watchdog begin-frame
 * (thread draw, balapan dengan init Dojo state0/1 --
 * log vc231 complete watchdog pending-frames=1 selagi
 * Dojo baru dibuat). Watchdog hanya fallback bila
 * dojo-update tidak jalan selama ini, anti sesi bocor. */
#define FB_EXIT_PENDING_LANDED_FALLBACK_FRAMES 180
static inline const char *fb_exit_pending_reason_name(int reason) {
	return reason == FB_EXIT_PENDING_REDIRECT ? "redirect" :
	       reason == FB_EXIT_PENDING_FBEND4 ? "fb-end-parent4" :
	       reason == FB_EXIT_PENDING_PAUSE ? "pause-abort" :
	       reason == FB_EXIT_PENDING_FBEND_MODE6 ? "fb-end-mode6" :
	                                          "unknown";
}
static inline int fb_exit_pending_generation(void) {
	return __atomic_load_n(&fb_exit_pending_gen_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_exit_pending(void) {
	return fb_session_active() &&
	       fb_exit_pending_generation() == fb_session_generation() &&
	       fb_exit_pending_generation() > 0;
}
static inline int fb_exit_pending_reason(void) {
	return fb_exit_pending()
		? __atomic_load_n(&fb_exit_pending_reason_shared,
		                  __ATOMIC_ACQUIRE)
		: FB_EXIT_PENDING_NONE;
}
static inline int fb_exit_pending_frames(void) {
	return fb_exit_pending()
		? __atomic_load_n(&fb_exit_pending_frames_shared,
		                  __ATOMIC_ACQUIRE)
		: 0;
}
static inline int fb_exit_pending_landed_frames(void) {
	return fb_exit_pending()
		? __atomic_load_n(&fb_exit_pending_landed_frames_shared,
		                  __ATOMIC_ACQUIRE)
		: 0;
}
/* 1 hanya arm pertama generasi aktif; arm ulang generasi
 * sama diam (next=12 sudah terantre, jangan reset hitungan
 * timeout). Pemanggil menulis next=12 + fb_exit_wireless_arm
 * sebelum/sesudah arm ini; END/restore TIDAK di sini. */
static inline int fb_exit_pending_arm(int reason) {
	if (!fb_session_active()) return 0;
	const int generation = fb_session_generation();
	if (generation <= 0) return 0;
	int expected = __atomic_load_n(&fb_exit_pending_gen_shared,
	                               __ATOMIC_ACQUIRE);
	if (expected == generation) return 0;
	__atomic_store_n(&fb_exit_pending_reason_shared, reason,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_exit_pending_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_exit_pending_landed_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	if (!__atomic_compare_exchange_n(&fb_exit_pending_gen_shared,
	                                 &expected, generation, 0,
	                                 __ATOMIC_ACQ_REL,
	                                 __ATOMIC_ACQUIRE))
		return 0;
	fprintf(stderr,
	        "    freebattle session: exit pending generation=%d reason=%s current=11 next=12, END/restore ditunda sampai guest mendarat scene12 (sesi tetap aktif: draw Dojo tetap diblokir, panel tertutup, selected/unit/equip belum direstore; anti force-close vc222/vc226)\n",
	        generation, fb_exit_pending_reason_name(reason));
	return 1;
}
static inline void fb_exit_pending_cancel(const char *why) {
	const int generation = __atomic_exchange_n(
		&fb_exit_pending_gen_shared, 0, __ATOMIC_ACQ_REL);
	if (generation > 0)
		fprintf(stderr,
		        "    freebattle session: exit pending generation=%d dibatalkan (%s)\n",
		        generation, why ? why : "unknown");
	__atomic_store_n(&fb_exit_pending_reason_shared,
	                 FB_EXIT_PENDING_NONE, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_exit_pending_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_exit_pending_landed_frames_shared, 0,
	                 __ATOMIC_RELAXED);
}
/* Tick begin-frame selagi pending. Mengembalikan
 * FB_EXIT_COMPLETE_* tepat sekali: pemanggil menjalankan
 * END/restore sebenarnya (urutan lama tidak diubah).
 * current=12 mendarat tetapi complete ditunda ke hook
 * dojo-update thread update (sebelum init Dojo membaca
 * selected/equip); watchdog hanya fallback sesudah
 * FB_EXIT_PENDING_LANDED_FALLBACK_FRAMES. Selama next=12
 * masih terantre, current lain (termasuk scene15 yang
 * telanjur dibuat karena balapan redirect vc230) ditunggu
 * sampai Dojo, bukan END/restore di scene hasil; timeout
 * yang sama mencegah sesi bocor bila antrean tidak
 * dikonsumsi. Menyimpang tanpa next=12 tetap complete
 * diverted. Pending basi dibersihkan diam. */
static inline int fb_exit_pending_tick(int current, int next) {
	const int generation = fb_exit_pending_generation();
	if (generation <= 0) return FB_EXIT_COMPLETE_NONE;
	if (!fb_session_active() ||
	    generation != fb_session_generation()) {
		__atomic_store_n(&fb_exit_pending_gen_shared, 0,
		                 __ATOMIC_RELEASE);
		return FB_EXIT_COMPLETE_NONE;
	}
	if (current == FB_SESSION_SCENE_DOJO) {
		const int landed = __atomic_add_fetch(
			&fb_exit_pending_landed_frames_shared, 1,
			__ATOMIC_ACQ_REL);
		return landed >= FB_EXIT_PENDING_LANDED_FALLBACK_FRAMES
			? FB_EXIT_COMPLETE_LANDED12
			: FB_EXIT_COMPLETE_NONE;
	}
	if (current == FB_SESSION_SCENE_BATTLE ||
	    next == FB_SESSION_SCENE_DOJO) {
		const int frames = __atomic_add_fetch(
			&fb_exit_pending_frames_shared, 1,
			__ATOMIC_ACQ_REL);
		return frames >= FB_EXIT_PENDING_TIMEOUT_FRAMES
			? FB_EXIT_COMPLETE_TIMEOUT
			: FB_EXIT_COMPLETE_NONE;
	}
	if (current >= 0) return FB_EXIT_COMPLETE_DIVERTED;
	return FB_EXIT_COMPLETE_NONE;
}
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

/* Ayame pl28 siap (repatch.h weak-shared): 1 hanya registrasi
 * atomik 20/20 + anim397 sukses. Weak-undefined di test tanpa
 * repatch.h = alamat NULL, dicek sebelum dibaca. */
__attribute__((weak)) extern int repatch_dlc_ayame_ready_shared;
__attribute__((weak)) extern int repatch_dlc_ryofu_ready_shared;
__attribute__((weak)) extern int repatch_dlc_sonsaku_ready_shared;
__attribute__((weak)) extern int repatch_dlc_ayane29_ready_shared;
__attribute__((weak)) extern int repatch_dlc_rin_ready_shared;
__attribute__((weak)) extern int repatch_dlc_daidoji_ready_shared;
__attribute__((weak)) extern int repatch_dlc_kanu_ready_shared;
__attribute__((weak)) extern int repatch_dlc_naraku_ready_shared;
__attribute__((weak)) extern int repatch_dlc_kagura_ready_shared;
static inline int fb_ayame_ready(void) {
	return &repatch_dlc_ayame_ready_shared &&
	       __atomic_load_n(&repatch_dlc_ayame_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_ryofu_ready(void) {
	return &repatch_dlc_ryofu_ready_shared &&
	       __atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_sonsaku_ready(void) {
	return &repatch_dlc_sonsaku_ready_shared &&
	       __atomic_load_n(&repatch_dlc_sonsaku_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
/* ayane29: jangan tertukar fb_ayame_ready (Ayame pl28) */
static inline int fb_ayane29_ready(void) {
	return &repatch_dlc_ayane29_ready_shared &&
	       __atomic_load_n(&repatch_dlc_ayane29_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_rin_ready(void) {
	return &repatch_dlc_rin_ready_shared &&
	       __atomic_load_n(&repatch_dlc_rin_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_daidoji_ready(void) {
	return &repatch_dlc_daidoji_ready_shared &&
	       __atomic_load_n(&repatch_dlc_daidoji_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_kanu_ready(void) {
	return &repatch_dlc_kanu_ready_shared &&
	       __atomic_load_n(&repatch_dlc_kanu_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_naraku_ready(void) {
	return &repatch_dlc_naraku_ready_shared &&
	       __atomic_load_n(&repatch_dlc_naraku_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline int fb_kagura_ready(void) {
	return &repatch_dlc_kagura_ready_shared &&
	       __atomic_load_n(&repatch_dlc_kagura_ready_shared,
	                       __ATOMIC_ACQUIRE);
}
/* v171 roster: 0..24 + Sayuri pl27 eksperimen terkunci _00
 * (data inti lengkap di base Chunk00). Karakter DLC
 * Daidoji pl25/Rin pl26/Ayame pl28/Ayane pl29/Sonsaku
 * pl30/Ryofu pl31/Kan'u pl32/Naraku pl33/True Kagura pl34
 * terkunci _00 hanya bila flag siap masing-masing (toggle
 * DLC ON + registrasi atomik; Naraku/Kagura 24/24 termasuk
 * gate hr/FreeCos); OFF/gagal = ditolak persis base. Equip
 * Frantic khusus Ayame di bawah tidak disalin ke Rin/
 * Daidoji (f2 file absen) / Sonsaku/Ayane/Kan'u (tanpa
 * Tenshin); equip Naraku/Kagura sempit di bawah Ayame. */
static inline int fb_session_char_ok(int id) {
	return (id >= 0 && id <= 24) || id == 27 ||
	       (id == 28 && fb_ayame_ready()) ||
	       (id == 31 && fb_ryofu_ready()) ||
	       (id == 30 && fb_sonsaku_ready()) ||
	       (id == 29 && fb_ayane29_ready()) ||
	       (id == 26 && fb_rin_ready()) ||
	       (id == 25 && fb_daidoji_ready()) ||
	       (id == 32 && fb_kanu_ready()) ||
	       (id == 33 && fb_naraku_ready()) ||
	       (id == 34 && fb_kagura_ready());
}

/* Ayame Frantic (vc208): cosinfo sintesis sudah f2/f3=124/124,
 * tetapi record equip save lama tetap placeholder base 6/6.
 * f2/f3 adalah master underwear normal/transform; part set
 * Frantic dibangun dari record equip itu, bukan dari cosinfo
 * saja. Sinkronkan hanya record pl28 di RAM guest selama sesi
 * Free Battle pemain Ayame, snapshot/restore di hooks.c, dan
 * jangan pernah menulis save utama. Enemy-only tidak disentuh:
 * Frantic adalah aksi pemain dan record yang sama tidak boleh
 * diubah hanya karena Ayame jadi musuh. Mirror tetap satu plan
 * karena pemain dan musuh membaca satu record pl28 bersama. */
#define FB_AYAME_EQUIP_PATCH_PLAYER 1
static inline int fb_ayame_equip_plan(int player, int enemy,
                                      int ayame_ready) {
	(void)enemy;
	return ayame_ready && player == 28
		? FB_AYAME_EQUIP_PATCH_PLAYER : 0;
}
/* Keputusan field murni: 1=patch 6/6->124/124, 0=sudah 124/124,
 * -1=skip fail-closed. Guard sama sempitnya dengan sintesis
 * cosinfo repatch.h: header save terbukti, f0/f1 persis 1/69,
 * f2/f3 hanya placeholder base atau nilai patch. Kustomisasi
 * pengguna di luar itu tidak ditimpa. */
static inline int fb_ayame_equip_field_action(uint32_t header,
                                              int32_t f0, int32_t f1,
                                              int32_t f2, int32_t f3) {
	if (header != 0x00010006u || f0 != 1 || f1 != 69) return -1;
	if (f2 == 6 && f3 == 6) return 1;
	if (f2 == 124 && f3 == 124) return 0;
	return -1;
}
static inline int fb_ayame_equip_armed_generation(void) {
	return __atomic_load_n(&fb_ayame_equip_armed_gen_shared,
	                       __ATOMIC_ACQUIRE);
}
static inline void fb_ayame_equip_arm_generation(int generation) {
	__atomic_store_n(&fb_ayame_equip_armed_gen_shared, generation,
	                 __ATOMIC_RELEASE);
}
static inline void fb_ayame_equip_disarm_generation(void) {
	__atomic_store_n(&fb_ayame_equip_armed_gen_shared, 0,
	                 __ATOMIC_RELEASE);
}

/* Naraku pl33 / True Kagura pl34 equip sesi (2026-12-21,
 * koreksi normal/Tenshin 2026-12-22): part builder guest
 * fn_8107b274 menulis slot kostum normal dari equip f0
 * dan transform/Tenshin dari f1, file id H =
 * 973 + (master % 174) + (master / 174) * 348 (L +174).
 * Jadi master24 = Uniform27_00 "Punk Outfit" (patch
 * Chunk28 unicos27_00, slot base Chunk00 dummy
 * ninjacos08_00 wajib override-replace di repatch.h),
 * master25 = Uniform28_00 "Kagura's Dress" (patch
 * Chunk28 unicos28_00, slot base Chunk16 placeholder;
 * terdaftar lewat allowlist Ayame + gate Kagura di
 * repatch.h, kategori Ayame tidak dipindah), master164
 * = FreeCos90 "Naraku's Hood (Up)", 166 = FreeCos92
 * "True Kagura Dress"; 165/167 FreeCos91/93 pasangan
 * katalog, bukan f0/f1 cosinfo. Sync lama f0=f1=master
 * transform membuat slot normal berisi kostum Ninja:
 * spawn visual Ninja walau state internal normal
 * (laporan Nelliel vc213). Bukti lokal save asli: save
 * era base header 0x00010006 record pl33/pl34 persis
 * placeholder 0/0/0/0; save era patch header 0x00010015
 * record persis cosinfo patch 24/164/122/122 resp.
 * 25/166/123/123.
 * Keputusan murni per karakter yang ikut sesi (pemain ATAU
 * musuh, mirror satu record bersama; keduanya bisa ikut
 * sekaligus pemain vs musuh). vc214 HP masih spawn Ninja:
 * pola persis vc214 terlalu sempit untuk record realistis
 * (style kustom dressing 164/164/6/6, validator reset f0
 * saja 0/164, varian _01 master transform 338, header
 * lain) -- ditolak Mulai atau lolos guard dressing.
 * Aturan signature (sama dlc_dressing_nk_equip_guard):
 *  1 SYNC: f0 master transform NK/variannya (tidak bisa
 *    dipilih pengguna, enumerasi FreeCos90-93 ditahan),
 *    placeholder f0=0+f1 0/master, f1=0+f0 normal, atau
 *    sentinel 868 di f0 dan/atau f1 (log vc214 header
 *    0x00010006: NK 868/868/122/122 hair85 ditolak
 *    vc214; semua DLC f1=868 + Tenshin f0=868, style
 *    slot sentinel 122 = signature default belum
 *    di-equip; builder fn_8107b274 membaca 868 =
 *    varian4 master172 -> FreeCos98_04 bikini)
 *    -> f0 normal 24/25, f1 master bila kosong/sentinel,
 *    style master/placeholder0/sentinel122 -> 122/123;
 *    style+f1 kustom (Wedding146) utuh. Header
 *    base/patch saja (header lain: guard
 *    part loader transien yang menangani, sesi lanjut).
 *    Perluasan vc218 (log T820 gen2 Kagura read-only
 *    0/144/0/0 sesudah ganti baju Pasca di dressing,
 *    spawn Pasca langsung/T-pose/kamera bug; dressing
 *    buka lagi langsung mode Ninja): guest dressing
 *    Pasca hanya menulis f1, f0/f2/f3 tidak pernah
 *    ditulis, jadi f0=0 placeholder apa pun f1 sah
 *    (kustom 144/Wedding146 dipertahankan persis, bukan
 *    ditimpa master) dan f1=0 transform kosong apa pun
 *    f0 sah; style kosong 0 -> 122/123. Snapshot sesi
 *    restore record asli persis (0/144/0/0) saat exit,
 *    save utama tidak ditulis; guard part loader
 *    transien yang sama menutup dressing reopen (Pra
 *    Uniform, Pasca f1 pilihan), story/dojo, header
 *    lain.
 *    Snapshot/restore sesi di hooks.c, save utama utuh.
 *  0 READONLY: record patch/kustom/header lain -> nol
 *    tulis, sesi lanjut spawn kostum pilihan pengguna.
 * -1 REJECT: bukan pl33/pl34 saja (internal). NK dipilih
 *    tetapi tidak siap ditolak+log di hooks.c, bukan
 *    diam-diam spawn Ninja.
 * Ayame behavior tidak diubah oleh blok ini. */
#define FB_NK_EQUIP_REJECT (-1)
#define FB_NK_EQUIP_READONLY 0
#define FB_NK_EQUIP_SYNC 1
static inline int fb_nk_equip_master(int pl) {
	return pl == 33 ? 164 : pl == 34 ? 166 : 0;
}
static inline int fb_nk_equip_normal(int pl) {
	return pl == 33 ? 24 : pl == 34 ? 25 : 0;
}
/* Style daleman f2/f3 patch Naraku122/Kagura123. Sync
 * placeholder menulis ini, BUKAN master164/166: part
 * loader base Swim=2913+style/3033+style overflow ke
 * CAT aksesori untuk style>119 (daleman bawah hilang),
 * guard part loader memetakan 122->2/123->3 badan sama
 * dengan Bura (style%20). Record patch persis sudah
 * 122/123; record sync lama di-SYNC ulang ke tuple
 * patch (f0 normal), bukan read-only. */
static inline int fb_nk_equip_style(int pl) {
	return pl == 33 ? 122 : pl == 34 ? 123 : 0;
}
static inline int fb_nk_equip_plan(int player, int enemy, int pl,
                                   int ready) {
	return ready && fb_nk_equip_master(pl) &&
	       (player == pl || enemy == pl);
}
/* Tuple sesi hasil normalisasi signature di atas. out =
 * f0/f1/f2/f3 selama sesi; return aksi. Kustom utuh =
 * out sama persis masukan + READONLY. */
static inline int fb_nk_equip_target(int pl, uint32_t header,
                                     int32_t f0, int32_t f1,
                                     int32_t f2, int32_t f3,
                                     int32_t out[4]) {
	const int master = fb_nk_equip_master(pl);
	out[0] = f0; out[1] = f1; out[2] = f2; out[3] = f3;
	if (!master) return FB_NK_EQUIP_REJECT;
	if (header != 0x00010006u && header != 0x00010015u)
		return FB_NK_EQUIP_READONLY;
	const int f0_transform = f0 >= 0 && f0 % 174 == master;
	/* f0 belum pernah ditulis guest dressing Pasca
	 * (hanya f1 yang ditulis, vc218 0/144/0/0):
	 * placeholder apa pun f1 sah, f1 kustom utuh. */
	const int f0_placeholder = f0 == 0 && f1 >= 0;
	/* f1 transform belum ditulis, f0 sah apa pun. */
	const int f1_missing = f1 == 0 && f0 > 0;
	const int f0_sentinel = f0 == 868;
	const int f1_sentinel = f1 == 868;
	if (!f0_transform && !f0_placeholder && !f1_missing &&
	    !f0_sentinel && !f1_sentinel)
		return FB_NK_EQUIP_READONLY;
	if (f0_transform || f0_placeholder || f0_sentinel)
		out[0] = fb_nk_equip_normal(pl);
	if (f1 == 0 || f1_sentinel) out[1] = master;
	for (int i = 0; i < 2; i++)
		if (out[2 + i] == master ||
		    (f0_placeholder && out[2 + i] == 0) ||
		    (i == 1 && f1_missing && out[2 + i] == 0) ||
		    ((i == 0 ? f0_sentinel : f1_sentinel) &&
		     (out[2 + i] == 122 || out[2 + i] == 0)))
			out[2 + i] = fb_nk_equip_style(pl);
	return FB_NK_EQUIP_SYNC;
}
static inline int fb_nk_equip_field_action(int pl, uint32_t header,
                                           int32_t f0, int32_t f1,
                                           int32_t f2, int32_t f3) {
	int32_t out[4];
	return fb_nk_equip_target(pl, header, f0, f1, f2, f3, out);
}
/* Rambut equip +0x10/+0x14/+0x18 (vc213 botak): placeholder
 * save base -1/-1/-1 tidak pernah diisi validator/template,
 * part builder menulis id rambut -1 sehingga hr85/hr86
 * tidak terserve walau FreeCos90/92 terserve. Template
 * cosinfo patch = 85/85/-1 resp. 86/86/-1. Keputusan sesi
 * terpisah dari f0-f3 (record patch/sudah master pun bisa
 * rambutnya placeholder):
 *  1 SYNC: -1/-1/-1 -> hr/hr/-1 selama sesi, snapshot/
 *    restore bersama f0-f3 di hooks.c, save utama utuh.
 *  0 READONLY: sudah hr/hr/-1 atau rambut kustom lain
 *    (validator load sudah memastikan owned/valid atau
 *    template; pilihan dressing pengguna tidak ditimpa).
 * -1 REJECT: bukan pl33/pl34. Guard part loader dressing
 * (dlc_dressing_hair_guard) memakai aturan placeholder
 * yang sama untuk konteks di luar sesi Free Battle. */
static inline int fb_nk_equip_hair(int pl) {
	return pl == 33 ? 85 : pl == 34 ? 86 : 0;
}
static inline int fb_nk_equip_hair_action(int pl, int32_t h0,
                                          int32_t h1, int32_t h2) {
	if (!fb_nk_equip_hair(pl)) return FB_NK_EQUIP_REJECT;
	if (h0 == -1 && h1 == -1 && h2 == -1)
		return FB_NK_EQUIP_SYNC;
	return FB_NK_EQUIP_READONLY;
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
	__atomic_store_n(&fb_session_player_descriptor_done_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_seen_battle_shared, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_abort_held_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_session_pending_off_shared, 0,
	                 __ATOMIC_RELAXED);
	/* Mulai baru menggantikan arm exit generasi lama yang belum
	 * mendarat scene12: entri Nirkabel tidak boleh menembak di
	 * tengah sesi/misi berikutnya. */
	fb_exit_wireless_cancel("Mulai baru");
	fb_exit_pending_cancel("Mulai baru");
	fb_adhoc_connected_clear("Mulai baru");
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
	__atomic_store_n(&fb_dojo_transition_gen_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_pending_gen_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_pending_reason_shared,
	                 FB_EXIT_PENDING_NONE, __ATOMIC_RELAXED);
	__atomic_store_n(&fb_exit_pending_frames_shared, 0,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&fb_exit_pending_landed_frames_shared, 0,
	                 __ATOMIC_RELAXED);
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
	__atomic_store_n(&fb_session_player_descriptor_done_shared, 0,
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
	/* Pending-exit: END/restore hanya lewat completion
	 * fb_exit_pending_tick di watchdog/dojo-update, bukan
	 * jalur scene ini, supaya urutan mendarat terbaca log. */
	if (fb_exit_pending()) return 0;
	if (current == FB_SESSION_SCENE_BATTLE) {
		__atomic_store_n(&fb_session_seen_battle_shared, 1, __ATOMIC_RELEASE);
		return 0;
	}
	if (current < 0) return 0;
	if (__atomic_load_n(&fb_session_seen_battle_shared, __ATOMIC_ACQUIRE)) {
		/* Exit yang mendarat scene12 tanpa redirect teramati
		 * (pause-abort next=-1 lalu current melompat 12) tetap
		 * entri Nirkabel sekali; mendarat scene15/result tidak
		 * di-arm (alur manual tidak di-hijack belakangan). */
		if (current == FB_SESSION_SCENE_DOJO) fb_exit_wireless_arm();
		return 1;
	}
	return current != FB_SESSION_SCENE_DOJO;
}

/* Battle exit redirect (v155): win or lose, a Free Battle session must
 * return straight to Dojo, skipping mission-select scene15 where
 * result/EXP/save and Girl's Heart flow advance run.  The caller
 * observes current=battle,next=mission-select before scene15 is made
 * and rewrites next to Dojo.  Manual missions (no session) and a start
 * that never reached battle are never redirected.  Returns the scene
 * to write, or -1 when next must be left alone.
 * Scene12 saja mendarat Dojo, bukan Nirkabel: redirect ini juga
 * meng-arm entri Nirkabel asli sekali per generasi, ditembak
 * fb_exit_wireless_note_scene pada frame pertama current=12. */
static inline int fb_session_exit_redirect(int current, int next);

/* Intercept sinkron scene manager guest fn_8101661e
 * (log vc230 2026-12-23): redirect polling begin-frame
 * kalah balapan 1 ms dari manager. Guest menyelesaikan
 * mode6 sub8 sendiri, mengantre next=15, watchdog menulis
 * next=12, tetapi manager sudah membuat scene15; pending
 * lalu END di current15 dan Dojo dibuat sesudahnya,
 * sehingga UI hasil/mission-select menimpa menu.
 * Keputusan ini dipakai di entry manager sebelum guest
 * membaca next: exit Free Battle dari current11 selalu
 * diarahkan/ditegakkan ke Dojo sebelum scene tujuan
 * dibuat. Cleanup battle sudah selesai saat next diantre,
 * jadi teardown parent tidak dipotong. Manual tanpa sesi,
 * belum battle, next=-1/11 tidak disentuh. */
enum {
	FB_EXIT_INTERCEPT_NONE = 0,
	FB_EXIT_INTERCEPT_PAUSE_ARM = 1, /* guest next=12 sendiri */
	FB_EXIT_INTERCEPT_REDIRECT = 2,  /* next lain -> 12 + arm */
	FB_EXIT_INTERCEPT_ENFORCE12 = 3  /* pending, guest timpa next */
};
static inline int fb_session_exit_intercept_decide(
        int session_active, int seen_battle, int pending,
        int current, int next) {
	/* Hanya current11: enforce di current15/menu lain
	 * (celah vc231, peringatan audit guest-dispatcher)
	 * mengantre Dojo kedua di atas scene yang telanjur
	 * dibuat dan menahan sesi di menu manual. Pending
	 * yang menyimpang diselesaikan tick DIVERTED. */
	if (!session_active || !seen_battle ||
	    current != FB_SESSION_SCENE_BATTLE)
		return FB_EXIT_INTERCEPT_NONE;
	if (next == FB_SESSION_SCENE_DOJO)
		return !pending ? FB_EXIT_INTERCEPT_PAUSE_ARM
		                : FB_EXIT_INTERCEPT_NONE;
	if (next < 0 || next == FB_SESSION_SCENE_BATTLE)
		return FB_EXIT_INTERCEPT_NONE;
	return pending ? FB_EXIT_INTERCEPT_ENFORCE12
	               : FB_EXIT_INTERCEPT_REDIRECT;
}
/* Mode entri Dojo fn_8117f394 (this+0x30 = indeks pane):
 * wireless_return (byte8f4c) -> 3 pane Nirkabel; tanpa
 * misi tersedia -> 0; pause_return (byte8fe7) atau
 * prev=15 -> return_mode 1/2 -> 2, selain itu -> 1;
 * selain itu (title prev9, exit FB vc231 prev11 byte
 * 0/0) -> 0 menu utama. has_mission = fn_81080046(0,5). */
static inline int fb_dojo_entry_mode(int wireless_return,
                                     int has_mission,
                                     int pause_return,
                                     int prev_scene,
                                     int return_mode) {
	if (wireless_return) return 3;
	if (!has_mission) return 0;
	if (!pause_return &&
	    prev_scene != FB_SESSION_SCENE_MISSION_SELECT)
		return 0;
	return return_mode == 1 || return_mode == 2 ? 2 : 1;
}
static inline int fb_session_exit_redirect(int current, int next) {
	const int action = fb_session_exit_intercept_decide(
		fb_session_active(),
		__atomic_load_n(&fb_session_seen_battle_shared,
		                __ATOMIC_ACQUIRE),
		fb_exit_pending(), current, next);
	if (action == FB_EXIT_INTERCEPT_PAUSE_ARM) {
		fb_exit_wireless_arm();
		return -1;
	}
	if (action == FB_EXIT_INTERCEPT_REDIRECT) {
		fb_exit_wireless_arm();
		return FB_SESSION_SCENE_DOJO;
	}
	return -1;
}

/* ---- leave Dojo guest utuh (cara benar, ganti tambalan vc215+) ----
 * Akar header nempel: hook Mulai melewati update Dojo asli
 * fn_8117f65c state6, jadi leave guest fn_8117eda0 tidak pernah
 * jalan; dispatcher menghapus task tetapi pane/header tetap
 * terdaftar dan global UI B tetap menunjuk subobjek Dojo lama.
 * Tambalan vc216-vc224 (delay scene11 3/30 frame, cleanup pane
 * manual 10/10 + A/B/C, restore global B ke objek yang sudah
 * di-cleanup, blokir draw fa96/fa4a, scene+aux/intermediate
 * clear kuota batch) semuanya engage di log tetapi header tetap
 * nempel vc218-vc227 dan clear dini menghapus gerbang loading
 * persisten (vc222/vc224/vc227) -- dihapus total 2026-12-22
 * arahan Nelliel.
 * Pengganti: Mulai state6 memanggil fn_8117eda0 UTUH persis
 * leave normal guest (10 pane vtable[3] + cleanup A/B/C +
 * suara/next-scene pilihan guest), sekali per generasi, sebelum
 * SetData sintetis; sesudah SetData/prep/flow-skip host menulis
 * next=11 langsung (menimpa next pilihan leave) lalu
 * fn_81228bb2 + return=3. Global UI B TIDAK dipulihkan: leave
 * guest meng-null-kannya dan init battle fn_8106bd88 mendaftarkan
 * B baru; pembaca null dijaga alpha-guard fn_8106add4. Nol clear
 * host: gerbang loading persisten tidak disentuh. */
#define FB_DOJO_STATE_OFF 0x28u           /* state machine update */
#define FB_UI_GLOBAL_B_ADDR 0x8140d4b0u   /* singleton UI B: init fn_8106bd88 register, leave fn_8106bde4 null-kan */
/* Sekali per generasi: 1 hanya pemanggil pertama generasi aktif. */
static inline int fb_dojo_leave_take(int generation) {
	if (!fb_session_active() || generation <= 0 ||
	    generation != fb_session_generation())
		return 0;
	int expected = __atomic_load_n(&fb_dojo_leave_gen_shared,
	                               __ATOMIC_ACQUIRE);
	if (expected == generation) return 0;
	return __atomic_compare_exchange_n(&fb_dojo_leave_gen_shared,
	                                   &expected, generation, 0,
	                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
/* ---- transisi tutup Dojo guest state6->7->8 (header/gerbang) ----
 * Decode tabel tbh fn_8117f65c dari ELF (urutan state, bukan
 * urutan alamat switch recomp): state6=f716 menu interaktif
 * (pane vtable+0x18==1 -> fn_8117efa2 dest, return!=0 ->
 * state7), state7=f6da timer this+0x9d7d8 += dt sampai >=30
 * -> state8, state8=f966 leave fn_8117eda0 + fn_81228bb2
 * return hasil guest (3). Draw Dojo fa96 hanya state<=6 dan
 * fa4a hanya state3-6: selama state7 header/pane tidak lagi
 * digambar task Dojo dan transisi tutup common-UI berjalan
 * sebelum leave. Mulai lama memanggil leave+SetData+next=11+
 * return3 langsung dari state6, melewati dest pane-close
 * fn_8117efa2 (pane vtable+0x14, action pane+0xc: 5 -> bit1
 * this+0x9d4b0 -> leave menulis next=11) dan seluruh state7:
 * header tetap terdaftar/tergambar sesudah Mulai dan gerbang
 * loading tidak masuk (vc228 polosan, leave utuh+global-B->0
 * tetap gejala sama). Delay host sesudah leave vc216/vc217
 * tidak sama: task sudah terhapus, transisi tidak pernah jalan.
 * Cara guest: Mulai state6 set action pane aktif=5 lalu
 * fn_8117efa2 persis dest normal, state=7, timer=0; guest
 * update state7 jalan sendiri; hook state8 menjalankan
 * SetData/prep/flow-skip sintetis SEBELUM update guest state8,
 * lalu guest leave menulis next=11 + request + return3 sendiri.
 * Host tidak menulis next, tidak cleanup/clear/draw-block. */
#define FB_DOJO_DEST_FLAG_OFF 0x9d4b0u   /* word bit tujuan leave */
#define FB_DOJO_DEST_BIT_BATTLE 0x2u     /* bit1 -> next=11 */
#define FB_DOJO_ACTIVE_PANE_OFF 0x9c4e8u /* ptr pane aktif */
#define FB_DOJO_PANE_ACTION_OFF 0xcu     /* action dest efa2 */
#define FB_DOJO_ACTION_BATTLE 5          /* efa2 action5 -> bit1 */
#define FB_DOJO_TRANSITION_TIMER_OFF 0x9d7d8u /* float timer state7 */
#define FB_DOJO_STATE_MENU 6
#define FB_DOJO_STATE_TRANSITION 7
#define FB_DOJO_STATE_LEAVE 8
enum fb_dojo_transition_action {
	FB_DOJO_TRANSITION_NONE = 0,    /* bukan transisi sesi ini */
	FB_DOJO_TRANSITION_WAIT = 1,    /* state7: guest jalan sendiri */
	FB_DOJO_TRANSITION_SETDATA = 2, /* state8: SetData lalu leave guest */
};
static inline int fb_dojo_transition_decide(int dojo_state, int armed) {
	if (!armed) return FB_DOJO_TRANSITION_NONE;
	if (dojo_state == FB_DOJO_STATE_TRANSITION)
		return FB_DOJO_TRANSITION_WAIT;
	if (dojo_state == FB_DOJO_STATE_LEAVE)
		return FB_DOJO_TRANSITION_SETDATA;
	return FB_DOJO_TRANSITION_NONE;
}
static inline void fb_dojo_transition_arm(int generation) {
	__atomic_store_n(&fb_dojo_transition_gen_shared, generation,
	                 __ATOMIC_RELEASE);
}
static inline int fb_dojo_transition_armed(int generation) {
	return generation > 0 && fb_session_active() &&
	       generation == fb_session_generation() &&
	       __atomic_load_n(&fb_dojo_transition_gen_shared,
	                       __ATOMIC_ACQUIRE) == generation;
}
/* Sekali per generasi: 1 hanya pemanggil state8 pertama. */
static inline int fb_dojo_transition_take(int generation) {
	if (!fb_dojo_transition_armed(generation)) return 0;
	int expected = generation;
	return __atomic_compare_exchange_n(
		&fb_dojo_transition_gen_shared, &expected, 0, 0,
		__ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
/* Mulai hanya dikonsumsi saat Dojo state6 (menu siap): pending
 * di state<6 ditahan, update asli jalan sampai state6, bukan
 * start/leave setengah-init (crash T612 vc218 gen2 state1). */
static inline int fb_dojo_start_state_ready(int dojo_state) {
	return dojo_state == 6;
}
/* Panel Free Battle tidak boleh terbuka selagi sesi battle
 * aktif (panel bocor ingame): sinyal wireless hanya sah
 * dari menu Nirkabel manual di luar sesi. */
static inline int fb_panel_open_allowed(int session_active) {
	return !session_active;
}
/* Akhir battle guest (decode vc220): parent scene11
 * fn_8113aa18 state parent+0x24, mode sub+8
 * (sub=parent+0x28), substate sub+0x198978, flag
 * sub+0x1989a0. next=15 ditulis fn_8113a910 hanya dari
 * parent state4. HP asli cast+0x5f8/max+0x5f4; field
 * lama cast+0xa34 adalah gauge pakaian (Break full),
 * BUKAN HP -- watchdog lama bisa menembak hanya karena
 * pakaian habis. Trigger guest per state macet, gate
 * HP asli <=0 + state tidak berubah >=180 guest-frame,
 * sekali per signature state (gen+pstate+mode+substate;
 * trigger state lain sesudahnya tetap boleh -- sekali per
 * generasi lama membuat handshake/evbit/mode9-sub1 memakai
 * jatah lalu mode6/mode9-sub4 KO macet white, sim
 * audit-mesin-freebattle-20261223):
 * mode4 evbit0=0 -> set evbit (guest mode8->flow++
 * type6->mode9->next15->redirect host 12);
 * parent3/mode10sub2 flag0x10 tanpa 0x20 -> panggil
 * callback handshake fn_8113ac00;
 * mode9 sub1/sub4 -> majukan substate satu langkah;
 * parent4 macet -> diag saja, TIDAK tulis next: gate
 * fn_811b81d0/fn_8104f812 menahan cleanup fn_8113068c +
 * fn_8113a910 + return3, next12 paksa meninggalkan parent
 * hidup di scene12 lalu cleanup telat menulis next15 dari
 * scene12 (kelas bug vc225, terbukti sim). Pakaian<=0
 * HP>0 tidak pernah trigger.
 * Jalur kedua (log T820 fresh vc220 2026-12-22 18:12,
 * base saja tanpa mod/DLC/setting): evidence
 * ALIVE->UNKNOWN tanpa KO pernah terbaca -- cast hilang/
 * tidak sah sebelum HP asli<=0 sempat terlihat, white
 * screen scene11/next=-1 render jalan terus. Gate KO
 * persis tidak akan pernah tembak di jalur itu. Jadi
 * end_gate=FB_END_GATE_UNKNOWN_AFTER_ALIVE (hooks.c:
 * pernah ALIVE penuh generasi ini, lalu UNKNOWN/
 * ALIVE-PARTIAL berkelanjutan, ALIVE berkelanjutan
 * >=30 frame me-reset) boleh trigger state akhir yang
 * sama, tetapi stuck jauh lebih panjang 450 guest-frame
 * (15 dtk guest, sama tier KO-tanpa-quad) karena bukti
 * lebih lemah dari KO terbaca. UNKNOWN saja tanpa
 * parent state akhir tidak pernah trigger: Break full
 * tengah battle (evidence ALIVE) tidak dipotong. */
/* Layout parent/sub (akar white vc221/vc222/vc226, decode
 * generated fn_8113aa18/fn_8113abf0/fn_8113ac1e): subobjek
 * INLINE di parent+0x28, bukan pointer. State4 menghitung
 * r7=parent+0x28 lalu fn_81130ee6(parent+0x28,parent) +
 * fn_81130936(parent+0x28); kata pertama di parent+0x28
 * adalah vtable sub 0x813f3ef8 (entry pertamanya
 * 0x81130357). Kode vc221-vc222 salah membaca
 * RD32(RD32(parent+0x28))==0x813f3ef8, jadi capture
 * fb-end selalu gagal dan nol log capture/trigger di HP
 * walau hook terpasang; tick juga membaca field dari
 * alamat vtable, bukan subobjek. Helper murni ini
 * mengunci layout yang benar untuk test host. */
#define FB_BATTLE_PARENT_VTABLE 0x813f4004u
#define FB_BATTLE_SUB_VTABLE 0x813f3ef8u
#define FB_BATTLE_PARENT_STATE_OFF 0x24u
#define FB_BATTLE_SUB_OFF 0x28u
static inline uint32_t fb_battle_sub_addr(uint32_t parent) {
	return parent ? parent + FB_BATTLE_SUB_OFF : 0;
}
static inline int fb_battle_parent_capture_ok(
        uint32_t parent, uint32_t parent_vtable,
        uint32_t sub_vtable_word) {
	return parent != 0 &&
	       parent_vtable == FB_BATTLE_PARENT_VTABLE &&
	       sub_vtable_word == FB_BATTLE_SUB_VTABLE;
}
/* Registry objek UI fn_81205514 (force-close vc222/vc226
 * sesudah exit scene12): descriptor memilih id, getter
 * fn_8120a0b2/c8/d8 membaca tabel 0x81b25cf8 stride 32
 * field +0/+0xc/+0x10 sebagai objek, lalu guest memanggil
 * vtable[+8] (vc222 lr812056e9, objek 0x3f800000 = 1.0f,
 * slot kosong) dan fn_812002ec vtable[+0xc] dua objek
 * (vc226 lr81200303, slot kosong). Entri basi/sudah
 * dibersihkan cleanup pane tidak boleh sampai call-to-0:
 * getter yang objeknya tidak sah mengembalikan 0, jalur
 * yang guest sendiri sudah tangani (fn_81205514 beq
 * error-log untuk objek +0 null; fn_812002ec cek non-null
 * sebelum vtable[+0xc]). Objek sah = vtable di wilayah
 * data eboot + slot +8/+0xc thumb di wilayah kode eboot,
 * validasi yang sama dengan cleanup pane. Field +0x14
 * (fn_8120a0e8) scalar, tidak disentuh. */
#define FB_UI_REGISTRY_BASE 0x81b25cf8u
#define FB_UI_REGISTRY_STRIDE 32u
static inline uint32_t fb_ui_registry_entry_addr(int id,
                                                 uint32_t field_off) {
	return id < 0 ? 0
		: FB_UI_REGISTRY_BASE +
		  (uint32_t)id * FB_UI_REGISTRY_STRIDE + field_off;
}
static inline int fb_ui_registry_obj_ok(uint32_t obj, uint32_t vtable,
                                        uint32_t slot8,
                                        uint32_t slotc) {
	return obj != 0 &&
	       vtable >= 0x81300000u && vtable < 0x81410000u &&
	       (slot8 & 1u) != 0 &&
	       (slot8 & ~1u) >= 0x81000000u &&
	       (slot8 & ~1u) < 0x81300000u &&
	       (slotc & 1u) != 0 &&
	       (slotc & ~1u) >= 0x81000000u &&
	       (slotc & ~1u) < 0x81300000u;
}
/* Fn_81205850 (call-to-0 lr812058af vc227 sesudah exit):
 * vtable[+0x98] UI-manager, descriptor start desc+8 /
 * count desc+0xa, tabel this+0x44 stride12 idx entry+4,
 * slot this+0x300+idx*8={obj,arg}. Guest hanya cbz obj,
 * lalu (bila byte this+0x64) vtable[+0x9c] dan dispatch
 * type0/1/2 ke obj->vtable[+8]. Register append cap128
 * di this+0x700, jadi idx sah <128 dan, bila count slot
 * masuk akal, idx<count. Validasi slot8 saja (slot lain
 * tidak dipanggil fn ini), wilayah sama registry. */
static inline int fb_ui_slot_obj_ok(uint32_t obj, uint32_t vtable,
                                    uint32_t slot8) {
	return obj != 0 && (obj & 3u) == 0 &&
	       (vtable & 3u) == 0 &&
	       vtable >= 0x81300000u && vtable < 0x81410000u &&
	       (slot8 & 1u) != 0 &&
	       (slot8 & ~1u) >= 0x81000000u &&
	       (slot8 & ~1u) < 0x81300000u;
}
static inline int fb_ui_slot_idx_ok(int idx, int slot_count) {
	if (idx < 0 || idx >= 128) return 0;
	if (slot_count >= 1 && slot_count <= 128 &&
	    idx >= slot_count)
		return 0;
	return 1;
}
static inline int fb_ui_slot_dispatch_arg(int type, int i,
                                          uint32_t flag3c) {
	if (type == 0) return flag3c ? i : 0;
	if (type == 1) return 1;
	if (type == 2) return 2;
	return -1;
}
enum {
	FB_END_NONE = 0,
	FB_END_EVBIT0 = 1,
	FB_END_HANDSHAKE = 2,
	FB_END_MODE9_ADVANCE = 3,
	FB_END_PARENT4_WAIT = 4, /* diag saja: gate cleanup guest menahan, jangan tulis next */
	FB_END_MODE6_COMPLETE = 5,
	FB_END_MODE6_SET_FLAG = 6, /* pulihkan flag sekuens akhir guest sebelum mode6 */
	FB_END_MODE6_CLEAR_FREEZE = 7, /* clear byte beku cutin persis guest sub2 */
	FB_END_MODE6_POSE_COMPLETE = 8 /* pose sub6/sub7 selesai, tahan sub8 lalu pstate4 */
};
enum {
	FB_END_GATE_NONE = 0,    /* HP hidup / belum pernah ALIVE */
	FB_END_GATE_KO = 1,      /* HP asli<=0 terbaca */
	FB_END_GATE_UNKNOWN_AFTER_ALIVE = 2 /* ALIVE->UNKNOWN/PARTIAL */
};
#define FB_END_STUCK_FRAMES 180 /* 6 dtk guest sesudah HP<=0, Break sah tidak dipotong */
#define FB_END_MODE6_STUCK_FRAMES 60 /* vc227: mode6 sub3 macet sesudah KO, 1 dtk guest cukup membedakan fade sah */
#define FB_END_MODE6_POSE_HOLD_FRAMES 180 /* sub8 guest menunggu tombol; tahan pose 3 dtk guest lalu exit tanpa tombol */
#define FB_END_MODE6_FALLBACK_FRAMES 600 /* jaring anti-freeze sesudah animasi diberi 10 dtk guest per substate macet */
#define FB_END_UNKNOWN_STUCK_FRAMES 450 /* 15 dtk guest state akhir + UNKNOWN sesudah ALIVE, bukti lemah jadi lebih panjang */
/* Mode6 (fn_811322c8 sekuens akhir): flag global
 * [0x8199289c]&0x80000 memilih urutan guest normal
 * sub0 fade45 -> sub1 120f -> sub2 clear byte beku
 * cutin O+0x10ad -> sub3 antrean kosong -> talk akhir
 * (ActTalk sesi dilewati, return 0) -> sub6 pose action
 * 0x12 + kamera -> sub7 antrean kosong -> sub8 tunggu
 * tombol -> sub9 -> -1. Free Battle sintetis melewati
 * flow scene yang menyetel flag itu (log vc228 =0),
 * jadi guest mengambil sub0 fade putih60 -> sub1 stop
 * cast -> sub3 langsung; byte beku cutin tidak pernah
 * dibersihkan (hanya end-check mode4 hasil!=1 dan
 * sub2 yang clear), event10 state2 membeku, berikut17
 * tidak mulai, white freeze. Vc227 memotong pstate=4
 * di sub3 60f: exit bersih tetapi animasi akhir hilang
 * (keluhan Nelliel 2026-12-23).
 * Fix akar vc243: host menyetel bit 0x80000 yang hilang
 * sejak Mulai Free Battle (sebelum guest memilih cabang
 * mode6), sekali per generasi, clear lagi di END sesi.
 * Jalur lama mode4/mode6-sub0 tetap jaring bila bit
 * ter-clear guest di tengah sesi. Guest sendiri
 * menjalankan fade/sub2 clear/cutin/pose/kamera.
 * Sub8 ditahan 180f supaya pose terlihat, lalu
 * pstate=4 saja (cleanup+next+return3 guest, redirect
 * ke Nirkabel, tanpa result/EXP/save/panel/tombol).
 * Bila flag terlambat dan sub3 byte beku=1 macet 60f,
 * host clear O+0x10ad persis tulisan guest sub2 lalu
 * cutin dibiarkan menguras. Jaring terakhir sub2/
 * sub3/sub7 macet 600f -> pstate=4, bukan next12
 * (vc228: next12 meninggalkan parent hidup di scene12).
 * Break HP>0/kalah/UNKNOWN tidak disentuh. */
enum {
	FB_END_FLAG_MULAI_NONE = 0,
	FB_END_FLAG_MULAI_SET = 1, /* bit 0: host set + miliki, clear di END */
	FB_END_FLAG_MULAI_KEEP = 2 /* bit sudah 1: bukan milik host, jangan clear */
};
/* vc243 white G85: KO pertama terbaca saat mode6 sub1,
 * jendela set-flag mode4/sub0 terlewat, guest fade putih
 * sub3 macet. Bit disetel deterministik di Mulai. */
static inline int fb_end_flag_mulai_action(uint32_t word,
                                           uint32_t bit) {
	return (word & bit) ? FB_END_FLAG_MULAI_KEEP
	                    : FB_END_FLAG_MULAI_SET;
}
static inline int fb_end_animation_decide(
        int parent_state, int mode, int prev, int substate,
        uint32_t evflag, int flow_index, int flow_count,
        int flow_type, int enemy_ko_player_alive,
        int flag80000, int queue_busy, int queue_active,
        int freeze_byte, int stuck_frames,
        int already_triggered) {
	if (already_triggered || !enemy_ko_player_alive ||
	    parent_state != 2 || flow_type != 6 ||
	    flow_count <= 0 || flow_index != flow_count - 1)
		return FB_END_NONE;
	if (!flag80000 && (mode == 4 ||
	    (mode == 6 && prev == 4 && substate == 0)))
		return FB_END_MODE6_SET_FLAG;
	if (mode != 6 || prev != 4 || !(evflag & 0x800u))
		return FB_END_NONE;
	if (substate == 8 && !queue_busy && queue_active == -1)
		return stuck_frames >= FB_END_MODE6_POSE_HOLD_FRAMES
			? FB_END_MODE6_POSE_COMPLETE : FB_END_NONE;
	if (substate == 3 && queue_busy && freeze_byte &&
	    stuck_frames >= FB_END_MODE6_STUCK_FRAMES &&
	    stuck_frames < FB_END_MODE6_FALLBACK_FRAMES)
		return FB_END_MODE6_CLEAR_FREEZE;
	if ((substate == 2 || substate == 3 || substate == 7) &&
	    stuck_frames >= FB_END_MODE6_FALLBACK_FRAMES)
		return FB_END_MODE6_COMPLETE;
	return FB_END_NONE;
}
static inline int fb_end_trigger_decide(
        int parent_state, int mode, int prev, int substate,
        uint32_t flag, uint32_t evflag, int flow_index,
        int flow_count, int flow_type, int end_gate,
        int stuck_frames, int already_triggered) {
	(void)prev; (void)flow_type; /* mode6: fb_end_animation_decide */
	if (already_triggered || end_gate == FB_END_GATE_NONE)
		return FB_END_NONE;
	if (parent_state == 2 && mode == 6)
		return FB_END_NONE; /* fb_end_animation_decide di atas */
	const int need = end_gate == FB_END_GATE_KO
		? FB_END_STUCK_FRAMES
		: end_gate == FB_END_GATE_UNKNOWN_AFTER_ALIVE
			? FB_END_UNKNOWN_STUCK_FRAMES : 0;
	if (!need || stuck_frames < need)
		return FB_END_NONE;
	if (parent_state == 4) return FB_END_PARENT4_WAIT;
	if (parent_state == 3 && mode == 10 && substate == 2 &&
	    (flag & 0x10u) && !(flag & 0x20u))
		return FB_END_HANDSHAKE;
	if (parent_state != 2) return FB_END_NONE;
	if (mode == 4 && !(evflag & 1u) &&
	    flow_index >= 0 && flow_count > 0 &&
	    flow_index < flow_count - 1)
		return FB_END_EVBIT0;
	if (mode == 9 && (substate == 1 || substate == 4))
		return FB_END_MODE9_ADVANCE;
	return FB_END_NONE;
}
/* Bukti akhir battle dari HP asli cast+0x5f8/max+0x5f4
 * (hooks.c membaca cast pemain/musuh generation berjalan):
 * UNKNOWN = tidak ada cast/HP terbaca sah, ALIVE = keduanya
 * HP>0, ALIVE_PARTIAL = satu cast terbaca HP>0 dan cast lain
 * tidak terbaca (bukan KO), KO = salah satu HP<=0 max sah.
 * Dipakai fb-end trigger saja; watchdog white/latch/quad
 * vc216-vc218 dihapus total (rescue paksa next=12 menutupi
 * flow guest; pengganti trigger mode6/parent-state gate-KO
 * + pending-exit di atas). */
enum {
	FB_END_EVIDENCE_UNKNOWN = 0,
	FB_END_EVIDENCE_ALIVE = 1,
	FB_END_EVIDENCE_KO = 2,
	FB_END_EVIDENCE_ALIVE_PARTIAL = 3
};
static inline const char *fb_end_evidence_name(int evidence) {
	return evidence == FB_END_EVIDENCE_KO ? "KO" :
	       evidence == FB_END_EVIDENCE_ALIVE ? "ALIVE" :
	       evidence == FB_END_EVIDENCE_ALIVE_PARTIAL ? "ALIVE-PARTIAL" :
	                                                "UNKNOWN";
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
 * When enemy==player (mirror, mis. Ayame pl28 vs Ayame log vc206
 * session.prev: panel pl28/pl28 masuk scene11, nol cast-init/
 * pl28_anim, loading macet sesudah Ui/act_pl28_tex + Chunk07),
 * descriptor param yang sama harus dibedakan per URUTAN, bukan
 * di-dedup per id: yang pertama = boss placement (slot musuh),
 * yang kedua = cast pemain yang distinct dengan param sama.
 * Dedup lama (param==player hanya PLAYER bila enemy!=player)
 * membuat descriptor kedua jatuh ke SUPPRESS_EXTRA, jadi cast
 * kedua tidak pernah dibuat.  Descriptor ketiga param sama =
 * extra sungguhan, tetap disuppress.  Non-mirror tidak berubah:
 * param==player sesudah slot musuh terisi selalu PLAYER. */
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
	if (param == player && enemy == player && done) {
		/* Mirror: descriptor kedua param sama = pemain distinct,
		 * sekali saja; berikutnya extra. */
		int expected = 0;
		if (!__atomic_compare_exchange_n(
		        &fb_session_player_descriptor_done_shared, &expected, 1,
		        0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			return FB_DESCRIPTOR_SUPPRESS_EXTRA;
		fprintf(stderr,
		        "    freebattle session: mirror descriptor param=%d "
		        "kedua di-claim PLAYER distinct generation=%d "
		        "(cast pertama=ENEMY param sama, bukan dedup/extra)\n",
		        param, fb_session_generation());
		return FB_DESCRIPTOR_PLAYER;
	}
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
	__atomic_store_n(&fb_session_player_descriptor_done_shared, 0,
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
	/* Exit FB: entri Nirkabel asli sekali sesudah scene12.
	 * Watchdog memanggil fungsi ini tiap begin-frame sebelum
	 * early-return sesi tidak aktif, jadi ini titik tembaknya
	 * (sesi sudah mati di redirect). Tanpa arm = no-op. */
	fb_exit_wireless_note_scene(current, next);
	if (current != FB_SESSION_SCENE_DOJO) {
		if (current >= 0)
			fb_adhoc_connected_clear("scene pindah dari Dojo");
		return 0;
	}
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
	__atomic_store_n(&fb_session_player_descriptor_done_shared, 0, __ATOMIC_RELEASE);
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
	__atomic_store_n(&fb_exit_wireless_armed_gen_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_wireless_fired_gen_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_pending_gen_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_pending_reason_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_pending_frames_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_exit_pending_landed_frames_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_adhoc_connected_gen_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_ayame_equip_armed_gen_shared, 0,
	                 __ATOMIC_RELEASE);
	__atomic_store_n(&fb_dojo_leave_gen_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&fb_dojo_transition_gen_shared, 0,
	                 __ATOMIC_RELEASE);
}

#ifdef __cplusplus
}
#endif
#endif
