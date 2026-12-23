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
 *
 * Native 90/120 experimental (vc217, restored 2026-12-22): swap=0 alone
 * still caps the guest at ~60 unique fps, because the present busy-wait
 * target is 60.0f/(swap+1) -- the 60.0f numerator is built at 0x812260a2
 * (movs r0,#0) / 0x812260a4 (movt r0,#0x4270), then vmov s16,r0 and
 * vdiv s16,s16,swap+1 (vc219 log: effective 120, guest_unique 58.4/s,
 * edges 2.02 -- the guest itself never submitted faster). The
 * senran_pace_target ihook below (pack.toml IHOOKS, right after the
 * movt) rewrites that numerator to float(rate) only while the effective
 * rate is above 60; at <=60 it touches nothing, so 30/45/60 keep the
 * game's own 60.0f exactly (45 stays host-grid paced, delta60 ~1.333).
 * delta60 then reads ~0.667 at 90 / ~0.5 at 120 from elapsed time, and
 * frame_dt hands 1/90 fixed / grid-edge dt at 120. Panel Hz still caps
 * the unique frames actually displayed; not phone-proven yet.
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
#include "dlc_stagec.h"       /* v194 DLC tahap C flag unlock runtime-only */
#include "dlc_dressing.h"     /* roster dressing DLC + guard equip + sanitasi save */
#include "yoruichi_frantic.h" /* Frantic engine khusus mod Yoruichi/Ryofu */
#include "yoruichi_orange_filter.h" /* filter 206 cue com oren khusus pemain Ryofu */
#include "effect_loader_grow.h" /* limit model loader efek 128 -> heap 512 */
void fn_8107fb14(Cpu *c);
void fn_8107de10(Cpu *c);   /* v194 penulis flag unlock guest (tahap C) */
void fn_8116a508(Cpu *c);   /* builder roster dressing/Ganti Karakter */
void fn_8116a258(Cpu *c);   /* cursor roster +0x59a dari current save */
void fn_8116a3b0(Cpu *c);   /* cursor roster +0x5c4 dari current save */
void fn_81196a14(Cpu *c);   /* builder daftar kategori dressing */
void fn_81196ef2(Cpu *c);   /* refresh baris tampil/cursor maks list dressing (vtable+0x278) */
void fn_81198c1e(Cpu *c);   /* posisi cursor/offset ke nilai aktif list dressing (vtable+0x308) */
void fn_8119743c(Cpu *c);   /* gambar ulang nama list dressing (vtable+0x298) */
void fn_8107b274(Cpu *c);   /* part loader equip (guard style wrap) */
void fn_810eca58(Cpu *c);   /* builder part dressing/H (restore copy equip) */
__attribute__((weak)) extern int repatch_dlc_toggle_enabled(const char *fs_root);
__attribute__((weak)) extern int repatch_dlc_registration_ok(const char *fs_root);
__attribute__((weak)) extern int repatch_dlc_guest_chunk_patch(const char *fs_root, int guest_chunk);
__attribute__((weak)) extern int repatch_dlc_ce0002_placement_id(const char *fs_root, int global_mission);
/* Gate khusus mod Yoruichi (repatch.h): 1 hanya bila effect/pl31.cat
 * atau Binary/Action/pl31_anim.bin dimenangkan mod ON bernama
 * mengandung yoruichi. Dipakai log ryofu-state + hook Frantic
 * engine fn_810caea2 di bawah (state sesaat, bukan permanen). */
__attribute__((weak)) extern int repatch_yoruichi_frantic_gate_on(void);
/* Gate oren terpisah (repatch.h): 1 hanya bila effect/pl31.cat
 * transplant besar v0.15 (206 cue com oren) dimenangkan mod
 * Yoruichi ON. V0.14 tidak menyalakannya. */
__attribute__((weak)) extern int repatch_yoruichi_orange_gate_on(void);
/* Konteks karakter gate daleman _06 (repatch.h): part loader
 * fn_8107b274 r2=pl + builder dressing fn_810eca58 r1=pl
 * menyetelnya sebelum descriptor Swim/Bura dibaca, supaya
 * serve dummy mod Yoruichi hanya menang untuk pl31. */
__attribute__((weak)) extern void repatch_daleman_context_set(int pl);
void fn_810caea2(Cpu *c);   /* update efek Frantic asli engine */
void fn_8103636e(Cpu *c);   /* spawn efek engine (manager, descriptor) */
void fn_810373aa(Cpu *c);   /* caller loader efek state2 */
void fn_81035e40(Cpu *c);   /* loader registry efek */
void fn_810526fc(Cpu *c);   /* bangun CAT entry efek */
void fn_81053302(Cpu *c);   /* count model CAT entry */
void fn_81052f34(Cpu *c);   /* pointer model CAT entry per indeks */
void fn_81052ec6(Cpu *c);   /* node path CAT entry */
void fn_81224d8e(Cpu *c);   /* child node path */
void fn_81224d7c(Cpu *c);   /* count child node path */
void fn_81229a80(Cpu *c);   /* assert guest non-fatal */
void fn_81229a5c(Cpu *c);   /* log guest sesudah loader */
static uint32_t senran_part_guest_alloc_align(Cpu *c, uint32_t align,
                                              uint32_t size);
static void senran_part_guest_free(Cpu *c, uint32_t ptr);
void fn_81081610(Cpu *c);
void fn_810812ba(Cpu *c);
void fn_81228bb2(Cpu *c);
/* Dest Dojo guest fn_8117efa2 (header/gerbang 2026-12-23,
 * lihat freebattle_session.h): pane aktif vtable+0x14 tutup +
 * action pane+0xc -> bit tujuan this+0x9d4b0. Action5 -> bit1
 * -> leave guest state8 fn_8117eda0 menulis next=11 sendiri.
 * Host tidak lagi memanggil leave langsung dari state6 dan
 * tidak menulis next: state7 transisi tutup guest jalan dulu. */
void fn_8117efa2(Cpu *c);
void fn_810f1f42(Cpu *c); /* update subobjek A dest frame state6 */
void fn_8106bee6(Cpu *c); /* update subobjek B dest frame state6 */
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
/* Animasi akhir mode6: bit flag sekuens akhir guest yang
 * disetel host karena flow sintetis melewati penulisnya;
 * generation dicatat supaya END sesi clear persis bit itu
 * dan tidak bocor ke misi manual berikutnya. */
#define SENRAN_FB_END_FLAG_ADDR 0x8199289cu
#define SENRAN_FB_END_FLAG_BIT 0x80000u
static int senran_fb_end_flag_host_gen = -1;
static int senran_fb_enemy_ko_clean_gen = -1;
/* Ayame equip sesi saja: save buf 0x81933e90, record karakter
 * mulai +0x2c stride 0x10d8, pl28 = 0x8195155c. f0..f3 word di
 * +0/+4/+8/+0xc. Snapshot hanya f2/f3, restore di corong akhir
 * sesi sebelum selected/unit25; file save tidak pernah ditulis. */
#define SENRAN_SAVE_BUF_ADDR 0x81933e90u
#define SENRAN_AYAME_EQUIP_ADDR \
	(SENRAN_SAVE_BUF_ADDR + 0x2cu + 28u * 0x10d8u)
static int senran_fb_ayame_equip_have;
static int senran_fb_ayame_equip_generation;
static int senran_fb_ayame_equip_patched;
static int32_t senran_fb_ayame_equip_f2, senran_fb_ayame_equip_f3;
static void senran_fb_ayame_state_log(void);
static void senran_fb_ryofu_state_log(void);
static void senran_fb_nk_state_fix_log(void);
static void senran_fb_ayame_equip_apply(int generation, int player,
                                        int enemy) {
	const int plan = fb_ayame_equip_plan(player, enemy,
	                                     fb_ayame_ready());
	if (!plan) {
		if (enemy == 28 && player != 28 && fb_ayame_ready())
			fprintf(stderr,
			        "    freebattle ayame-equip: generation=%d enemy=pl28 player=pl%d nol tulis record (Frantic aksi pemain, sesi saja)\n",
			        generation, player);
		return;
	}
	if (senran_fb_ayame_equip_have) {
		fprintf(stderr,
		        "    freebattle ayame-equip: generation=%d SKIP snapshot generasi=%d masih aktif; nol tulis bertumpuk\n",
		        generation, senran_fb_ayame_equip_generation);
		return;
	}
	const uint32_t header = RD32(SENRAN_SAVE_BUF_ADDR);
	const uint32_t rec = SENRAN_AYAME_EQUIP_ADDR;
	const int32_t f0 = (int32_t)RD32(rec);
	const int32_t f1 = (int32_t)RD32(rec + 4u);
	const int32_t f2 = (int32_t)RD32(rec + 8u);
	const int32_t f3 = (int32_t)RD32(rec + 12u);
	const int action = fb_ayame_equip_field_action(header, f0, f1,
	                                               f2, f3);
	if (action < 0) {
		fprintf(stderr,
		        "    freebattle ayame-equip: generation=%d SKIP record=%#x header=%#x f0/f1=%d/%d f2/f3=%d/%d di luar guard 1/69 + 6/6|124/124; nol tulis, sesi lanjut\n",
		        generation, rec, header, f0, f1, f2, f3);
		return;
	}
	senran_fb_ayame_equip_have = 1;
	senran_fb_ayame_equip_generation = generation;
	senran_fb_ayame_equip_f2 = f2;
	senran_fb_ayame_equip_f3 = f3;
	senran_fb_ayame_equip_patched = action == 1;
	fb_ayame_equip_arm_generation(generation);
	if (action == 1) {
		WR32(rec + 8u, 124u);
		WR32(rec + 12u, 124u);
		fprintf(stderr,
		        "    freebattle ayame-equip: generation=%d player=pl28 enemy=pl%d record=%#x f0/f1=%d/%d f2/f3 %d/%d -> 124/124 snapshot tersimpan (RAM sesi saja, restore exit, save utama tidak ditulis)\n",
		        generation, enemy, rec, f0, f1, f2, f3);
	} else {
		fprintf(stderr,
		        "    freebattle ayame-equip: generation=%d player=pl28 enemy=pl%d record=%#x f0/f1=%d/%d f2/f3 sudah 124/124 snapshot tersimpan tanpa tulis\n",
		        generation, enemy, rec, f0, f1);
	}
}
static void senran_fb_ayame_equip_restore(const char *reason) {
	if (!senran_fb_ayame_equip_have) return;
	const int generation = senran_fb_ayame_equip_generation;
	const uint32_t rec = SENRAN_AYAME_EQUIP_ADDR;
	const int32_t cur2 = (int32_t)RD32(rec + 8u);
	const int32_t cur3 = (int32_t)RD32(rec + 12u);
	if (fb_session_active() &&
	    generation != fb_session_generation()) {
		fprintf(stderr,
		        "    freebattle ayame-equip: generation snapshot=%d != sesi=%d, restore dilewati (%s)\n",
		        generation, fb_session_generation(), reason);
		return;
	}
	WR32(rec + 8u, (uint32_t)senran_fb_ayame_equip_f2);
	WR32(rec + 12u, (uint32_t)senran_fb_ayame_equip_f3);
	fprintf(stderr,
	        "    freebattle ayame-equip: generation=%d record=%#x f2/f3 %d/%d -> %d/%d restored verify=%d/%d (%s, save utama tidak ditulis)\n",
	        generation, rec, cur2, cur3,
	        senran_fb_ayame_equip_f2, senran_fb_ayame_equip_f3,
	        (int32_t)RD32(rec + 8u), (int32_t)RD32(rec + 12u),
	        reason);
	senran_fb_ayame_equip_have = 0;
	senran_fb_ayame_equip_generation = 0;
	senran_fb_ayame_equip_patched = 0;
	fb_ayame_equip_disarm_generation();
}
/* Naraku pl33 / True Kagura pl34 equip sesi saja: record
 * karakter save buf +0x2c stride 0x10d8 (pl33/pl34), f0..f3
 * word +0/+4/+8/+0xc, rambut +0x10/+0x14/+0x18. Keputusan
 * murni fb_nk_equip_* di freebattle_session.h: signature
 * placeholder/sync lama/sentinel868 (log vc214 NK
 * 868/868/122/122 header0x10006 ditolak vc214, spawn
 * bikini FreeCos98_04) + placeholder Pasca vc218
 * (dressing hanya menulis f1: Kagura 0/144/0/0 read-only
 * gen2 spawn Pasca langsung/T-pose; f0=0 -> Uniform28,
 * f1 kustom 144 dipertahankan, style0 -> 123, snapshot
 * restore 0/144/0/0 persis) -> tuple patch f0 normal
 * master24 Uniform27/25 Uniform28, f1 transform master
 * 164 FreeCos90/166 FreeCos92, f2/f3 style patch 122/123
 * (bukan master, daleman) snapshot/restore sesi; record
 * patch/kustom (Wedding146) -> f0-f3 read-only utuh,
 * sesi lanjut; sentinel868 tidak ditolak. Rambut placeholder -1/-1/-1 (akar
 * botak vc213: validator tidak mengisi template, part
 * builder menulis id -1, hr85/hr86 tidak pernah terserve)
 * -> sync hr/hr/-1 persis template cosinfo patch selama
 * sesi, terpisah dari keputusan f0-f3; rambut kustom utuh.
 * Snapshot 7 word (f0-f3+rambut) restore exit/rollback
 * persis byte awal. Pemain dan musuh sama-sama
 * disinkronkan (spawn kostum+rambut, bukan aksi pemain
 * saja seperti Frantic Ayame); mirror satu record; Naraku
 * vs Kagura dua record sekaligus. Save utama tidak pernah
 * ditulis. Ayame behavior tidak diubah. */
static int senran_fb_nk_equip_have[2];
static int senran_fb_nk_equip_generation[2];
static int32_t senran_fb_nk_equip_f[2][7];
static uint32_t senran_fb_nk_equip_addr(int pl) {
	return SENRAN_SAVE_BUF_ADDR + 0x2cu + (uint32_t)pl * 0x10d8u;
}
static void senran_fb_nk_equip_restore(const char *reason) {
	for (int i = 0; i < 2; i++) {
		if (!senran_fb_nk_equip_have[i]) continue;
		const int pl = 33 + i;
		const int generation =
			senran_fb_nk_equip_generation[i];
		const uint32_t rec = senran_fb_nk_equip_addr(pl);
		if (fb_session_active() &&
		    generation != fb_session_generation()) {
			fprintf(stderr,
			        "    freebattle nk-equip: pl%d generation snapshot=%d != sesi=%d, restore dilewati (%s)\n",
			        pl, generation, fb_session_generation(),
			        reason);
			continue;
		}
		int32_t cur[7];
		for (int f = 0; f < 7; f++) {
			cur[f] = (int32_t)RD32(rec + (uint32_t)f * 4u);
			WR32(rec + (uint32_t)f * 4u,
			     (uint32_t)senran_fb_nk_equip_f[i][f]);
		}
		fprintf(stderr,
		        "    freebattle nk-equip: generation=%d pl%d record=%#x f0-f3 %d/%d/%d/%d -> %d/%d/%d/%d hair %d/%d/%d -> %d/%d/%d restored verify=%d/%d/%d/%d hair=%d/%d/%d (%s, save utama tidak ditulis)\n",
		        generation, pl, rec, cur[0], cur[1], cur[2],
		        cur[3], senran_fb_nk_equip_f[i][0],
		        senran_fb_nk_equip_f[i][1],
		        senran_fb_nk_equip_f[i][2],
		        senran_fb_nk_equip_f[i][3],
		        cur[4], cur[5], cur[6],
		        senran_fb_nk_equip_f[i][4],
		        senran_fb_nk_equip_f[i][5],
		        senran_fb_nk_equip_f[i][6],
		        (int32_t)RD32(rec), (int32_t)RD32(rec + 4u),
		        (int32_t)RD32(rec + 8u),
		        (int32_t)RD32(rec + 12u),
		        (int32_t)RD32(rec + 0x10u),
		        (int32_t)RD32(rec + 0x14u),
		        (int32_t)RD32(rec + 0x18u), reason);
		senran_fb_nk_equip_have[i] = 0;
		senran_fb_nk_equip_generation[i] = 0;
	}
}
/* 1 = sesi boleh lanjut, 0 = Mulai ditolak (record tidak
 * aman; sync karakter lain sesi ini sudah di-rollback). */
static int senran_fb_nk_equip_apply(int generation, int player,
                                    int enemy) {
	for (int i = 0; i < 2; i++) {
		const int pl = 33 + i;
		const int ready = pl == 33 ? fb_naraku_ready()
		                           : fb_kagura_ready();
		if ((player == pl || enemy == pl) && !ready) {
			/* vc214: ready gugur sesudah panel = sync
			 * dilewati diam-diam, spawn Ninja tanpa log.
			 * Tolak berlog; panel hanya menawarkan NK
			 * siap, jadi ini registrasi berubah. */
			fprintf(stderr,
			        "    freebattle nk-equip: generation=%d pl%d player=pl%d enemy=pl%d TIDAK SIAP (registrasi gugur sesudah panel); Mulai DITOLAK sebelum SetData, nol tulis, bukan spawn Ninja diam-diam\n",
			        generation, pl, player, enemy);
			senran_fb_nk_equip_restore(
				"rollback Mulai ditolak NK tidak siap");
			return 0;
		}
		if (!fb_nk_equip_plan(player, enemy, pl, ready))
			continue;
		if (senran_fb_nk_equip_have[i]) {
			fprintf(stderr,
			        "    freebattle nk-equip: generation=%d pl%d SKIP snapshot generasi=%d masih aktif; Mulai ditolak, nol tulis bertumpuk\n",
			        generation, pl,
			        senran_fb_nk_equip_generation[i]);
			senran_fb_nk_equip_restore(
				"rollback Mulai ditolak snapshot aktif");
			return 0;
		}
		const uint32_t header = RD32(SENRAN_SAVE_BUF_ADDR);
		const uint32_t rec = senran_fb_nk_equip_addr(pl);
		int32_t f[7];
		for (int q = 0; q < 7; q++)
			f[q] = (int32_t)RD32(rec + (uint32_t)q * 4u);
		int32_t target[4];
		const int action = fb_nk_equip_target(
			pl, header, f[0], f[1], f[2], f[3], target);
		const int hair_action = fb_nk_equip_hair_action(
			pl, f[4], f[5], f[6]);
		const int master = fb_nk_equip_master(pl);
		const int hr = fb_nk_equip_hair(pl);
		if (action == FB_NK_EQUIP_REJECT) {
			/* internal saja: pl bukan NK tidak sampai
			 * sini (plan di atas); kustom/header lain
			 * READONLY lanjut di bawah. */
			fprintf(stderr,
			        "    freebattle nk-equip: generation=%d pl%d player=pl%d enemy=pl%d record=%#x header=%#x equip f0-f3=%d/%d/%d/%d hair=%d/%d/%d REJECT internal; Mulai DITOLAK sebelum SetData, nol tulis\n",
			        generation, pl, player, enemy, rec,
			        header, f[0], f[1], f[2], f[3],
			        f[4], f[5], f[6]);
			senran_fb_nk_equip_restore(
				"rollback Mulai ditolak equip internal");
			return 0;
		}
		if (action == FB_NK_EQUIP_SYNC ||
		    hair_action == FB_NK_EQUIP_SYNC) {
			senran_fb_nk_equip_have[i] = 1;
			senran_fb_nk_equip_generation[i] = generation;
			for (int q = 0; q < 7; q++)
				senran_fb_nk_equip_f[i][q] = f[q];
			if (action == FB_NK_EQUIP_SYNC) {
				/* target signature: f0 normal
				 * Uniform27/28, f1 transform
				 * FreeCos90/92 bila kosong, style
				 * kustom/f1 kustom utuh. */
				for (int q = 0; q < 4; q++)
					WR32(rec + (uint32_t)q * 4u,
					     (uint32_t)target[q]);
			}
			if (hair_action == FB_NK_EQUIP_SYNC) {
				WR32(rec + 0x10u, (uint32_t)hr);
				WR32(rec + 0x14u, (uint32_t)hr);
				/* +0x18 tetap -1 template patch */
			}
			fprintf(stderr,
			        "    freebattle nk-equip: generation=%d pl%d player=pl%d enemy=pl%d record=%#x header=%#x f0-f3 %d/%d/%d/%d -> %d/%d/%d/%d normalUniform%d transformFreeCos%d hair %d/%d/%d -> %d/%d/%d hr%d snapshot tersimpan (RAM sesi saja, restore exit, save utama tidak ditulis)\n",
			        generation, pl, player, enemy, rec,
			        header, f[0], f[1], f[2], f[3],
			        (int32_t)RD32(rec),
			        (int32_t)RD32(rec + 4u),
			        (int32_t)RD32(rec + 8u),
			        (int32_t)RD32(rec + 12u),
			        pl == 33 ? 27 : 28, master - 74,
			        f[4], f[5], f[6],
			        (int32_t)RD32(rec + 0x10u),
			        (int32_t)RD32(rec + 0x14u),
			        (int32_t)RD32(rec + 0x18u), hr);
		} else {
			fprintf(stderr,
			        "    freebattle nk-equip: generation=%d pl%d player=pl%d enemy=pl%d record=%#x header=%#x equip read-only f0-f3=%d/%d/%d/%d hair=%d/%d/%d (record patch/kustom pilihan pengguna/header lain; nol tulis, sesi lanjut, guard part loader transien bila signature Ninja)\n",
			        generation, pl, player, enemy, rec,
			        header, f[0], f[1], f[2], f[3],
			        f[4], f[5], f[6]);
		}
	}
	return 1;
}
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
	if (senran_fb_end_flag_host_gen == fb_session_generation()) {
		const uint32_t before = RD32(SENRAN_FB_END_FLAG_ADDR);
		WR32(SENRAN_FB_END_FLAG_ADDR,
		     before & ~SENRAN_FB_END_FLAG_BIT);
		fprintf(stderr,
		        "    freebattle animasi-akhir: flag80000 host %#x -> %#x clear di END sesi (%s), tidak bocor misi manual\n",
		        before, RD32(SENRAN_FB_END_FLAG_ADDR), reason);
		senran_fb_end_flag_host_gen = -1;
	}
	senran_fb_nk_equip_restore(reason);
	senran_fb_ayame_equip_restore(reason);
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
/* Pending-exit completion: END/restore sebenarnya, urutan
 * lama persis (dbgalloc -> registry clear -> restore ->
 * fb_session_end), tetapi hanya sesudah guest mendarat
 * scene12 / menyimpang / timeout / Mulai baru di Dojo.
 * Log complete + frames membuktikan di HP tidak ada
 * END/restore di antara arm current=11 dan mendarat. */
static int senran_fb_complete_pending_exit(const char *source,
                                           int complete) {
	if (!fb_exit_pending()) return 0;
	const int generation = fb_session_generation();
	const int reason = fb_exit_pending_reason();
	const int frames = fb_exit_pending_frames();
	const int current = (int32_t)RD32(0x81426128u);
	const int next = (int32_t)RD32(0x8142612cu);
	if (complete == FB_EXIT_COMPLETE_DIVERTED)
		fb_exit_wireless_cancel("pending-exit scene menyimpang");
	/* Mendarat Dojo: byte8f4c dibersihkan guest state1.
	 * Menyimpang/timeout: bersihkan di sini supaya mode
	 * wireless-return tidak bocor ke battle/misi manual. */
	if (complete != FB_EXIT_COMPLETE_LANDED12 &&
	    RD8(FB_GUEST_WIRELESS_RETURN_ADDR)) {
		WR8(FB_GUEST_WIRELESS_RETURN_ADDR, 0);
		fprintf(stderr,
		        "    freebattle session: byte8f4c 1->0 complete bukan mendarat-Dojo generation=%d current=%d\n",
		        generation, current);
	}
	fprintf(stderr,
	        "    freebattle session: exit complete generation=%d reason=%s complete=%s source=%s current=%d next=%d pending-frames=%d, END/restore sekarang (pending-exit vc222/vc226)\n",
	        generation, fb_exit_pending_reason_name(reason),
	        complete == FB_EXIT_COMPLETE_LANDED12 ? "mendarat-scene12" :
	        complete == FB_EXIT_COMPLETE_DIVERTED ? "scene-menyimpang" :
	        complete == FB_EXIT_COMPLETE_TIMEOUT ? "timeout-current11" :
	                                               "paksa-dojo",
	        source, current, next, frames);
	char end_reason[128];
	snprintf(end_reason, sizeof end_reason,
	         "pending-exit %s complete %s current=%d frames=%d, menu Nirkabel asli tanpa panel FB",
	         fb_exit_pending_reason_name(reason), source, current,
	         frames);
	senran_fb_end_session(end_reason);
	return 1;
}
static int senran_fb_pending_exit_tick(const char *source) {
	const int current = (int32_t)RD32(0x81426128u);
	const int next = (int32_t)RD32(0x8142612cu);
	const int complete = fb_exit_pending_tick(current, next);
	if (complete == FB_EXIT_COMPLETE_NONE) return 0;
	return senran_fb_complete_pending_exit(source, complete);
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
static int senran_fb_end_evidence(void);
/* Exit Free Battle sinkron sebelum scene tujuan dibuat.
 * HANYA entry scene manager guest fn_8101661e (thread
 * update): log vc230 membuktikan polling watchdog thread
 * draw kalah balapan 1 ms, dan penulis watchdog kedua
 * bisa mengantre Dojo kedua dari keputusan basi (audit
 * UI vc231). Di entry manager guest belum membaca next,
 * jadi redirect/enforce di sini mencegah scene15/14
 * dibuat. Cleanup battle sudah selesai saat next
 * diantre; parent tidak dipotong. Manual tanpa sesi
 * tidak disentuh.
 * Entri Dojo: byte wireless-return 0x819b8f4c disetel 1
 * persis dest wireless guest fn_8117efa2 action4, supaya
 * init fn_8117f394 membuka pane3 Nirkabel (mode3) dan
 * update state1 membersihkan byte sendiri. Tanpa ini
 * exit menang/kalah mendarat mode0/pane0 menu utama
 * (prev11, byte8fe7=0) dengan sisa state battle --
 * panel/karakter berantakan vc231 walau intercept bersih.
 * Panel tetap tidak auto-open (nol sinyal net-check). */
static int senran_fb_exit_intercept(const char *source) {
	if (!fb_session_active()) return 0;
	const int current = (int32_t)RD32(0x81426128u);
	const int next = (int32_t)RD32(0x8142612cu);
	const int generation = fb_session_generation();
	const int action = fb_session_exit_intercept_decide(
		1, fb_session_seen_battle(), fb_exit_pending(),
		current, next);
	if (action == FB_EXIT_INTERCEPT_NONE) return 0;
	const unsigned wireless_before =
		RD8(FB_GUEST_WIRELESS_RETURN_ADDR);
	WR8(FB_GUEST_WIRELESS_RETURN_ADDR, 1);
	if (action == FB_EXIT_INTERCEPT_PAUSE_ARM) {
		fb_exit_wireless_arm();
		fb_exit_pending_arm(FB_EXIT_PENDING_PAUSE);
		fprintf(stderr,
		        "    freebattle session: exit intercept %s current=%d next=12 pause-abort generation=%d byte8f4c %u->1 entri pane3 Nirkabel guest, pending sampai dojo-update, panel tidak auto-open\n",
		        source, current, generation, wireless_before);
		return 1;
	}
	static unsigned redirects;
	WR32(0x8142612cu, (uint32_t)FB_SESSION_SCENE_DOJO);
	if (action == FB_EXIT_INTERCEPT_REDIRECT) {
		fb_exit_wireless_arm();
		fb_exit_pending_arm(FB_EXIT_PENDING_REDIRECT);
	}
	fprintf(stderr,
	        "    freebattle session: exit intercept %s current=%d next %d->12 %s #%u generation=%d byte8f4c %u->1 entri pane3 Nirkabel guest; scene hasil/EXP/save tidak dibuat, panel FB tidak auto-open\n",
	        source, current, next,
	        action == FB_EXIT_INTERCEPT_ENFORCE12
	            ? "enforce-pending" : "redirect",
	        ++redirects, generation, wireless_before);
	return 1;
}
int recomp_hook_senran_scene_manager(Cpu *c) {
	/* fn_8101661e entry: redirect sebelum guest membaca
	 * next dan membuat scene15/14. Selalu lanjut fungsi
	 * asli; manager sendiri membuat Dojo dari next=12. */
	(void)c;
	(void)senran_fb_exit_intercept(
		"scene-manager fn_8101661e entry");
	return 0;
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
	senran_fb_ayame_state_log();
	senran_fb_ryofu_state_log();
	senran_fb_nk_state_fix_log();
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
	/* Pending-exit tick watchdog: menyimpang/timeout
	 * complete di sini; mendarat scene12 complete utama
	 * di hook dojo-update thread update sebelum init
	 * Dojo (watchdog hanya fallback 180 frame), supaya
	 * END/restore tidak balapan init state0/1. */
	if (senran_fb_pending_exit_tick("watchdog begin-frame"))
		return;
	if (!fb_session_active()) return;
	/* v172 pause-abort leak guard: SetData eksternal ditahan
	 * tetapi transisi keluar battle tidak pernah datang ->
	 * akhiri sesi supaya tidak bocor ke misi manual. */
	if (current == FB_SESSION_SCENE_BATTLE && !fb_exit_pending() &&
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
	/* Nol tulis next dari watchdog thread draw: intercept
	 * hanya entry scene manager fn_8101661e thread update
	 * (penulis kedua = Dojo kedua dari keputusan basi). */
	if (fb_session_scene_should_end(current, next)) {
		char reason[96];
		snprintf(reason, sizeof reason, "battle exit scene current=%d next=%d",
		         current, next);
		senran_fb_end_session(reason);
		return;
	}
}
/* Dest Dojo guest di Mulai (header/gerbang 2026-12-23):
 * persis frame dest normal state6 fn_8117f716 -- action pane
 * aktif=5, fn_8117efa2 (pane vtable+0x14 tutup, bit1 tujuan),
 * update A/B bila pane+0x10, lalu state=7 timer=0. Guest
 * update state7 (timer>=30 -> state8) jalan sendiri; SetData
 * sintetis di hook state8 sebelum leave guest menulis
 * next=11 + request + return3 sendiri. Nol leave langsung,
 * nol next host, nol cleanup/clear/draw-block. Return 1 =
 * transisi armed; 0 = pane/dest tidak sah, caller akhiri sesi
 * bersih (battle tidak dimulai setengah transisi). */
static unsigned senran_fb_transition_frames;
static int senran_fb_dojo_dest_transition(Cpu *c, uint32_t self,
                                          int generation) {
	const uint32_t pane = RD32(self + FB_DOJO_ACTIVE_PANE_OFF);
	const uint32_t pane_vtable = pane && !(pane & 3u) ? RD32(pane) : 0;
	const uint32_t pane_close =
		pane_vtable >= 0x81300000u && pane_vtable < 0x81410000u
			? RD32(pane_vtable + 0x14u) : 0;
	if (!pane || !pane_close) {
		fprintf(stderr,
		        "    freebattle mode: dest Dojo REJECT generation=%d active-pane=%#x vtable=%#x close=%#x tidak sah, Mulai dibatalkan sebelum transisi/SetData (header/gerbang)\n",
		        generation, pane, pane_vtable, pane_close);
		return 0;
	}
	const uint32_t dest_before = RD32(self + FB_DOJO_DEST_FLAG_OFF);
	const int action_before =
		(int32_t)RD32(pane + FB_DOJO_PANE_ACTION_OFF);
	uint32_t saved[16];
	for (int i = 0; i < 16; i++) saved[i] = c->r[i];
	WR32(pane + FB_DOJO_PANE_ACTION_OFF, FB_DOJO_ACTION_BATTLE);
	c->r[0] = self; c->r[14] = 0x8117f65cu;
	fn_8117efa2(c);
	const int dest_result = (int32_t)c->r[0];
	/* Sisa frame dest state6 guest: A/B update bila pane+0x10. */
	if (RD8(pane + 0x10u)) {
		c->r[0] = self + 0x9d338u; c->r[1] = 0;
		c->vfp.f[0] = 1.0f; c->r[14] = 0x8117f65cu;
		fn_810f1f42(c);
		const uint32_t dt_bits = RD32(0x8140d46cu);
		c->r[0] = self + 0x9c5a8u; c->r[14] = 0x8117f65cu;
		memcpy(&c->vfp.f[0], &dt_bits, sizeof dt_bits);
		fn_8106bee6(c);
	}
	for (int i = 0; i < 16; i++) c->r[i] = saved[i];
	const uint32_t dest_after = RD32(self + FB_DOJO_DEST_FLAG_OFF);
	if (dest_result != 1 || !(dest_after & FB_DOJO_DEST_BIT_BATTLE)) {
		fprintf(stderr,
		        "    freebattle mode: dest Dojo REJECT generation=%d efa2-return=%d dest-flag %#x->%#x bit1 tidak terpasang, Mulai dibatalkan (header/gerbang)\n",
		        generation, dest_result, dest_before, dest_after);
		return 0;
	}
	WR32(self + FB_DOJO_TRANSITION_TIMER_OFF, 0);
	WR32(self + FB_DOJO_STATE_OFF, FB_DOJO_STATE_TRANSITION);
	senran_fb_transition_frames = 0;
	fb_dojo_transition_arm(generation);
	fprintf(stderr,
	        "    freebattle mode: dest Dojo guest fn_8117efa2 generation=%d active-pane=%#x action %d->5 dest-flag %#x->%#x state 6->7 timer=0 global-B=%#x next=%d (transisi tutup guest jalan, SetData+leave state8; header/gerbang)\n",
	        generation, pane, action_before, dest_before, dest_after,
	        RD32(FB_UI_GLOBAL_B_ADDR), (int32_t)RD32(0x8142612cu));
	return 1;
}
/* SetData sintetis state8, sebelum update guest state8
 * (leave fn_8117eda0 + fn_81228bb2 + return3 guest sendiri).
 * Urutan normal misi: data misi siap dulu, baru leave. */
static void senran_fb_dojo_setdata(Cpu *c, uint32_t self,
                                   int generation, int player,
                                   int stage);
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
	/* Pending-exit mendarat: complete di thread update
	 * SEBELUM guest update/init fn_8117f394 membaca
	 * selected/equip dan sebelum logika menu/Mulai baru.
	 * Log entri membuktikan mode pane guest di HP:
	 * byte8f4c=1 -> mode3 pane3 Nirkabel. */
	if (fb_exit_pending() && current == FB_SESSION_SCENE_DOJO) {
		fprintf(stderr,
		        "    freebattle session: entri Dojo sesudah exit generation=%d this=%#x state=%d prev=%d byte8f4c=%u byte8fe7=%u return-mode=%d selected=pl%d global-B=%#x, complete pending sebelum init guest\n",
		        fb_session_generation(), self,
		        (int32_t)RD32(self + FB_DOJO_STATE_OFF),
		        (int32_t)RD32(FB_GUEST_PREV_SCENE_ADDR),
		        RD8(FB_GUEST_WIRELESS_RETURN_ADDR),
		        RD8(FB_GUEST_PAUSE_RETURN_ADDR),
		        (int32_t)RD32(FB_GUEST_RETURN_MODE_ADDR),
		        (int32_t)RD32(0x81933e9cu),
		        RD32(FB_UI_GLOBAL_B_ADDR));
		senran_fb_complete_pending_exit("dojo-update",
		                               FB_EXIT_COMPLETE_LANDED12);
	}
	/* Transisi tutup guest state7->8 sesi ini: guest update
	 * jalan sendiri (draw Dojo berhenti state>6), Mulai baru
	 * ditolak selama transisi, state8 SetData sintetis dulu
	 * lalu guest leave+next11+return3 sendiri. */
	if (fb_session_active() &&
	    fb_dojo_transition_armed(fb_session_generation())) {
		const int generation = fb_session_generation();
		const int dojo_state =
			(int32_t)RD32(self + FB_DOJO_STATE_OFF);
		const int action = fb_dojo_transition_decide(dojo_state, 1);
		if (action == FB_DOJO_TRANSITION_WAIT) {
			senran_fb_transition_frames++;
			if (pending) {
				fprintf(stderr,
				        "    freebattle session: Mulai counter=%d REJECTED transisi tutup Dojo generation=%d state7 frame=%u, nol start bertumpuk (header/gerbang)\n",
				        counter, generation,
				        senran_fb_transition_frames);
				senran_fb_last_counter = counter;
			}
			return 0;
		}
		if (action == FB_DOJO_TRANSITION_SETDATA &&
		    fb_dojo_transition_take(generation)) {
			fprintf(stderr,
			        "    freebattle mode: transisi tutup Dojo selesai generation=%d state8 sesudah %u frame state7 dest-flag=%#x active-pane=%#x global-B=%#x next=%d, SetData sintetis sebelum leave guest (header/gerbang)\n",
			        generation, senran_fb_transition_frames,
			        RD32(self + FB_DOJO_DEST_FLAG_OFF),
			        RD32(self + FB_DOJO_ACTIVE_PANE_OFF),
			        RD32(FB_UI_GLOBAL_B_ADDR), next);
			senran_fb_dojo_setdata(c, self, generation,
			                       fb_session_player(),
			                       fb_session_stage());
			if (pending)
				senran_fb_last_counter = counter;
			return 0; /* guest state8: leave+next11+return3 */
		}
		fprintf(stderr,
		        "    freebattle mode: transisi tutup Dojo ABORT generation=%d state=%d current=%d next=%d tidak terduga, sesi diakhiri bersih (header/gerbang)\n",
		        generation, dojo_state, current, next);
		senran_fb_end_session("transisi tutup Dojo state tidak terduga");
		if (pending)
			senran_fb_last_counter = counter;
		return 0;
	}
	if (!pending) {
		if (fb_session_active() && !fb_exit_pending())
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
	{ const int dojo_state = (int32_t)RD32(self + FB_DOJO_STATE_OFF);
	  if (!fb_dojo_start_state_ready(dojo_state)) {
		/* Pending ditahan, bukan ditolak/dikonsumsi:
		 * update asli jalan sampai state6 lalu Mulai
		 * dikonsumsi dengan leave guest utuh. Nol start
		 * setengah-init, nol trade-off UI nempel. */
		static int logged_counter = -1;
		if (logged_counter != counter) {
			logged_counter = counter;
			fprintf(stderr,
			        "    freebattle session: Mulai counter=%d DITAHAN Dojo state=%d belum 6 this=%#x current=%d next=%d; pending dipertahankan, update asli lanjut sampai menu siap (vc219-fix anti stall/crash panel kedua)\n",
			        counter, dojo_state, self, current, next);
		}
		return 0;
	  } }
	if (!settings_int("freebattle_active", 0)) {
		fprintf(stderr,
		        "    freebattle session: Mulai counter=%d REJECTED panel not applied/active (v153)\n",
		        counter);
		senran_fb_last_counter = counter;
		return 0;
	}
	if (fb_exit_pending())
		senran_fb_complete_pending_exit("mulai-baru",
		                               FB_EXIT_COMPLETE_LANDED12);
	else if (fb_session_active())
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
	/* vc243 white G85: flag sekuens akhir disetel sejak Mulai,
	 * sebelum guest memilih cabang mode6. KO yang baru terbaca
	 * di mode6 sub1 tidak lagi melewatkan jendela mode4/sub0.
	 * Bit yang sudah 1 bukan milik host dan tidak di-clear END;
	 * bit host di-clear senran_fb_restore_guest di END sesi
	 * (KO/pause/kalah/rollback), tidak bocor misi manual. */
	{
		const uint32_t end_flag_before = RD32(SENRAN_FB_END_FLAG_ADDR);
		if (fb_end_flag_mulai_action(end_flag_before,
		                             SENRAN_FB_END_FLAG_BIT) ==
		    FB_END_FLAG_MULAI_SET) {
			WR32(SENRAN_FB_END_FLAG_ADDR,
			     end_flag_before | SENRAN_FB_END_FLAG_BIT);
			senran_fb_end_flag_host_gen = generation;
		}
		fprintf(stderr,
		        "    freebattle animasi-akhir: gen=%d flag80000 disetel sejak Mulai %#x -> %#x host-owned=%d, guest mode6 sub0-sub9 normal, clear di END sesi (vc243 white G85)\n",
		        generation, end_flag_before,
		        RD32(SENRAN_FB_END_FLAG_ADDR),
		        senran_fb_end_flag_host_gen == generation);
	}
	/* Ayame: equip harus sinkron sebelum SetData/prep/cast loader
	 * membangun part set. Begin gagal di atas = nol snapshot/tulis. */
	senran_fb_ayame_equip_apply(generation, player, enemy);
	/* Naraku/Kagura: equip-sync placeholder persis / read-only
	 * record patch / tolak record lain, sebelum SetData. Tolak =
	 * akhiri sesi bersih (restore Ayame/NK/selected), counter
	 * dikonsumsi supaya tidak retry tiap Dojo update. */
	if (!senran_fb_nk_equip_apply(generation, player, enemy)) {
		senran_fb_end_session(
			"equip Naraku/Kagura record tidak aman, Mulai ditolak sebelum SetData");
		senran_fb_last_counter = counter;
		return 0;
	}
	/* Dest guest state6->7 dulu (header/gerbang): transisi
	 * tutup pane/header jalan guest sendiri, SetData+leave
	 * di state8. Gagal dest = sesi berakhir bersih, counter
	 * dikonsumsi, menu guest tetap state6. */
	if (!senran_fb_dojo_dest_transition(c, self, generation)) {
		senran_fb_end_session(
			"dest Dojo guest tidak sah, Mulai dibatalkan");
		senran_fb_last_counter = counter;
		return 0;
	}
	senran_fb_last_counter = counter;
	fprintf(stderr,
	        "    freebattle mode: Mulai counter=%d generation=%d selected pl%d->pl%d stage=bg%d, transisi tutup Dojo guest state7 armed; SetData+leave guest state8 (header/gerbang)\n",
	        counter, generation, senran_fb_saved_selected, player,
	        stage);
	return 0; /* guest state7 update jalan frame ini */
}
static void senran_fb_dojo_setdata(Cpu *c, uint32_t self,
                                   int generation, int player,
                                   int stage) {
	uint32_t saved[16];
	for (int i = 0; i < 16; i++) saved[i] = c->r[i];
	/* Prep keeps save+0xc on a cleared mission: panel player must be
	 * there before SetData/prep.  Partners start empty; prep writes
	 * unit25's -1/-1.  Originals restore at session end. */
	WR32(0x81933e9cu, (uint32_t)player);
	WR32(0x81933ea0u, 0xffffffffu);
	WR32(0x81933ea4u, 0xffffffffu);
	fprintf(stderr,
	        "    freebattle mode: state8 generation=%d Dojo task=%#x selected pl%d->pl%d, SetData(1,25)+prep+flow-skip sebelum leave guest next11 (header/gerbang)\n",
	        generation, self, senran_fb_saved_selected, player);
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
	        "    freebattle mode: prep ctrl type=%d index=%d mission-id=%d selected=pl%d partners=%d/%d stage=bg%d global-B-sesudah-SetData=%#x (v153; diag header/gerbang)\n",
	        (int32_t)RD32(ctrl + 4u), (int32_t)RD32(ctrl + 0x1cu),
	        (int32_t)RD32(0x819b3e90u), (int32_t)RD32(0x81933e9cu),
	        (int32_t)RD32(0x81933ea0u), (int32_t)RD32(0x81933ea4u), stage,
	        RD32(FB_UI_GLOBAL_B_ADDR));
	senran_camera_clear_for_battle(generation, self);   /* v174 */
	for (int i = 0; i < 16; i++) c->r[i] = saved[i];
}
/* Guard crash vc219 T612: fn_8106add4 (alpha/UI karakter
 * pantai) membaca global UI B [0x8140d4b0]+0x10 lalu
 * vtable[0x224] tanpa cek null; sesudah battle leave
 * fn_8106bde4 meng-null-kan global itu dan sebelum init
 * Dojo scene12 register lagi, call-to-0 lr8106ae1b.
 * Jalur this+0x28c==0 di fn asli mengembalikan 1.0f;
 * global/objek/entry kosong diperlakukan sama. Selain
 * itu fn asli jalan utuh. */
int recomp_hook_senran_ui_alpha_guard(Cpu *c) { /* fn_8106add4 entry; 1=skip */
	const uint32_t global_b = RD32(FB_UI_GLOBAL_B_ADDR);
	const uint32_t obj = global_b ? RD32(global_b + 0x10u) : 0;
	const uint32_t vtable = obj ? RD32(obj) : 0;
	const uint32_t entry = vtable ? RD32(vtable + 0x224u) : 0;
	if (global_b && obj && entry) return 0;
	static unsigned logged;
	if (++logged <= 4 || logged % 600 == 0)
		fprintf(stderr,
		        "    freebattle ui-guard: fn_8106add4 global-B=%#x obj=%#x entry=%#x kosong -> return 1.0f seperti jalur this+0x28c null (anti call-to-0 lr8106ae1b vc219, log #%u)\n",
		        global_b, obj, entry, logged);
	c->vfp.f[0] = 1.0f;
	return 1;
}
/* Guard force-close vc222/vc226 sesudah exit scene12:
 * fn_81205514 membaca objek registry UI lewat getter
 * fn_8120a0b2 (field+0) lalu memanggil vtable[+8] tanpa
 * validasi (vc222 objek 0x3f800000 slot kosong
 * lr812056e9), dan fn_8120a0c8/d8 (field+0xc/+0x10)
 * diteruskan ke fn_812002ec vtable[+0xc] (vc226 slot
 * kosong lr81200303). Entri basi sesudah leave/teardown
 * teardown abrupt dikembalikan 0 dari getter: guest
 * sendiri menangani null (error-log fn_81205514 untuk
 * field+0, cek non-null fn_812002ec untuk +0xc/+0x10).
 * Objek sah jalan persis fn asli. Log id/field/obj/
 * vtable/slot/scene/sesi membuktikan entri basi di HP
 * berikutnya, bukan skip diam. */
static int senran_ui_registry_guard(Cpu *c, uint32_t field_off,
                                    const char *getter) {
	const int id = (int32_t)c->r[0];
	const uint32_t entry = fb_ui_registry_entry_addr(id, field_off);
	const uint32_t obj = entry ? RD32(entry) : 0;
	if (!obj) return 0;   /* null sudah ditangani guest */
	const uint32_t vtable = RD32(obj);
	const int vtable_ok = vtable >= 0x81300000u &&
	                      vtable < 0x81410000u;
	const uint32_t slot8 = vtable_ok ? RD32(vtable + 8u) : 0;
	const uint32_t slotc = vtable_ok ? RD32(vtable + 0xcu) : 0;
	if (fb_ui_registry_obj_ok(obj, vtable, slot8, slotc))
		return 0;
	static unsigned logged;
	if (++logged <= 8 || logged % 600 == 0)
		fprintf(stderr,
		        "    freebattle ui-registry-guard: %s id=%d field=+%#x obj=%#x vtable=%#x slot8=%#x slotc=%#x registry-count=%d tidak sah -> return 0 (anti call-to-0 fn_81205514/fn_812002ec vc222/vc226, scene=%d next=%d session=%d generation=%d pending=%d, log #%u)\n",
		        getter, id, field_off, obj, vtable, slot8, slotc,
		        (int32_t)RD32(0x81b29cf8u),
		        (int32_t)RD32(0x81426128u),
		        (int32_t)RD32(0x8142612cu), fb_session_active(),
		        fb_session_generation(), fb_exit_pending(), logged);
	c->r[0] = 0;
	return 1;
}
int recomp_hook_senran_ui_registry_obj0(Cpu *c) { /* fn_8120a0b2 */
	return senran_ui_registry_guard(c, 0, "fn_8120a0b2");
}
int recomp_hook_senran_ui_registry_objc(Cpu *c) { /* fn_8120a0c8 */
	return senran_ui_registry_guard(c, 0xcu, "fn_8120a0c8");
}
int recomp_hook_senran_ui_registry_obj10(Cpu *c) { /* fn_8120a0d8 */
	return senran_ui_registry_guard(c, 0x10u, "fn_8120a0d8");
}
/* Guard pohon UI fn_81205850 (call-to-0 lr812058af
 * vc227 sesudah exit): vtable[+0x98] UI-manager.
 * Hybrid: pre-scan read-only descriptor persis fn asli
 * (start desc+8, count desc+0xa, tabel this+0x44
 * stride12 idx entry+4 type entry+7, slot
 * this+0x300+idx*8). Semua sah -> return 0, fn asli
 * jalan utuh nol mutasi. Ada entri/struktural tidak
 * sah -> replikasi loop panggilan itu saja (urutan
 * vtable[+0x9c] bila byte this+0x64, lalu dispatch
 * type0/1/2), entri tidak sah diskip just-in-time,
 * return 1. Slot tidak pernah dinull-kan: false
 * positive hanya skip satu panggilan, bukan elemen UI
 * hilang permanen. Selalu jalan (crash sesudah sesi
 * END scene12). */
static unsigned senran_ui_slot_guard_logged;
static int senran_ui_slot_guard_should_log(void) {
	const unsigned n = ++senran_ui_slot_guard_logged;
	return n <= 8 || n % 600 == 0;
}
static void senran_ui_slot_call(Cpu *c, uint32_t target,
                                uint32_t lr) {
	GuestFn fn = recomp_lookup(target & ~1u);
	c->r[14] = lr;
	if (fn) fn(c);
	else recomp_call_external(c, target);
}
int recomp_hook_senran_ui_tree_guard(Cpu *c) { /* fn_81205850 */
	const uint32_t self = c->r[0], desc = c->r[1];
	const uint32_t entry_lr = c->r[14];
	static unsigned total_calls;
	const unsigned calls = ++total_calls;
	if (!self || (self & 3u) || !desc || (desc & 1u)) {
		if (senran_ui_slot_guard_should_log())
			fprintf(stderr,
			        "    freebattle ui-slot-guard: fn_81205850 this=%#x desc=%#x lr=%#x scene=%d next=%d session=%d generation=%d pending=%d calls=%u log #%u -> panggilan diskip, this/desc tidak sah (anti call-to-0 lr812058af vc227)\n",
			        self, desc, entry_lr,
			        (int32_t)RD32(0x81426128u),
			        (int32_t)RD32(0x8142612cu),
			        fb_session_active(),
			        fb_session_generation(),
			        fb_exit_pending(), calls,
			        senran_ui_slot_guard_logged);
		return 1;
	}
	const uint32_t flag3c = RD32(self + 0x3cu);
	const int count = RD16(desc + 0xau);
	const uint32_t table0 = RD32(self + 0x44u);
	const int slot_count = (int32_t)RD32(self + 0x700u);
	if (count > 1024 || (count > 0 && !table0)) {
		if (senran_ui_slot_guard_should_log())
			fprintf(stderr,
			        "    freebattle ui-slot-guard: fn_81205850 this=%#x desc=%#x start=%d count=%d table=%#x flag3c=%#x slot-count=%d lr=%#x scene=%d next=%d session=%d generation=%d pending=%d calls=%u log #%u -> panggilan diskip, descriptor struktural tidak sah (anti call-to-0 lr812058af vc227)\n",
			        self, desc, RD16(desc + 8u), count,
			        table0, flag3c, slot_count, entry_lr,
			        (int32_t)RD32(0x81426128u),
			        (int32_t)RD32(0x8142612cu),
			        fb_session_active(),
			        fb_session_generation(),
			        fb_exit_pending(), calls,
			        senran_ui_slot_guard_logged);
		return 1;
	}
	int divert = 0;
	for (int i = 0; i < count && !divert; i++) {
		const uint32_t entry = table0 +
		    (uint32_t)(RD16(desc + 8u) + i) * 12u;
		const int idx = RD16(entry + 4u);
		const int type = RD8(entry + 7u);
		if (!fb_ui_slot_idx_ok(idx, slot_count)) {
			divert = 1;
			break;
		}
		const uint32_t slot = self + 0x300u +
		    (uint32_t)idx * 8u;
		const uint32_t obj = RD32(slot);
		if (!obj) continue;
		if (RD8(self + 0x64u)) {
			const uint32_t table48 = RD32(self + 0x48u);
			const uint32_t self_vtable = RD32(self);
			const uint32_t slot9c =
			    (self_vtable & 3u) == 0 &&
			    self_vtable >= 0x81300000u &&
			    self_vtable < 0x81410000u
			        ? RD32(self_vtable + 0x9cu) : 0;
			if (!table48 ||
			    !fb_ui_slot_obj_ok(self, self_vtable,
			                       slot9c)) {
				divert = 1;
				break;
			}
		}
		if (type > 2) continue;
		const uint32_t vtable =
		    (obj & 3u) == 0 ? RD32(obj) : 0;
		const uint32_t slot8 =
		    (vtable & 3u) == 0 &&
		    vtable >= 0x81300000u &&
		    vtable < 0x81410000u
		        ? RD32(vtable + 8u) : 0;
		if (!fb_ui_slot_obj_ok(obj, vtable, slot8))
			divert = 1;
	}
	if (!divert) return 0;   /* jalur normal: fn asli utuh */
	uint32_t saved[15];
	for (int i = 0; i < 15; i++) saved[i] = c->r[i];
	for (int i = 0; i < count; i++) {
		const uint32_t table = RD32(self + 0x44u);
		if (!table) {
			if (senran_ui_slot_guard_should_log())
				fprintf(stderr,
				        "    freebattle ui-slot-guard: fn_81205850 this=%#x desc=%#x start=%d count=%d i=%d table=0 flag3c=%#x slot-count=%d lr=%#x scene=%d next=%d session=%d generation=%d pending=%d calls=%u log #%u -> sisa replikasi dibatalkan (anti call-to-0 lr812058af vc227)\n",
				        self, desc, RD16(desc + 8u),
				        count, i, flag3c, slot_count,
				        entry_lr,
				        (int32_t)RD32(0x81426128u),
				        (int32_t)RD32(0x8142612cu),
				        fb_session_active(),
				        fb_session_generation(),
				        fb_exit_pending(), calls,
				        senran_ui_slot_guard_logged);
			break;
		}
		const int start = RD16(desc + 8u);
		const uint32_t entry = table +
		    (uint32_t)(start + i) * 12u;
		const int idx = RD16(entry + 4u);
		if (!fb_ui_slot_idx_ok(idx, slot_count)) {
			if (senran_ui_slot_guard_should_log())
				fprintf(stderr,
				        "    freebattle ui-slot-guard: fn_81205850 this=%#x this-vtable=%#x desc=%#x start=%d count=%d i=%d idx=%d type=%d obj=0 vtable=0 slot8=0 arg=0 flag3c=%#x flag64=%d slot-count=%d lr=%#x scene=%d next=%d session=%d generation=%d pending=%d calls=%u log #%u -> replikasi, entri diskip idx tidak sah (anti call-to-0 lr812058af vc227)\n",
				        self, RD32(self), desc, start,
				        count, i, idx, RD8(entry + 7u),
				        flag3c, RD8(self + 0x64u),
				        slot_count, entry_lr,
				        (int32_t)RD32(0x81426128u),
				        (int32_t)RD32(0x8142612cu),
				        fb_session_active(),
				        fb_session_generation(),
				        fb_exit_pending(), calls,
				        senran_ui_slot_guard_logged);
			continue;
		}
		const uint32_t slot = self + 0x300u +
		    (uint32_t)idx * 8u;
		if (!RD32(slot)) continue;
		const int flag64 = RD8(self + 0x64u);
		if (flag64) {
			const uint32_t table48 = RD32(self + 0x48u);
			const uint32_t self_vtable = RD32(self);
			const uint32_t slot9c =
			    (self_vtable & 3u) == 0 &&
			    self_vtable >= 0x81300000u &&
			    self_vtable < 0x81410000u
			        ? RD32(self_vtable + 0x9cu) : 0;
			if (table48 &&
			    fb_ui_slot_obj_ok(self, self_vtable,
			                      slot9c)) {
				c->r[0] = self;
				c->r[1] = table48 +
				    (uint32_t)idx * 12u;
				c->r[2] = slot;
				senran_ui_slot_call(
				    c, slot9c,
				    flag3c ? 0x81205905u
				           : 0x812059a1u);
				if (c->stop) break;
			} else if (senran_ui_slot_guard_should_log()) {
				fprintf(stderr,
				        "    freebattle ui-slot-guard: fn_81205850 this=%#x this-vtable=%#x desc=%#x start=%d count=%d i=%d idx=%d type=%d table48=%#x slot9c=%#x flag3c=%#x flag64=%d slot-count=%d lr=%#x scene=%d next=%d session=%d generation=%d pending=%d calls=%u log #%u -> replikasi, panggilan +0x9c diskip (anti call-to-0 lr812058af vc227)\n",
				        self, self_vtable, desc, start,
				        count, i, idx, RD8(entry + 7u),
				        table48, slot9c, flag3c, flag64,
				        slot_count, entry_lr,
				        (int32_t)RD32(0x81426128u),
				        (int32_t)RD32(0x8142612cu),
				        fb_session_active(),
				        fb_session_generation(),
				        fb_exit_pending(), calls,
				        senran_ui_slot_guard_logged);
			}
		}
		const int type = RD8(entry + 7u);
		const int dispatch_arg =
		    fb_ui_slot_dispatch_arg(type, i, flag3c);
		if (dispatch_arg < 0) continue;
		const uint32_t obj = RD32(slot);
		const uint32_t arg = RD32(slot + 4u);
		const uint32_t vtable =
		    obj && (obj & 3u) == 0 ? RD32(obj) : 0;
		const uint32_t slot8 =
		    (vtable & 3u) == 0 &&
		    vtable >= 0x81300000u &&
		    vtable < 0x81410000u
		        ? RD32(vtable + 8u) : 0;
		if (!fb_ui_slot_obj_ok(obj, vtable, slot8)) {
			if (senran_ui_slot_guard_should_log())
				fprintf(stderr,
				        "    freebattle ui-slot-guard: fn_81205850 this=%#x this-vtable=%#x desc=%#x start=%d count=%d i=%d idx=%d type=%d obj=%#x vtable=%#x slot8=%#x arg=%#x flag3c=%#x flag64=%d slot-count=%d lr=%#x scene=%d next=%d session=%d generation=%d pending=%d calls=%u log #%u -> replikasi, entri diskip (anti call-to-0 lr812058af vc227)\n",
				        self, RD32(self), desc, start,
				        count, i, idx, type, obj, vtable,
				        slot8, arg, flag3c, flag64,
				        slot_count, entry_lr,
				        (int32_t)RD32(0x81426128u),
				        (int32_t)RD32(0x8142612cu),
				        fb_session_active(),
				        fb_session_generation(),
				        fb_exit_pending(), calls,
				        senran_ui_slot_guard_logged);
			continue;
		}
		c->r[0] = obj;
		c->r[1] = arg;
		c->r[2] = (uint32_t)dispatch_arg;
		senran_ui_slot_call(
		    c, slot8,
		    type == 0 ? (flag3c ? 0x812058afu
		                        : 0x81205951u)
		    : type == 1 ? (flag3c ? 0x812058d1u
		                          : 0x81205983u)
		                : (flag3c ? 0x812058e7u
		                          : 0x81205971u));
		if (c->stop) break;
	}
	for (int i = 0; i < 15; i++) c->r[i] = saved[i];
	return 1;
}
/* Akhir battle guest vc220 (decode audit-break-ui-nk):
 * parent scene11 fn_8113aa18 state+0x24, sub=parent+0x28
 * mode+8, substate+0x198978, flag+0x1989a0, evflag
 * sub+0x18f6b8. next=15 hanya dari parent state4
 * fn_8113a910. Capture parent per generasi sesi +
 * log transisi fb-end + trigger guest per state macet
 * (fb_end_trigger_decide, sekali per signature state): gate
 * HP asli<=0 + 180 guest-frame state diam, atau gate
 * UNKNOWN/ALIVE-PARTIAL sesudah pernah ALIVE penuh
 * (log T820 fresh vc220 white screen tanpa mod/DLC,
 * KO tidak pernah terbaca) + 450 guest-frame state
 * akhir diam. */
void fn_8113ac00(Cpu *c);   /* callback handshake child parent state3 */
static uint32_t senran_fb_battle_parent;
static int senran_fb_battle_parent_gen = -1;
static void senran_fb_end_tick(Cpu *c);
int recomp_hook_senran_battle_parent(Cpu *c) { /* fn_8113aa18 entry */
	/* Subobjek INLINE parent+0x28: kata di +0x28 adalah
	 * vtable sub sendiri, BUKAN pointer ke subobjek.
	 * Deref lama RD32(RD32(parent+0x28)) membaca entry
	 * pertama vtable sub (0x81130357) dan membandingkannya
	 * ke alamat vtable, jadi capture tidak pernah sah di
	 * vc221/vc222/vc226 (nol log fb-end di HP). */
	if (fb_session_active() && c->r[0]) {
		const uint32_t parent = c->r[0];
		const uint32_t parent_vtable = RD32(parent);
		const uint32_t sub = fb_battle_sub_addr(parent);
		const uint32_t sub_word = RD32(sub);
		if (fb_battle_parent_capture_ok(parent, parent_vtable,
		                                sub_word)) {
			if (senran_fb_battle_parent != parent ||
			    senran_fb_battle_parent_gen !=
			        fb_session_generation())
				fprintf(stderr,
				        "    freebattle fb-end: parent battle=%#x sub-inline=%#x generation=%d tertangkap (vtable parent=%#x sub-word=%#x sah, layout inline parent+0x28)\n",
				        parent, sub, fb_session_generation(),
				        parent_vtable, sub_word);
			senran_fb_battle_parent = parent;
			senran_fb_battle_parent_gen =
				fb_session_generation();
		} else {
			static int reject_gen = -1;
			static uint32_t reject_parent;
			if (reject_gen != fb_session_generation() ||
			    reject_parent != parent) {
				reject_gen = fb_session_generation();
				reject_parent = parent;
				fprintf(stderr,
				        "    freebattle fb-end diag: hook parent terpanggil tetapi capture DITOLAK generation=%d this=%#x vtable=%#x sub-inline=%#x sub-word=%#x pstate=%d scene=%d next=%d (harap vtable=%#x sub-word=%#x)\n",
				        reject_gen, parent, parent_vtable,
				        sub, sub_word,
				        (int32_t)RD32(parent +
				                      FB_BATTLE_PARENT_STATE_OFF),
				        (int32_t)RD32(0x81426128u),
				        (int32_t)RD32(0x8142612cu),
				        FB_BATTLE_PARENT_VTABLE,
				        FB_BATTLE_SUB_VTABLE);
			}
		}
	}
	/* Tick fb-end di begin-frame (senran_swap), bukan di
	 * sini: parent state2 return=2 bisa men-suspend update
	 * parent selama child jalan, tepat di state macet
	 * mode4/mode9 yang mau ditrigger. Capture tetap di
	 * sini (terpanggil minimal state0/1). */
	return 0;
}

/* Diag log-saja animasi menang/Break (audit-animasi-menang-
 * break-g85-20261223): mode6 flag0x80000=0 tidak pernah masuk
 * sub6 pose action0x12, dan cut-in tipe10 state2 menahan
 * sub3; field penahan persis belum pernah tercatat di HP.
 * Nol tulis guest, nol ubah flow/gate: catat antrean cut-in
 * O=sub+0x85c90 (busy/state/kind/slot tipe+cast/byte
 * O+0x10ad-0x10af/float O+0x10a8), byte global 0x819b8f4c,
 * byte ctrl+0x138 0x819b9cb4 (sub3 flag=1 bisa melewati
 * pose), flag 0x80000, dan gauge pakaian cast slot0
 * +0x168/+0x16c (fn_810c539a: ratio<0,66 Break tahap1
 * tipe29, <0,33 tahap2 tipe30, HP<=0 Break full
 * ee662(4)+tipe17). Log berikutnya memutuskan fix akar:
 * byte10ad, cast-action15, atau animasi cast tidak selesai;
 * jangan paksa antrean kosong/majukan substate. */
static void senran_fb_mode6_diag_log(uint32_t sub, int generation,
                                     int sub978, const char *stage) {
	const uint32_t o = sub + 0x85c90u;
	const uint32_t cast0 = RD32(o + 0x754u);
	fprintf(stderr,
	        "    freebattle fb-end diag-mode6: gen=%d stage=%s sub978=%d flag80000=%d byte138=%u byte8f4c=%u O=%#x busy=%u O+1=%u O+3=%u state71c=%d kind6dc=%d mulai6d8=%d cast18=%#x slot-tipe=%d/%d/%d/%d slot-cast0=%#x gauge168=%.1f/%.1f float10a8=%.3f byte10ad=%u byte10ae=%u byte10af=%u talk37c=%#x (log-saja animasi menang/Break, nol tulis guest)\n",
	        generation, stage, sub978,
	        !!(RD32(0x8199289cu) & 0x80000u),
	        RD8(0x819b9cb4u), RD8(0x819b8f4cu), o,
	        RD8(o), RD8(o + 1u), RD8(o + 3u),
	        (int32_t)RD32(o + 0x71cu),
	        (int32_t)RD32(o + 0x6dcu),
	        (int32_t)RD32(o + 0x6d8u), RD32(o + 0x18u),
	        (int32_t)RD32(o + 0x750u),
	        (int32_t)RD32(o + 0x750u + 0x154u),
	        (int32_t)RD32(o + 0x750u + 2u * 0x154u),
	        (int32_t)RD32(o + 0x750u + 3u * 0x154u), cast0,
	        cast0 ? (double)rdf(cast0 + 0x168u) : 0.0,
	        cast0 ? (double)rdf(cast0 + 0x16cu) : 0.0,
	        (double)rdf(o + 0x10a8u), RD8(o + 0x10adu),
	        RD8(o + 0x10aeu), RD8(o + 0x10afu),
	        RD32(sub + 0x1985f8u + 0x37cu));
}
static void senran_fb_end_tick(Cpu *c) {
	const int current = (int32_t)RD32(0x81426128u);
	const int next = (int32_t)RD32(0x8142612cu);
	if (!fb_session_active() || fb_exit_pending() ||
	    current != FB_SESSION_SCENE_BATTLE || next != -1)
		return;
	const int end_evidence = senran_fb_end_evidence();
	const int generation = fb_session_generation();
	static int alive_seen_gen = -1, alive_streak;
	static int unknown_stuck_frames;
	if (end_evidence == FB_END_EVIDENCE_ALIVE) {
		alive_seen_gen = generation;
		alive_streak++;
		/* ALIVE berkelanjutan = battle hidup sah lagi,
		 * hitungan UNKNOWN batal. Flicker ALIVE singkat
		 * (<30 frame, cast reuse) tidak me-reset, sama
		 * aturan lama. Dicatat walau
		 * parent belum tertangkap. */
		if (alive_streak >= 30)
			unknown_stuck_frames = 0;
	} else {
		alive_streak = 0;
	}
	if (senran_fb_battle_parent_gen != generation ||
	    !senran_fb_battle_parent)
		return;
	const uint32_t parent = senran_fb_battle_parent;
	const uint32_t sub = fb_battle_sub_addr(parent);
	if (!fb_battle_parent_capture_ok(parent, RD32(parent),
	                                 RD32(sub)))
		return;
	const int pstate =
		(int32_t)RD32(parent + FB_BATTLE_PARENT_STATE_OFF);
	const int mode = (int32_t)RD32(sub + 8u);
	const int prev = (int32_t)RD32(sub + 0xcu);
	const int sub978 = (int32_t)RD32(sub + 0x198978u);
	const uint32_t flag = RD32(sub + 0x1989a0u);
	const uint32_t evflag = RD32(sub + 0x18f6b8u);
	const uint32_t ctrl = 0x819b9b7cu;
	const int flow_count = (int32_t)RD32(ctrl + 0x40u);
	const int flow_index = (int32_t)RD32(ctrl + 0x48u);
	const uint32_t flow_base = RD32(ctrl + 0x11cu);
	const int flow_type = flow_base && flow_index >= 0 &&
		flow_index < flow_count
		? (int16_t)RD16(flow_base +
		                (uint32_t)flow_index * 8u) : -999;
	static int last_gen = -1, last_pstate, last_mode, last_sub978;
	static uint32_t last_flag, last_evflag;
	static int ko_stuck_frames;
	/* Trigger sekali per signature state, bukan sekali per
	 * generasi: handshake/evbit/mode9-sub1 yang sah tidak
	 * boleh memakai jatah mode6/mode9-sub4 sesudahnya
	 * (white macet, sim audit-mesin-freebattle-20261223).
	 * Signature lepas saat pstate/mode/substate pindah, jadi
	 * state yang sama macet lagi sesudah progres boleh
	 * trigger lagi sesudah hitungan stuck penuh. */
	static int triggered_gen = -1, triggered_pstate;
	static int triggered_mode, triggered_sub978;
	static int mode6_complete_gen = -1, mode6_complete_frames;
	static int diag_gen = -1, diag_pstate, diag_mode, diag_sub978;
	const int alive_seen = alive_seen_gen == generation;
	const int state_changed = generation != last_gen ||
		pstate != last_pstate || mode != last_mode ||
		sub978 != last_sub978;
	const int changed = state_changed || flag != last_flag ||
		evflag != last_evflag;
	if (state_changed) {
		ko_stuck_frames = 0;
		unknown_stuck_frames = 0;
		triggered_gen = -1;
	} else if (end_evidence == FB_END_EVIDENCE_KO) {
		ko_stuck_frames++;
	} else if (alive_seen &&
	           (end_evidence == FB_END_EVIDENCE_UNKNOWN ||
	            end_evidence == FB_END_EVIDENCE_ALIVE_PARTIAL)) {
		unknown_stuck_frames++;
	}
	if (changed) {
		last_gen = generation; last_pstate = pstate;
		last_mode = mode; last_sub978 = sub978;
		last_flag = flag; last_evflag = evflag;
		/* Flag/evflag bisa berkedip tiap frame di state yang
		 * sama; itu bukan progres flow dan tidak boleh
		 * me-reset hitungan macet. Hanya pstate/mode/
		 * substate/generasi yang memulai hitungan baru
		 * (di atas). */
		fprintf(stderr,
		        "    freebattle fb-end: gen=%d parent=%#x pstate=%d mode=%d prev=%d sub978=%d flag=%#x evflag=%#x flow=%d/%d type=%d evidence=%s alive-seen=%d global-B=%#x\n",
		        generation, parent, pstate, mode, prev,
		        sub978, flag, evflag, flow_index, flow_count,
		        flow_type, fb_end_evidence_name(end_evidence),
		        alive_seen, RD32(FB_UI_GLOBAL_B_ADDR));
		if (state_changed && pstate == 2 && mode == 6)
			senran_fb_mode6_diag_log(sub, generation, sub978,
			                         "masuk-substate");
	}
	const int end_gate = end_evidence == FB_END_EVIDENCE_KO
		? FB_END_GATE_KO
		: alive_seen &&
		  (end_evidence == FB_END_EVIDENCE_UNKNOWN ||
		   end_evidence == FB_END_EVIDENCE_ALIVE_PARTIAL)
			? FB_END_GATE_UNKNOWN_AFTER_ALIVE
			: FB_END_GATE_NONE;
	const int stuck_frames = end_gate == FB_END_GATE_KO
		? ko_stuck_frames : unknown_stuck_frames;
	const char *const gate_reason =
		end_gate == FB_END_GATE_KO
			? "sesudah HP asli<=0"
			: "evidence UNKNOWN/PARTIAL sesudah ALIVE tanpa KO terbaca";
	int action = fb_end_trigger_decide(
	    pstate, mode, prev, sub978, flag, evflag, flow_index,
	    flow_count, flow_type, end_gate,
	    stuck_frames, triggered_gen == generation &&
	    triggered_pstate == pstate && triggered_mode == mode &&
	    triggered_sub978 == sub978);
	/* Animasi akhir: pulihkan flag sekuens guest yang
	 * hilang di flow sintetis, biarkan cutin+pose guest
	 * jalan, potong hanya sesudah pose ditahan sub8.
	 * Aksi mode6 lama (pstate4 di sub3 60f) diganti
	 * fb_end_animation_decide; fallback 600f tetap ada. */
	static int freeze_clear_gen = -1;
	const uint32_t end_flag_word = RD32(SENRAN_FB_END_FLAG_ADDR);
	const int anim_action = fb_end_animation_decide(
	    pstate, mode, prev, sub978, evflag, flow_index,
	    flow_count, flow_type,
	    senran_fb_enemy_ko_clean_gen == generation,
	    !!(end_flag_word & SENRAN_FB_END_FLAG_BIT),
	    RD8(sub + 0x85c90u), (int32_t)RD32(sub + 0x863e0u),
	    RD8(sub + 0x86d3du), ko_stuck_frames, 0);
	if (anim_action == FB_END_MODE6_SET_FLAG ||
	    anim_action == FB_END_MODE6_POSE_COMPLETE ||
	    anim_action == FB_END_MODE6_COMPLETE ||
	    (anim_action == FB_END_MODE6_CLEAR_FREEZE &&
	     freeze_clear_gen != generation))
		action = anim_action;
	/* Sesudah mode6-complete pstate2->4, guest state4 harus
	 * cleanup + menulis next sendiri. Bila gate state4 macet
	 * >180 frame, log sekali saja dan JANGAN force next12
	 * (vc228: next12 langsung meninggalkan parent hidup,
	 * efek scene12, UI rusak, FC). Log ini membuktikan gate
	 * mana yang menahan sebelum variabel berikutnya. */
	if (mode6_complete_gen == generation && pstate == 4) {
		if (++mode6_complete_frames == 181)
			fprintf(stderr,
			        "    freebattle fb-end diag: gen=%d mode6-complete pstate4 macet %d frame next=%d mode=%d prev=%d sub978=%d flag=%#x evflag=%#x flow=%d/%d type=%d global-B=%#x, TIDAK force next12 (guest cleanup belum menulis next)\n",
			        generation, mode6_complete_frames, next,
			        mode, prev, sub978, flag, evflag,
			        flow_index, flow_count, flow_type,
			        RD32(FB_UI_GLOBAL_B_ADDR));
	} else if (mode6_complete_gen == generation) {
		mode6_complete_frames = 0;
	}
	if (action == FB_END_NONE) {
		/* State akhir tidak dikenal sudah lama macet:
		 * jangan paksa exit, log sekali per state supaya
		 * log HP berikutnya membuktikan state sebenarnya.
		 * KO 180 frame (mode6 vc227 dulu diam tanpa diag
		 * karena diag hanya gate UNKNOWN), UNKNOWN 450. */
		if (!(mode == 6 &&
		      senran_fb_enemy_ko_clean_gen == generation) &&
		    ((end_gate == FB_END_GATE_KO &&
		      ko_stuck_frames >= FB_END_STUCK_FRAMES) ||
		     (end_gate == FB_END_GATE_UNKNOWN_AFTER_ALIVE &&
		      unknown_stuck_frames >=
		          FB_END_UNKNOWN_STUCK_FRAMES)) &&
		    (diag_gen != generation || diag_pstate != pstate ||
		     diag_mode != mode || diag_sub978 != sub978)) {
			diag_gen = generation; diag_pstate = pstate;
			diag_mode = mode; diag_sub978 = sub978;
			fprintf(stderr,
			        "    freebattle fb-end diag: gen=%d evidence=%s macet %d frame parent pstate=%d mode=%d prev=%d sub978=%d flag=%#x evflag=%#x flow=%d/%d type=%d bukan state akhir dikenal, TIDAK dipaksa exit\n",
			        generation,
			        fb_end_evidence_name(end_evidence),
			        stuck_frames, pstate, mode, prev, sub978,
			        flag, evflag, flow_index, flow_count,
			        flow_type);
		}
		return;
	}
	triggered_gen = generation; triggered_pstate = pstate;
	triggered_mode = mode; triggered_sub978 = sub978;
	if (action == FB_END_EVBIT0) {
		WR32(sub + 0x18f6b8u, evflag | 1u);
		fprintf(stderr,
		        "    freebattle fb-end trigger: gen=%d mode4 macet %d frame %s evidence=%s, evflag %#x -> %#x (guest mode8 flow++ type6 mode9 next15 redirect12)\n",
		        generation, stuck_frames, gate_reason,
		        fb_end_evidence_name(end_evidence), evflag,
		        evflag | 1u);
	} else if (action == FB_END_HANDSHAKE) {
		fprintf(stderr,
		        "    freebattle fb-end trigger: gen=%d parent3/mode10sub2 handshake macet %d frame %s evidence=%s flag=%#x, panggil fn_8113ac00(parent)\n",
		        generation, stuck_frames, gate_reason,
		        fb_end_evidence_name(end_evidence), flag);
		uint32_t saved[16];
		for (int i = 0; i < 16; i++) saved[i] = c->r[i];
		c->r[0] = parent; c->r[14] = 0x8113aa18u;
		fn_8113ac00(c);
		for (int i = 0; i < 16; i++) c->r[i] = saved[i];
	} else if (action == FB_END_MODE9_ADVANCE) {
		WR32(sub + 0x198978u, (uint32_t)(sub978 + 1));
		fprintf(stderr,
		        "    freebattle fb-end trigger: gen=%d mode9 substate %d -> %d (wait audio/byte macet %d frame %s evidence=%s, flow guest lanjut)\n",
		        generation, sub978, sub978 + 1, stuck_frames,
		        gate_reason, fb_end_evidence_name(end_evidence));
	} else if (action == FB_END_PARENT4_WAIT) {
		/* Parent state4 = gate fn_811b81d0/fn_8104f812
		 * menahan cleanup fn_8113068c + fn_8113a910 +
		 * return3 (tbh fn_8113aa18 idx4=0x8113aa82).
		 * Next12 paksa lama kelas bug vc225: parent hidup
		 * di scene12, cleanup telat menulis next15 dari
		 * scene12 (hijack mission-select, sim
		 * audit-mesin-freebattle-20261223). Diag log-saja
		 * sekali per signature: field gate audio mgr
		 * 0x818269b8 (+0xc/+0x38/+0x3c fn_8104f812) +
		 * flag sub+0x1989c8, nol tulis guest, nol pending.
		 * Gate membuka -> guest cleanup+next+return3,
		 * redirect/pending biasa menyelesaikan exit. */
		fprintf(stderr,
		        "    freebattle fb-end diag: gen=%d parent state4 macet %d frame %s evidence=%s mode=%d prev=%d sub978=%d flag=%#x flag1989c8=%#x evflag=%#x flow=%d/%d type=%d audio-mgr-c=%#x audio38=%d audio3c=%d global-B=%#x, TIDAK force next12/pending (gate cleanup guest menahan)\n",
		        generation, stuck_frames, gate_reason,
		        fb_end_evidence_name(end_evidence), mode, prev,
		        sub978, flag, RD32(sub + 0x1989c8u), evflag,
		        flow_index, flow_count, flow_type,
		        RD32(0x818269b8u + 0xcu),
		        (int32_t)RD32(0x818269b8u + 0x38u),
		        (int32_t)RD32(0x818269b8u + 0x3cu),
		        RD32(FB_UI_GLOBAL_B_ADDR));
	} else if (action == FB_END_MODE6_SET_FLAG) {
		/* Musuh KO pemain hidup di mode4/mode6-sub0:
		 * set bit yang flow scene normal setel sebelum
		 * battle akhir. Guest lalu fade45, sub2 clear
		 * byte beku cutin, sub3 drain, sub6 pose/kamera,
		 * sub7, sub8. ActTalk sesi dilewati jadi talk
		 * akhir return0, tanpa dialog/result/EXP/save. */
		WR32(SENRAN_FB_END_FLAG_ADDR,
		     end_flag_word | SENRAN_FB_END_FLAG_BIT);
		senran_fb_end_flag_host_gen = generation;
		fprintf(stderr,
		        "    freebattle animasi-akhir: gen=%d musuh KO pemain hidup mode=%d prev=%d sub978=%d flag80000 %#x -> %#x byte138=%u freeze10ad=%u antrean busy=%u aktif=%d berikut=%d, guest sub2-clear-cutin-sub6-pose-sub7-sub8 jalan (bukan white sub3 potong vc227)\n",
		        generation, mode, prev, sub978, end_flag_word,
		        RD32(SENRAN_FB_END_FLAG_ADDR),
		        RD8(0x819b9cb4u), RD8(sub + 0x86d3du),
		        RD8(sub + 0x85c90u),
		        (int32_t)RD32(sub + 0x863e0u),
		        (int32_t)RD32(sub + 0x86534u));
	} else if (action == FB_END_MODE6_CLEAR_FREEZE) {
		/* Flag terlambat/H1: byte beku cutin masih 1 di
		 * sub3. Clear persis tulisan guest sub2
		 * 0x8113283e, sekali per generasi, lalu pump
		 * guest menyelesaikan cutin10->17 sendiri. */
		fprintf(stderr,
		        "    freebattle animasi-akhir: gen=%d mode6 sub3 macet %d frame freeze10ad=%u->0 ac=%u ae=%u kind=%d cast=%#x slotCast=%#x timer10a8=%.3f antrean busy=%u aktif=%d mulai=%d state=%#x berikut=%d byte138=%u, cutin dibiarkan menguras bukan exit\n",
		        generation, stuck_frames, RD8(sub + 0x86d3du),
		        RD8(sub + 0x86d3cu), RD8(sub + 0x86d3eu),
		        (int32_t)RD32(sub + 0x8636cu),
		        RD32(sub + 0x85ca8u), RD32(sub + 0x863e4u),
		        (double)rdf(sub + 0x86d38u),
		        RD8(sub + 0x85c90u),
		        (int32_t)RD32(sub + 0x863e0u),
		        (int32_t)RD32(sub + 0x86368u),
		        RD32(sub + 0x863acu),
		        (int32_t)RD32(sub + 0x86534u),
		        RD8(0x819b9cb4u));
		WR8(sub + 0x86d3du, 0);
		freeze_clear_gen = generation;
	} else if (action == FB_END_MODE6_POSE_COMPLETE ||
	           action == FB_END_MODE6_COMPLETE) {
		/* Pose: sub6 action0x12+kamera dan sub7 antrean
		 * kosong sudah jalan, sub8 ditahan 180f supaya
		 * pose terlihat tanpa menunggu tombol guest.
		 * Fallback: sub2/sub3/sub7 macet 600f. Keduanya
		 * pstate=4 saja; guest cleanup+next+return3,
		 * redirect+pending ke Nirkabel. Jangan next12
		 * (vc228 parent hidup scene12) dan jangan arm
		 * pending di sini (redirect menolak bila armed). */
		fprintf(stderr,
		        "    freebattle animasi-akhir: gen=%d %s mode6 prev=%d sub978=%d macet %d frame evidence=%s evflag=%#x flow=%d/%d type=%d flag80000=%d byte138=%u freeze10ad=%u antrean busy=%u aktif=%d mulai=%d state=%#x berikut=%d global-B=%#x, pstate 2->4 guest complete sesudah animasi (cleanup+next+return3, TANPA next12/pending/result/panel)\n",
		        generation,
		        action == FB_END_MODE6_POSE_COMPLETE
		            ? "pose-selesai-sub8-tahan180"
		            : "fallback-macet600",
		        prev, sub978, stuck_frames,
		        fb_end_evidence_name(end_evidence), evflag,
		        flow_index, flow_count, flow_type,
		        !!(end_flag_word & SENRAN_FB_END_FLAG_BIT),
		        RD8(0x819b9cb4u), RD8(sub + 0x86d3du),
		        RD8(sub + 0x85c90u),
		        (int32_t)RD32(sub + 0x863e0u),
		        (int32_t)RD32(sub + 0x86368u),
		        RD32(sub + 0x863acu),
		        (int32_t)RD32(sub + 0x86534u),
		        RD32(FB_UI_GLOBAL_B_ADDR));
		senran_fb_mode6_diag_log(sub, generation, sub978,
		                         "trigger-pstate4");
		mode6_complete_gen = generation;
		mode6_complete_frames = 0;
		WR32(parent + FB_BATTLE_PARENT_STATE_OFF, 4u);
	}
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
/* Roster dressing DLC (2026-12-21): mask siap per karakter,
 * bit pl = toggle DLC ON + registrasi atomik karakter itu
 * (ready flag repatch.h via fb_*_ready). OFF/gagal/mod yang
 * membatalkan karakter = bit 0. Logika murni di dlc_dressing.h;
 * bukti audit-dressing-roster-dlc + audit-dressing-saveoff. */
static uint64_t senran_dlc_ready_mask(const char *fs) {
	if (!repatch_dlc_toggle_enabled ||
	    !repatch_dlc_toggle_enabled(fs ? fs : "fs"))
		return 0;
	uint64_t mask = 0;
	if (fb_daidoji_ready()) mask |= 1ull << 25;
	if (fb_rin_ready()) mask |= 1ull << 26;
	if (fb_ayame_ready()) mask |= 1ull << 28;
	if (fb_ayane29_ready()) mask |= 1ull << 29;
	if (fb_sonsaku_ready()) mask |= 1ull << 30;
	if (fb_ryofu_ready()) mask |= 1ull << 31;
	if (fb_kanu_ready()) mask |= 1ull << 32;
	if (fb_naraku_ready()) mask |= 1ull << 33;
	if (fb_kagura_ready()) mask |= 1ull << 34;
	return mask;
}
/* Owned dress karakter DLC (418+master) pemilik siap:
 * validator equip guest tidak mereset dress pilihan daftar
 * Kostum kategori1 / tuple default NK. Available
 * 70+master sengaja TIDAK dibuka (tidak bocor ke shop).
 * Di-refresh di stagec + sebelum builder kategori1
 * (registrasi bisa baru lengkap sesudah stagec). OFF/
 * tidak siap: nol tulis. Return jumlah flag disetel. */
static int senran_dlc_refresh_dress_owned(uint64_t ready_mask,
                                          const char *where) {
	int set = 0;
	for (int i = 0; i < DLC_DRESSING_DRESS_N; i++) {
		const int master = dlc_dressing_dress_master[i];
		if (!dlc_dressing_dress_master_ready(ready_mask,
		                                     master))
			continue;
		const int flag = 418 + master;
		const uint32_t addr =
			senran_dlc_stagec_flag_addr(flag);
		const uint32_t bit =
			senran_dlc_stagec_flag_bit(flag);
		const uint32_t word = RD32(addr);
		if (!(word & bit)) {
			WR32(addr, word | bit);
			set++;
		}
	}
	if (set)
		fprintf(stderr,
		        "    dlc-dress-owned: %s set=%d ready-mask=%#llx (owned 418+master dress DLC siap Uniform21/23/24/25 Ninja66/68-73 FreeCos164/166; available shop ditahan)\n",
		        where, set, (unsigned long long)ready_mask);
	return set;
}
/* Refresh flag unlock karakter DLC dari ready_mask di titik
 * pakai (vc212 scroll Ganti Karakter berhenti Ayame28 walau
 * dlc-roster count25->32 added7 ready 25,26,28-34): grid
 * navigasi fn_811bce96 bound cursor 34 tetapi melewati
 * karakter flag-nya 0, dan flag29-34 bisa masih 0 di sana
 * (guest clear 28-34 tiap load; registrasi/mod-overlay bisa
 * baru lengkap sesudah hook stagec fn_8107de10 menyetel
 * flag). Roster list/count saja tidak cukup. Siap -> set,
 * tidak siap -> clear, bit base/Sayuri/kostum utuh.
 * vc213: flag sudah disetel stagec (dlc-saveoff set=9 x2,
 * kategori0 guest count30->24 membuktikan flag29-34
 * terbaca di dressing sesudah battle), jadi refresh di
 * sini nol perubahan dan log hanya-saat-berubah = nol
 * baris, aktivasi tidak terlihat. Return jumlah bit
 * diubah; words_out/set_out/clear_out untuk log aktivasi
 * pemanggil. Log perubahan tetap di sini. */
static int senran_dlc_refresh_unlock_flags(uint64_t ready_mask,
                                           const char *where,
                                           uint32_t words_out[2],
                                           int *set_out,
                                           int *clear_out) {
	uint32_t words[2] = {
		RD32(SENRAN_DLC_STAGEC_FLAG_BASE),
		RD32(SENRAN_DLC_STAGEC_FLAG_BASE + 4u),
	};
	const uint32_t before[2] = { words[0], words[1] };
	int set = 0, cleared = 0;
	const int changed = dlc_dressing_unlock_flags(
		ready_mask, words, &set, &cleared);
	if (words[0] != before[0])
		WR32(SENRAN_DLC_STAGEC_FLAG_BASE, words[0]);
	if (words[1] != before[1])
		WR32(SENRAN_DLC_STAGEC_FLAG_BASE + 4u, words[1]);
	if (words_out) {
		words_out[0] = words[0];
		words_out[1] = words[1];
	}
	if (set_out) *set_out = set;
	if (clear_out) *clear_out = cleared;
	if (changed)
		fprintf(stderr,
		        "    dlc-grid-flags: %s ready-mask=%#llx flag set=%d clear=%d word=%#x/%#x->%#x/%#x (grid fn_811bce96 skip flag0; refresh di titik pakai, bukan hanya stagec)\n",
		        where, (unsigned long long)ready_mask, set,
		        cleared, before[0], before[1], words[0],
		        words[1]);
	return changed;
}
/* Sanitasi save di titik stageC: sesudah fn_8107de10 asli,
 * sebelum validator equip + selected-check guest di
 * fn_8107df42. Flag karakter siap disetel (kategori0 dressing
 * + selected persisten ON bergantung flag ini; guest meng-clear
 * 28-34 tiap load), flag tidak siap di-clear termasuk
 * Daidoji25/Rin26 yang persisten di file save (roster builder
 * guest memuat mereka dari flag walau DLC OFF -> preview
 * descriptor placeholder). Selected/partner/current basi
 * karakter tidak siap -> aman (10/-1/10), guard header save
 * persis. Record equip + preset tidak disentuh (inert,
 * byte-identik). Tulis RAM bisa ikut autosave guest, sama
 * kelasnya dengan clear EVD guest sendiri; flag/karakter
 * dipulihkan di sini saat ON lagi, equip FreeCos yang sudah
 * direset validator lalu ter-autosave tidak dipulihkan.
 * Registrasi filename terbukti selesai jauh sebelum
 * fn_8107de10 (repatch.h), jadi mask di sini final; bila
 * urutan itu berubah, gagalnya tertutup (karakter ditahan,
 * selected reset) bukan crash. */
#define SENRAN_SAVE_BASE 0x81933e90u
static void senran_dlc_save_sanitize(uint64_t ready_mask, uint32_t ra) {
	const uint32_t header = RD32(SENRAN_SAVE_BASE);
	int32_t selected = (int32_t)RD32(SENRAN_SAVE_BASE + 0xcu);
	int32_t partner1 = (int32_t)RD32(SENRAN_SAVE_BASE + 0x10u);
	int32_t partner2 = (int32_t)RD32(SENRAN_SAVE_BASE + 0x14u);
	int16_t current = (int16_t)RD16(SENRAN_SAVE_BASE + 0x39e8cu);
	const int32_t sel0 = selected, p10 = partner1, p20 = partner2;
	const int16_t cur0 = current;
	const int fields = dlc_dressing_save_sanitize(
		header, ready_mask, &selected, &partner1, &partner2,
		&current);
	if (fields) {
		if (selected != sel0)
			WR32(SENRAN_SAVE_BASE + 0xcu, (uint32_t)selected);
		if (partner1 != p10)
			WR32(SENRAN_SAVE_BASE + 0x10u, (uint32_t)partner1);
		if (partner2 != p20)
			WR32(SENRAN_SAVE_BASE + 0x14u, (uint32_t)partner2);
		if (current != cur0)
			WR16(SENRAN_SAVE_BASE + 0x39e8cu, (uint16_t)current);
	}
	int flag_set = 0, flag_clear = 0;
	for (int i = 0; i < DLC_DRESSING_CHARS_N; i++) {
		const int pl = dlc_dressing_chars[i];
		const uint32_t addr = senran_dlc_stagec_flag_addr(pl);
		const uint32_t bit = senran_dlc_stagec_flag_bit(pl);
		const uint32_t word = RD32(addr);
		if (dlc_dressing_ready(ready_mask, pl)) {
			if (!(word & bit)) {
				WR32(addr, word | bit); flag_set++;
			}
		} else if (word & bit) {
			WR32(addr, word & ~bit); flag_clear++;
		}
	}
	static uint64_t logged_mask = ~0ull;
	if (fields || flag_set || flag_clear ||
	    __atomic_load_n(&logged_mask, __ATOMIC_RELAXED)
		    != ready_mask) {
		__atomic_store_n(&logged_mask, ready_mask,
		                 __ATOMIC_RELAXED);
		fprintf(stderr,
		        "    dlc-saveoff: ready-mask=%#llx flag set=%d clear=%d selected %d->%d partner %d/%d->%d/%d current %d->%d header=%#x ra=%#x (RAM sesudah fn_8107de10 sebelum validator guest, record equip utuh; OFF/gagal = karakter DLC tidak bisa dipilih)\n",
		        (unsigned long long)ready_mask, flag_set, flag_clear, sel0, selected,
		        p10, p20, partner1, partner2, cur0, current,
		        header, ra);
	}
}
/* v194 DLC tahap C: flag unlock runtime-only sesudah
 * fn_8107de10 (penulis flag guest: kosongkan range lalu
 * set/clear per entri). Hook int ini menjalankan fn asli
 * utuh dulu (guard thread-local anti rekursi), baru -- hanya
 * bila toggle dlc_patch_costume yang sama dengan tahap A/B
 * ON (kill switch .off termasuk, via repatch.h weak) --
 * menyetel flag available+owned terbukti (dlc_stagec.h:
 * FreeCos14-29,34,70-72,74-79,94-98 + hr85-94 + aksesori
 * 56 item idx daftar fn_8117191a) di RAM guest.
 * FreeCos73,80-93, Swim/Bura (bukan flag), canbadge
 * (enumerasi base tidak ada) ditahan. Flag kostum OFF =
 * tidak disentuh persis v193; sanitasi karakter DLC di atas
 * jalan juga saat OFF (flag25/26 clear + selected/partner/
 * current basi aman) supaya save patch/100% tidak membawa
 * Rin/Daidoji placeholder ke dressing saat DLC mati.
 * Return 1 = fn asli sudah dijalankan hook, jangan dua kali. */
int recomp_hook_senran_dlc_stagec(Cpu *c) {   /* fn_8107de10 entry; 1=sudah jalan */
	static _Thread_local int in_stagec;
	if (in_stagec) return 0;   /* panggilan asli dari hook ini */
	const uint32_t ra = c->r[14];
	in_stagec = 1;
	fn_8107de10(c);
	in_stagec = 0;
	if (c->stop) return 1;
	const char *fs = getenv("RECOMP_FS");
	/* Flag karakter siap + sanitasi tidak siap, sebelum
	 * validator/selected-check guest; juga saat OFF. */
	senran_dlc_save_sanitize(senran_dlc_ready_mask(fs), ra);
	if (!repatch_dlc_toggle_enabled ||
	    !repatch_dlc_toggle_enabled(fs ? fs : "fs"))
		return 1;   /* OFF: flag kostum persis v193 */
	/* CE0002: buka hanya rec2/3, dan hanya bila registrasi
	 * descriptor+AdvSpt+sp002+sp003 lengkap (id guest dinamis
	 * terpublikasi). Basis flag special 6569, rec2=6571
	 * rec3=6572. Bila fn_8107de10 berjalan sebelum registrasi
	 * filename, ini gagal tertutup; log HP harus membuktikan
	 * urutan registrasi -> flag -> menu. Rec lain terkunci. */
	if (repatch_dlc_ce0002_placement_id &&
	    repatch_dlc_ce0002_placement_id(fs ? fs : "fs", 250) >= 0 &&
	    repatch_dlc_ce0002_placement_id(fs ? fs : "fs", 251) >= 0) {
		int ce_changed = 0, ce_already = 0;
		for (int flag = 6571; flag <= 6572; flag++) {
			const uint32_t addr = senran_dlc_stagec_flag_addr(flag);
			const uint32_t bit = senran_dlc_stagec_flag_bit(flag);
			const uint32_t word = RD32(addr);
			if (word & bit) ce_already++;
			else { WR32(addr, word | bit); ce_changed++; }
		}
		fprintf(stderr,
		        "    dlc-ce0002: flag special rec2/3 6571/6572 set=%d already=%d ra=%#x (sesudah fn_8107de10, toggle DLC ON + registrasi lengkap; rec lain tidak dibuka, teks/sound/reward/save belum terbukti)\n",
		        ce_changed, ce_already, ra);
	}
	/* Kostum/rambut/aksesoris hanya dibuka bila registrasi
	 * filename gabungan sukses: toggle ON + patch absen/rusak
	 * tidak boleh membuka kostum tanpa descriptor chunk
	 * (equip crash). Gagal tertutup + log sekali. */
	if (!repatch_dlc_registration_ok ||
	    !repatch_dlc_registration_ok(fs ? fs : "fs")) {
		static int reg_logged;
		if (!__atomic_exchange_n(&reg_logged, 1,
		                         __ATOMIC_RELAXED))
			fprintf(stderr,
			        "    dlc-stagec: toggle ON tetapi registrasi filename gabungan belum/gagal: flag kostum TIDAK dibuka (gagal tertutup, cegah equip tanpa descriptor)\n");
		return 1;
	}
	int changed = 0, already = 0;
	for (int i = 0; i < SENRAN_DLC_STAGEC_N; i++) {
		const int id = senran_dlc_stagec_ids[i];
		const uint32_t addr = senran_dlc_stagec_flag_addr(id);
		const uint32_t bit = senran_dlc_stagec_flag_bit(id);
		const uint32_t word = RD32(addr);
		if (word & bit) already++;
		else { WR32(addr, word | bit); changed++; }
	}
	/* Dress karakter DLC: owned 418+master pemilik siap
	 * (termasuk NK normal24/25 flag442/443 + transform
	 * 164/166 flag582/584), supaya validator equip
	 * fn_8107ce7a tidak mereset tuple default NK maupun
	 * dress pilihan daftar Kostum kategori1. Available
	 * 70+master sengaja tidak dibuka: tidak bocor ke shop,
	 * enumerasi kategori1 dress Uniform/Ninja lewat
	 * injeksi hook builder, FreeCos90/92 lewat owned. */
	senran_dlc_refresh_dress_owned(senran_dlc_ready_mask(fs),
	                               "stagec");
	static int stagec_logged;
	/* v195 diagnostik DLC/botak: master table cosinfo guest
	 * [0x819b87d0] + flag hr85/FreeCos70 sesudah set, supaya log
	 * HP membedakan enumerasi berhenti <=144 vs master ditolak.
	 * Log saja, tidak mengubah guest. */
	fprintf(stderr,
	        "    dlc-stagec-diag: master-table=%#x avail214=%#x owned562=%#x avail851=%#x owned1051=%#x ra=%#x\n",
	        RD32(0x819b87d0u), RD32(senran_dlc_stagec_flag_addr(214)),
	        RD32(senran_dlc_stagec_flag_addr(562)),
	        RD32(senran_dlc_stagec_flag_addr(851)),
	        RD32(senran_dlc_stagec_flag_addr(1051)), ra);
	if (changed || !__atomic_exchange_n(&stagec_logged, 1, __ATOMIC_RELAXED))
		fprintf(stderr,
		        "    dlc-stagec: flags available+owned FreeCos14-29,34,70-72,74-79,94-98 hr85-94 aksesori56 set=%d already=%d total=%d ra=%#x (runtime-only sesudah fn_8107de10, toggle DLC ON; enumerasi gate available 70+master/766+hr/1166+acc, 73/80-93/Swim/Bura/canbadge ditahan, save/shop utuh)\n",
		        changed, already, SENRAN_DLC_STAGEC_N, ra);
	return 1;
}
/* Roster dressing/Ganti Karakter DLC: builder guest
 * fn_8116a508 hanya memuat 25/26/27 dari flag, tidak ada
 * cabang 28-34. Hook menjalankan builder asli utuh, lalu
 * append karakter siap yang belum ada (dedupe 25/26) dan
 * membuang karakter DLC tidak siap yang terlanjur masuk dari
 * flag save (OFF/gagal: roster tanpa DLC, entri base +
 * Sayuri27 persis). List obj+0x4e0 kapasitas48, count
 * obj+0x5f4 bit3-10, sentinel list[count]=0 dipertahankan
 * (pembaca guest membaca index<=count). Cursor awal builder
 * sudah lewat, jadi fn_8116a258/a3b0 dipanggil ulang persis
 * guest sesudah list berubah (keduanya hanya menulis field
 * turunan current save + list, bit11 +0x5f4, count utuh);
 * register pemanggil dipulihkan utuh. Tidak ada perubahan =
 * nol tulis, nol log. Return 1 = builder asli sudah jalan. */
int recomp_hook_senran_dlc_roster(Cpu *c) {   /* fn_8116a508 entry */
	static _Thread_local int in_roster;
	if (in_roster) return 0;
	const uint32_t obj = c->r[0];
	const char *fs = getenv("RECOMP_FS");
	const uint64_t ready_mask = senran_dlc_ready_mask(fs);
	/* Flag grid/builder di-refresh dulu: builder membaca
	 * flag25/26/27, grid misi skip flag0. */
	senran_dlc_refresh_unlock_flags(ready_mask, "roster-builder",
	                                NULL, NULL, NULL);
	in_roster = 1;
	fn_8116a508(c);
	in_roster = 0;
	if (c->stop || !obj) return 1;
	const uint32_t field = RD16(obj + 0x5f4u);
	const int count = (int)((field >> 3) & 0xffu);
	if (count > 47) {
		static int logged;
		if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED))
			fprintf(stderr,
			        "    dlc-roster: count=%d di luar kapasitas48, roster guest dibiarkan (gagal tertutup)\n",
			        count);
		return 1;
	}
	int16_t list[48];
	for (int i = 0; i < count; i++)
		list[i] = (int16_t)RD16(obj + 0x4e0u + (uint32_t)i * 2u);
	int added = 0, removed = 0;
	const int n = dlc_dressing_roster(list, count, 48, ready_mask,
	                                  &added, &removed);
	if (n < 0 || (!added && !removed)) {
		/* Log aktivasi pasti: builder vc211-vc213 hanya
		 * jalan saat load battle, tidak pernah di dressing;
		 * panggilan tanpa perubahan pun harus terlihat
		 * supaya urutan dressing-sesudah-battle terbukti
		 * dari log, bukan ditebak. */
		fprintf(stderr,
		        "    dlc-roster: builder obj=%#x count=%d added=%d removed=%d ready-mask=%#llx ra=%#x (tanpa perubahan list; aktivasi hook fn_8116a508)\n",
		        obj, count, added, removed,
		        (unsigned long long)ready_mask, c->r[14]);
		return 1;
	}
	for (int i = 0; i <= n; i++)   /* termasuk sentinel 0 */
		WR16(obj + 0x4e0u + (uint32_t)i * 2u, (uint16_t)list[i]);
	WR16(obj + 0x5f4u,
	     (uint16_t)((field & ~0x7f8u) | ((uint32_t)n << 3)));
	uint32_t saved_r[15];
	for (int i = 0; i < 15; i++) saved_r[i] = c->r[i];
	c->r[0] = obj; fn_8116a258(c);
	c->r[0] = obj; fn_8116a3b0(c);
	for (int i = 0; i < 15; i++) c->r[i] = saved_r[i];
	fprintf(stderr,
	        "    dlc-roster: count %d->%d added=%d removed=%d ready-mask=%#llx cursor=%d/%d (append siap 25/26 dedupe + 28-34, sentinel utuh, cursor dihitung ulang fn_8116a258/a3b0)\n",
	        count, n, added, removed, (unsigned long long)ready_mask,
	        (int16_t)RD16(obj + 0x59au),
	        (int16_t)RD16(obj + 0x5c4u));
	return 1;
}
/* Navigasi grid fn_811bce96 BUKAN dressing: decode
 * 2026-12-22, cluster 811b = mission select (ninmu_slct_bg01-04,
 * j_btn_l/r, j_arrow_l/r di init fn_811bcff0; kategori misi
 * obj+0x468 0-3 di fn_81158520). L/R di sana ganti karakter
 * misi, cursor obj+0x458
 * indeks tabel roster 35 entri (0x813ada58), bound 34
 * (fn_812283d4=1), tetapi karakter flag unlock-nya 0
 * dilewati. Refresh flag dari ready_mask persis sebelum
 * navigasi asli jalan (return 0), supaya Ayane29..True
 * Kagura34 yang registrasi-nya lengkap sesudah stagec
 * tidak berhenti di Ayame28. OFF/tidak siap flag di-clear:
 * grid base persis, placeholder tidak tampil. */
int recomp_hook_senran_dlc_grid_flags(Cpu *c) {   /* fn_811bce96 entry */
	const char *fs = getenv("RECOMP_FS");
	const uint64_t ready_mask = senran_dlc_ready_mask(fs);
	uint32_t words[2] = {0, 0};
	int set = 0, cleared = 0;
	const int changed = senran_dlc_refresh_unlock_flags(
		ready_mask, "grid-nav", words, &set, &cleared);
	/* Log aktivasi pasti (vc213 nol baris karena flag sudah
	 * benar dari stagec): 64 panggilan pertama selalu dilog
	 * dengan dir r1, cursor obj+0x458 sebelum navigasi,
	 * karakter tabel 0x813ada58[cursor], flag sesudah
	 * refresh, ready-mask. Nol baris di log berikut =
	 * fn_811bce96 memang tidak dipanggil input scroll
	 * Nelliel; baris ada + cursor Ayame28 wrap = flag/mask
	 * di baris itu penentunya. */
	static long grid_calls;
	const long call = __atomic_fetch_add(&grid_calls, 1,
	                                     __ATOMIC_RELAXED);
	if (dlc_dressing_grid_log_wanted(call, changed)) {
		const uint32_t obj = c->r[0];
		const int32_t cursor = obj
			? (int32_t)RD32(obj + 0x458u) : -1;
		const int32_t chr = (cursor >= 0 && cursor <= 34)
			? (int32_t)RD32(0x813ada58u +
			                (uint32_t)cursor * 4u)
			: -1;
		fprintf(stderr,
		        "    dlc-grid-flags: grid-nav call=%ld dir=%d cursor=%d char=%d ready-mask=%#llx flag set=%d clear=%d word=%#x/%#x obj=%#x ra=%#x (aktivasi hook fn_811bce96; scroll Ayame28->Ayane29..Kagura34 butuh flag29-34 set di word ini)\n",
		        call, (int32_t)c->r[1], cursor, chr,
		        (unsigned long long)ready_mask, set, cleared,
		        words[0], words[1], obj, c->r[14]);
	}
	return 0;   /* navigasi asli jalan utuh */
}
/* Pra/Pasca-Transformasi Ayame/Naraku/Kagura (video
 * vc214 True Kagura header hanya "Ganti"): gate guest
 * fn_8107bede(pl)=1 karakter satu-set untuk Jasmine20,
 * Sayuri27, Ayame28-Kagura34; builder slot fn_811965be
 * mode3 label "Ganti" + controller fn_8119be42 L/R
 * melewati halaman1/3 + fn_8119d306 gelapkan UI1/3
 * bila bede. Equip sentinel868 bukan penyebab menu
 * ini (guard sentinel terpisah di part loader).
 * Ayame/Naraku/Kagura Tenshin di data patch seperti
 * Daidoji/Rin (bede=0): return0 hanya ketiganya siap,
 * OFF/tidak siap/karakter lain fn asli persis
 * (Ayane/Sonsaku/Ryofu/Kan'u tanpa Tenshin tetap
 * satu-set). Log aktivasi sekali per karakter. */
int recomp_hook_senran_dlc_bede(Cpu *c) { /* fn_8107bede */
	const int pl = (int32_t)c->r[0];
	const char *fs = getenv("RECOMP_FS");
	if (!dlc_dressing_bede_override(
		    pl, senran_dlc_ready_mask(fs)))
		return 0;   /* fn asli jalan persis */
	static int logged[35];
	if (pl >= 0 && pl < 35 &&
	    !__atomic_exchange_n(&logged[pl], 1,
	                         __ATOMIC_RELAXED))
		fprintf(stderr,
		        "    dlc-bede: pl%d satu-set guest -> dua-set Pra/Pasca-Transformasi (Ayame/Naraku/Kagura Tenshin siap, gate fn_8107bede return0; OFF/tidak siap asli)\n",
		        pl);
	c->r[0] = 0;
	return 1;
}
/* Input dressing asli (decode 2026-12-22, audit roster
 * scroll input + screenshot vc214): list vertikal
 * fn_81197f76 dpad atas/bawah repeat mask1/4 cursor
 * obj+0x474 + offset obj+0x470 halaman9, bound count
 * obj+0x468. Kategori0 = panel Karakter (entri id
 * karakter, bukan uniform): filter lama count30->24
 * membuat scroll berhenti Ayame28; fix di hook builder
 * kategori0 di bawah mempertahankan DLC siap sampai
 * True Kagura34. Kiri/kanan mask8/2 varian obj+0x478;
 * L/R pressed mask0x100/0x200 -> state obj+0x45c
 * 0x12/0x13 (fn_81198332/fn_811986a6 sama).
 * Tidak ada jalur dressing yang memanggil fn_811bce96 (misi)
 * atau fn_8116b04c (panel). Hook entry ini: refresh flag
 * unlock dari ready-mask (gated, OFF=clear sama stagec) +
 * log aktivasi saat tuple berubah (maks128), supaya satu
 * siklus tes HP membedakan scroll list vs L/R vs panel.
 * Navigasi guest tidak diubah (return 0). */
int recomp_hook_senran_dlc_dressing_input(Cpu *c) {
	const uint32_t obj = c->r[0];
	if (!obj) return 0;
	static long calls, logged;
	static uint32_t last_obj;
	static int32_t last[5];
	const int32_t cur[5] = {
		(int32_t)RD32(obj + 0x44cu),   /* kategori */
		(int32_t)RD32(obj + 0x468u),   /* count list */
		(int32_t)RD32(obj + 0x470u),   /* offset scroll */
		(int32_t)RD32(obj + 0x474u),   /* cursor */
		(int32_t)RD32(obj + 0x45cu),   /* state, 0x12/0x13=L/R */
	};
	const long call = __atomic_fetch_add(&calls, 1,
	                                     __ATOMIC_RELAXED);
	int changed = obj != last_obj;
	for (int i = 0; i < 5; i++) changed |= cur[i] != last[i];
	if (!changed && call % 60) return 0;
	last_obj = obj;
	for (int i = 0; i < 5; i++) last[i] = cur[i];
	const char *fs = getenv("RECOMP_FS");
	const uint64_t ready_mask = senran_dlc_ready_mask(fs);
	uint32_t words[2] = {0, 0};
	int set = 0, cleared = 0;
	senran_dlc_refresh_unlock_flags(ready_mask, "dressing-input",
	                                words, &set, &cleared);
	if (changed &&
	    __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 128)
		fprintf(stderr,
		        "    dlc-dressing-input: call=%ld kat=%d count=%d offset=%d cursor=%d state=%#x ready-mask=%#llx flag set=%d clear=%d word=%#x/%#x obj=%#x ra=%#x (list fn_81197f76/98332/986a6; kat0 panel Karakter DLC siap sampai Kagura34, L/R state 0x12/0x13)\n",
		        call, cur[0], cur[1], cur[2], cur[3], cur[4],
		        (unsigned long long)ready_mask, set, cleared,
		        words[0], words[1], obj, c->r[14]);
	return 0;
}
/* Panel roster fn_8116b04c (update via fn_8116bdac state1):
 * dpad atas/bawah item obj+0x5f0, kiri/kanan mask8/2+repeat
 * cursor obj+0x59a wrap count obj+0x5f4 bit3-10, L/R
 * mask0x100/0x200 ganti tab mode obj+0x5ec 0-2 (bukan
 * karakter). Builder fn_8116a508 hanya di constructor
 * fn_8116d51e/fn_811abf72. Log aktivasi saat tuple berubah
 * (maks128) + refresh flag gated; navigasi asli utuh. */
int recomp_hook_senran_dlc_panel_nav(Cpu *c) {
	const uint32_t obj = c->r[0];
	if (!obj) return 0;
	static long calls, logged;
	static uint32_t last_obj;
	static int32_t last[4];
	const int32_t cur[4] = {
		(int32_t)(int16_t)RD16(obj + 0x5ecu),  /* mode/tab */
		(int32_t)(int16_t)RD16(obj + 0x5f0u),  /* item */
		(int32_t)(int16_t)RD16(obj + 0x59au),  /* cursor */
		(int32_t)((RD16(obj + 0x5f4u) >> 3) & 0xffu),
	};
	const long call = __atomic_fetch_add(&calls, 1,
	                                     __ATOMIC_RELAXED);
	int changed = obj != last_obj;
	for (int i = 0; i < 4; i++) changed |= cur[i] != last[i];
	if (!changed && call % 60) return 0;
	last_obj = obj;
	for (int i = 0; i < 4; i++) last[i] = cur[i];
	const char *fs = getenv("RECOMP_FS");
	const uint64_t ready_mask = senran_dlc_ready_mask(fs);
	senran_dlc_refresh_unlock_flags(ready_mask, "panel-nav",
	                                NULL, NULL, NULL);
	if (changed &&
	    __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 128)
		fprintf(stderr,
		        "    dlc-panel-nav: call=%ld mode=%d item=%d cursor=%d count=%d ready-mask=%#llx obj=%#x ra=%#x (fn_8116b04c; kiri/kanan cursor wrap count, L/R=tab mode)\n",
		        call, cur[0], cur[1], cur[2], cur[3],
		        (unsigned long long)ready_mask, obj, c->r[14]);
	return 0;
}
/* Panel Karakter dressing kategori0: builder fn_81196a14
 * kategori obj+0x44c, list obj+0x464 (kapasitas obj+0x46c
 * byte = 256 entri), count obj+0x468, cursor obj+0x474,
 * offset obj+0x470, karakter aktif obj+0x4d0. Entri =
 * id karakter tabel roster 35 gate flag + partner
 * (fn_81199cc0) + Sayuri27 dikecualikan fn_8107bf10;
 * BUKAN uniform (audit lama salah label, screenshot
 * vc214: list vertikal Karakter berhenti Ayame28,
 * cursor baris bawah, scrollbar, ghost nama basi).
 * Akar: filter lama membuang 29-34 SESUDAH builder dan
 * refresh UI ekor builder (fn_81196ef2 baris,
 * fn_81198c1e posisi cursor, fn_8119743c gambar nama)
 * selesai, count30->24 tanpa gambar ulang.
 * Fix: flag unlock di-refresh dari ready-mask SEBELUM
 * builder kategori0, jadi builder sendiri meng-enumerasi
 * DLC siap Ayane29..True Kagura34 (dan mengecualikan
 * tidak siap/OFF = base persis) dan refresh UI ekor
 * builder melihat count final. Sesudah builder, roster
 * murni hanya membuang DLC tidak siap yang terlanjur
 * masuk / append siap yang hilang (partner guest tetap
 * dieksklusi); bila list berubah, ekor list dibersihkan
 * dan refresh UI guest yang sama dijalankan ulang.
 * Kategori1 Kostum: owned dress DLC di-refresh sebelum
 * builder, sesudah builder dress Uniform/Ninja/FreeCos
 * karakter DLC siap diinjeksi (dlc_dressing_cat1_dress;
 * tabel guest tidak memuat master21-25/66-73), dress
 * pemilik tidak siap dibuang, refresh UI sama. Kategori
 * lain tidak disentuh. Return 1 = asli jalan. */
int recomp_hook_senran_dlc_dressing_cat0(Cpu *c) { /* fn_81196a14 */
	static _Thread_local int in_cat0;
	if (in_cat0) return 0;
	const uint32_t obj = c->r[0];
	const int category = obj ? (int32_t)RD32(obj + 0x44cu) : -1;
	const int is_cat0 = category == 0;
	const int is_cat1 = category == 1;
	const char *fs = getenv("RECOMP_FS");
	const uint64_t ready_mask = senran_dlc_ready_mask(fs);
	if (is_cat0)
		senran_dlc_refresh_unlock_flags(ready_mask,
		                                "dressing-cat0",
		                                NULL, NULL, NULL);
	if (is_cat1)
		senran_dlc_refresh_dress_owned(ready_mask,
		                               "dressing-cat1");
	in_cat0 = 1;
	fn_81196a14(c);
	in_cat0 = 0;
	if (c->stop || (!is_cat0 && !is_cat1)) return 1;
	const uint32_t list_ptr = RD32(obj + 0x464u);
	const int count = (int32_t)RD32(obj + 0x468u);
	int capacity = (int)(RD32(obj + 0x46cu) / 2u);
	if (capacity > 256) capacity = 256;
	if (!list_ptr || count < 0 || count > capacity) return 1;
	int16_t list[256];
	for (int i = 0; i < count; i++)
		list[i] = (int16_t)RD16(list_ptr + (uint32_t)i * 2u);
	const int32_t partners[3] = {
		(int32_t)RD32(SENRAN_SAVE_BASE + 0x39e94u),
		(int32_t)RD32(SENRAN_SAVE_BASE + 0x39e98u),
		(int32_t)RD32(SENRAN_SAVE_BASE + 0x39e9cu),
	};
	const int32_t current = (int32_t)RD32(obj + 0x4d0u);
	int added = 0, removed = 0;
	const int n = is_cat0
		? dlc_dressing_cat0_roster(
			list, count, capacity, ready_mask,
			partners, current, &added, &removed)
		: dlc_dressing_cat1_dress(
			list, count, capacity, ready_mask,
			&added, &removed);
	if (n < 0) return 1;
	if (added || removed) {
		for (int i = 0; i < n; i++)
			WR16(list_ptr + (uint32_t)i * 2u,
			     (uint16_t)list[i]);
		for (int i = n; i < count; i++)
			WR16(list_ptr + (uint32_t)i * 2u, 0xffffu);
		WR32(obj + 0x468u, (uint32_t)n);
		/* Gambar ulang persis ekor builder: baris
		 * tampil, posisi cursor ke karakter aktif,
		 * nama + scrollbar. Tanpa ini nama/count
		 * basi count lama tertinggal (ghost vc214). */
		uint32_t saved_r[15];
		for (int i = 0; i < 15; i++) saved_r[i] = c->r[i];
		c->r[0] = obj; fn_81196ef2(c);
		c->r[0] = obj; fn_81198c1e(c);
		c->r[0] = obj; fn_8119743c(c);
		for (int i = 0; i < 15; i++) c->r[i] = saved_r[i];
	}
	if (is_cat1)
		fprintf(stderr,
		        "    dlc-cat1: daftar Kostum count %d->%d added=%d removed=%d offset=%d cursor=%d current=%d ready-mask=%#llx (dress DLC siap Uniform21/23/24/25 Ninja66/68-73 FreeCos164/166 tampil semua karakter, OFF/tidak siap absen, Uniform29-31 ditahan)\n",
		        count, n, added, removed,
		        (int32_t)RD32(obj + 0x470u),
		        (int32_t)RD32(obj + 0x474u), current,
		        (unsigned long long)ready_mask);
	else
		fprintf(stderr,
		        "    dlc-cat0: panel Karakter count %d->%d added=%d removed=%d last=%d offset=%d cursor=%d current=%d ready-mask=%#llx (DLC siap 25/26/28-34 tampil+dipilih, OFF/tidak siap absen, partner guest dieksklusi)\n",
	        count, n, added, removed,
	        n > 0 ? list[n - 1] : -1,
	        (int32_t)RD32(obj + 0x470u),
	        (int32_t)RD32(obj + 0x474u), current,
	        (unsigned long long)ready_mask);
	return 1;
}
/* Guard equip part loader fn_8107b274 (r1=equip, r2=karakter):
 * varian _01-_04 master DLC di-clamp _00, master tak
 * terdaftar/milik karakter tidak siap diganti master aman,
 * equip aksesori karakter DLC diblokir (placement belum
 * diserve guest/placeholder), rambut placeholder
 * -1/-1/-1 Naraku/Kagura diisi template hr85/hr86
 * (dlc_dressing_hair_guard; akar botak vc213, berlaku
 * dressing + battle pemain/musuh + story/dojo; sesi Free
 * Battle sudah di-sync+snapshot nk-equip, guard rambut
 * no-op di sana), equip signature Ninja NK (f0 master
 * transform/varian, placeholder f0=0 apa pun f1 sah --
 * vc218 dressing Pasca hanya menulis f1 0/144/0/0,
 * reopen dressing langsung mode Ninja + battle spawn
 * Pasca/T-pose -- f1 kosong; f1/style kustom utuh,
 * style kosong -> patch) dinormalisasi normal
 * Uniform27/28 (tab Pra) + transform f1 pilihan/default
 * FreeCos90/92 (tab Pasca) hanya selama builder jalan lalu
 * f0-f3 asli di-restore (dlc_dressing_nk_equip_guard;
 * vc214 pola persis terlalu sempit, HP masih Ninja;
 * dressing/story/dojo/Free Battle semua sumber equip),
 * f2/f3 patch 120-239 dinormalisasi style-120
 * (dlc_dressing_style_guard; tipe Swim asli + badan
 * base, Daidoji160->40 Swim02_00; akar daleman bawah
 * DLC tidak kepasang: SwimL overflow ke CAT aksesori,
 * Bura wrap %20 jadi atas saja yang kepasang).
 * FreeCos tahap C + Wedding + style sah 0-119 +
 * karakter base utuh.
 * Mutasi clamp/replace/aksesori/rambut in-place sebelum
 * fn asli persis perilaku lama. NK + style BEDA: nilai
 * ternormalisasi hanya selama fn asli jalan (wrap + guard
 * rekursi pola roster), f0-f3 asli di-restore sesudahnya
 * -- equip kustom/record/save utama tidak ditulis
 * permanen. PENGECUALIAN akar vc214 (dlc_dressing.h):
 * builder part battle fn_810ebda6 + dressing
 * fn_810eca58 menghitung ulang id Swim/kostum dari copy
 * equip f0-f3 SESUDAH part loader, jadi restore di sini
 * mengembalikan overflow/Ninja ke part set final.
 * Return-address dua builder itu: nilai ternormalisasi
 * dibiarkan di copy equip builder (battle copy stack
 * dibuang; dressing copy obj di-restore hook builder
 * senran_dlc_part_builder sesudah builder selesai).
 * Tanpa NK/style: return 0, fn asli jalan
 * persis lama. Dengan NK/style: return 1, fn asli sudah
 * dipanggil di sini dengan register entry utuh.
 * Log NK selalu (termasuk act=0/tidak siap, dedupe tuple)
 * supaya log HP membedakan akar: record, sumber equip,
 * ready, sesi Free Battle. */
/* Pending restore copy equip dressing: guard part loader
 * membiarkan f0-f3 ternormalisasi di copy obj+0x58 selama
 * builder fn_810eca58 menghitung ulang Swim/kostum;
 * hook builder di bawah me-restore nilai asli sesudah
 * builder selesai (part set final sudah terbentuk),
 * sebelum copy-back/konfirmasi dressing apa pun. */
static _Thread_local struct {
	uint32_t eq;
	int32_t orig[4], norm[4];
	int pl, valid;
} senran_dlc_builder_pending;
int recomp_hook_senran_dlc_equip_guard(Cpu *c) { /* fn_8107b274 */
	static _Thread_local int in_equip_guard;
	if (in_equip_guard) return 0;
	const int pl = (int32_t)c->r[2];
	/* Konteks gate daleman _06: setel untuk semua pl sah
	 * (base+DLC, siap/tidak) sebelum return mana pun --
	 * builder dressing/battle membaca descriptor Swim/Bura
	 * sesudah part loader ini. */
	if (&repatch_daleman_context_set)
		repatch_daleman_context_set(pl);
	const int is_base = dlc_dressing_is_base_char(pl);
	if (!dlc_dressing_is_char(pl) && !is_base) return 0;
	const char *fs = getenv("RECOMP_FS");
	const uint64_t ready_mask = senran_dlc_ready_mask(fs);
	const uint32_t eq = c->r[1];
	if (!eq) return 0;
	if (!is_base && !dlc_dressing_ready(ready_mask, pl)) {
		if (pl == 33 || pl == 34) {
			static unsigned nk_unready_logged[2];
			if (__atomic_fetch_add(
				    &nk_unready_logged[pl - 33], 1,
				    __ATOMIC_RELAXED) < 8)
				fprintf(stderr,
				        "    dlc-nk-part: pl%d equip=%#x f0-f3=%d/%d/%d/%d TIDAK SIAP ready-mask=%#llx fb-session=%d; guard nol tulis (spawn apa adanya, registrasi/DLC periksa)\n",
				        pl, eq, (int32_t)RD32(eq),
				        (int32_t)RD32(eq + 4u),
				        (int32_t)RD32(eq + 8u),
				        (int32_t)RD32(eq + 12u),
				        (unsigned long long)ready_mask,
				        fb_session_active());
		}
		return 0;
	}
	int32_t f[2], style[2], acc[10], hair[3];
	for (int i = 0; i < 2; i++) {
		f[i] = (int32_t)RD32(eq + (uint32_t)i * 4u);
		style[i] = (int32_t)RD32(eq + 8u + (uint32_t)i * 4u);
	}
	for (int i = 0; i < 3; i++)
		hair[i] = (int32_t)RD32(eq + 0x10u + (uint32_t)i * 4u);
	for (int i = 0; i < 10; i++)
		acc[i] = (int32_t)RD32(eq + 0x2cu + (uint32_t)i * 0x1cu);
	const int32_t f0 = f[0], f1 = f[1];
	int32_t s0 = style[0], s1 = style[1];
	const int32_t h0 = hair[0], h1 = hair[1], h2 = hair[2];
	/* NK signature dulu, lalu guard master/style menilai
	 * hasil itu. s0/s1 tetap style ASLI untuk restore
	 * transien sesudah builder (record tidak ditulis). */
	/* Karakter base: hanya guard dress DLC (clamp _00 /
	 * replace default slot), tanpa sentinel/NK/rambut/
	 * style/aksesori; selalu transien di bawah supaya
	 * record/save tidak ditulis permanen. */
	const int nk_act = is_base ? 0 :
		dlc_dressing_sentinel_guard(
		pl, ready_mask, f, style) |
		dlc_dressing_nk_equip_guard(
		pl, ready_mask, f, style);
	const int act = is_base
		? dlc_dressing_base_equip_guard(pl, ready_mask, f)
		: nk_act |
		dlc_dressing_equip_guard(pl, ready_mask, f, acc) |
		dlc_dressing_hair_guard(pl, ready_mask, hair) |
		dlc_dressing_style_guard(pl, ready_mask, style);
	if (pl == 33 || pl == 34) {
		static int32_t nk_last[2][5];
		static unsigned nk_logged[2];
		const int32_t cur[5] = { f0, f1, s0, s1, act };
		int changed = 0;
		for (int q = 0; q < 5; q++)
			changed |= nk_last[pl - 33][q] != cur[q];
		if (changed &&
		    __atomic_fetch_add(&nk_logged[pl - 33], 1,
		                       __ATOMIC_RELAXED) < 64) {
			for (int q = 0; q < 5; q++)
				nk_last[pl - 33][q] = cur[q];
			fprintf(stderr,
			        "    dlc-nk-part: pl%d equip=%#x f0-f3 %d/%d/%d/%d -> builder %d/%d/%d/%d act=%d fb-session=%d generation=%d (normal Uniform%d Tenshin FreeCos%d, transien restore asli, kustom utuh)\n",
			        pl, eq, f0, f1, s0, s1,
			        f[0], f[1], style[0], style[1], act,
			        fb_session_active(),
			        fb_session_generation(),
			        pl == 33 ? 27 : 28,
			        (pl == 33 ? 164 : 166) - 74);
		}
	}
	if (!act) return 0;
	if (f[0] != f0) WR32(eq, (uint32_t)f[0]);
	if (f[1] != f1) WR32(eq + 4u, (uint32_t)f[1]);
	if (act & DLC_DRESSING_GUARD_HAIR) {
		WR32(eq + 0x10u, (uint32_t)hair[0]);
		WR32(eq + 0x14u, (uint32_t)hair[1]);
		/* +0x18 tetap -1 template patch */
	}
	if (act & DLC_DRESSING_GUARD_ACC)
		for (int i = 0; i < 10; i++)
			WR32(eq + 0x2cu + (uint32_t)i * 0x1cu,
			     0xffffffffu);
	static unsigned logged[35][5]; /* act sampai 255 */
	if (!(__atomic_fetch_or(&logged[pl][act >> 5],
	                        1u << (act & 31),
	                        __ATOMIC_RELAXED) &
	      (1u << (act & 31)))) {
		fprintf(stderr,
		        "    dlc-equip-guard: pl%d act=%d f %d/%d->%d/%d style %d/%d->%d/%d swimH/L %d/%d+%d/%d hair %d/%d/%d->%d/%d/%d%s%s%s%s%s ra=%#x builder=%d (varian master DLC clamp _00, master tak terdaftar diganti aman, aksesori DLC diblokir placement belum terbukti, rambut placeholder NK -> template hr85/86, style daleman patch120-239 -> style-120 tipe Swim asli badan Bura, NK/style transien f0-f3 asli di-restore sesudah part loader KECUALI copy builder battle/dressing yang menghitung ulang Swim/kostum dari copy equip; save utama tidak ditulis; FreeCos/style sah/base utuh)\n",
		        pl, act, f0, f1, f[0], f[1],
		        s0, s1, style[0], style[1],
		        2913 + style[0], 3033 + style[0],
		        2913 + style[1], 3033 + style[1],
		        h0, h1, h2, hair[0], hair[1], hair[2],
		        (act & DLC_DRESSING_GUARD_ACC)
			        ? " aksesori->-1" : "",
		        (act & DLC_DRESSING_GUARD_HAIR)
			        ? " rambut-template" : "",
		        (act & DLC_DRESSING_GUARD_STYLE)
			        ? " style-daleman" : "",
		        (act & DLC_DRESSING_GUARD_NK_EQUIP)
			        ? " nk-signature-normal-uniform-transien" : "",
		        (act & DLC_DRESSING_GUARD_SENTINEL)
			        ? " sentinel868-default-transien" : "",
		        c->r[14], dlc_dressing_builder_ra(c->r[14]));
	}
	if (!is_base && !(act & (DLC_DRESSING_GUARD_STYLE |
	             DLC_DRESSING_GUARD_NK_EQUIP |
	             DLC_DRESSING_GUARD_SENTINEL |
	             DLC_DRESSING_GUARD_DAIDOJI_S)))
		return 0;
	/* NK/style ternormalisasi selama part loader jalan.
	 * Caller biasa: f0-f3 asli di-restore persis
	 * sesudahnya. Builder battle/dressing (RA khusus):
	 * builder menghitung ulang Swim/kostum dari copy
	 * equip ini sesudah loader, jadi nilai ternormalisasi
	 * DIBIARKAN di copy selama builder jalan; dressing
	 * di-restore hook builder sesudah builder selesai,
	 * battle copy stack dibuang builder. */
	const int builder = dlc_dressing_builder_ra(c->r[14]);
	WR32(eq + 8u, (uint32_t)style[0]);
	WR32(eq + 12u, (uint32_t)style[1]);
	in_equip_guard = 1;
	fn_8107b274(c);
	in_equip_guard = 0;
	if (builder) {
		if (builder == 2) {
			senran_dlc_builder_pending.eq = eq;
			senran_dlc_builder_pending.orig[0] = f0;
			senran_dlc_builder_pending.orig[1] = f1;
			senran_dlc_builder_pending.orig[2] = s0;
			senran_dlc_builder_pending.orig[3] = s1;
			senran_dlc_builder_pending.norm[0] = f[0];
			senran_dlc_builder_pending.norm[1] = f[1];
			senran_dlc_builder_pending.norm[2] = style[0];
			senran_dlc_builder_pending.norm[3] = style[1];
			senran_dlc_builder_pending.pl = pl;
			senran_dlc_builder_pending.valid = 1;
		}
		static unsigned builder_logged[35][3];
		if (__atomic_fetch_add(&builder_logged[pl][builder], 1,
		                       __ATOMIC_RELAXED) < 4)
			fprintf(stderr,
			        "    dlc-equip-guard: pl%d builder=%s copy equip=%#x f0-f3 ternormalisasi %d/%d/%d/%d dibiarkan selama builder menghitung ulang Swim/kostum (restore vc214 mengembalikan overflow/Ninja ke part set final; %s)\n",
			        pl, builder == 1 ? "battle-fn_810ebda6" :
			        "dressing-fn_810eca58", eq,
			        f[0], f[1], style[0], style[1],
			        builder == 1 ? "copy stack dibuang" :
			        "copy obj di-restore hook builder");
		return 1;   /* builder lanjut dengan copy ternormalisasi */
	}
	if (is_base || (act & (DLC_DRESSING_GUARD_NK_EQUIP |
	           DLC_DRESSING_GUARD_SENTINEL |
	           DLC_DRESSING_GUARD_DAIDOJI_S))) {
		WR32(eq, (uint32_t)f0);
		WR32(eq + 4u, (uint32_t)f1);
	}
	WR32(eq + 8u, (uint32_t)s0);
	WR32(eq + 12u, (uint32_t)s1);
	return 1;   /* fn asli sudah jalan, f0-f3 asli restored */
}
/* Builder part dressing/H fn_810eca58: wrap supaya copy
 * equip obj+0x58 yang dibiarkan ternormalisasi guard
 * part loader (builder menghitung ulang Swim dari copy
 * itu) di-restore ke f0-f3 asli sesudah builder selesai
 * dan part set final terbentuk, sebelum copy-back/
 * konfirmasi dressing. Hanya field yang masih persis
 * nilai ternormalisasi yang di-restore. Tanpa pending
 * (karakter base/style sah/OFF) perilaku persis lama:
 * fn asli jalan di sini, return 1. */
int recomp_hook_senran_dlc_part_builder(Cpu *c) { /* fn_810eca58 */
	static _Thread_local int in_part_builder;
	if (in_part_builder) return 0;
	/* NK form default: stack arg [sp+0]=form, r1=pl.
	 * form=-1 + pl33/34 siap -> 0 (Pra/Uniform);
	 * tanpa ini guest satu-set membangun transform
	 * walau equip f0 Uniform (visual Ninja vc219).
	 * Form eksplisit Pasca=1 utuh. Log tiap engage
	 * (dedupe cap) + log form NK lain cap kecil
	 * supaya log HP membedakan caller -1/0/1. */
	{ const int pl = (int32_t)c->r[1];
	  /* Konteks gate daleman _06 dressing (repatch.h). */
	  if (&repatch_daleman_context_set)
		repatch_daleman_context_set(pl);
	  const uint32_t sp = c->r[13];
	  if ((pl == 33 || pl == 34) && sp) {
		const int form = (int32_t)RD32(sp);
		const uint64_t ready_mask =
		    senran_dlc_ready_mask(getenv("RECOMP_FS"));
		static unsigned nk_form_logged[2][4];
		const int bucket = form == -1 ? 0 : form == 0 ? 1 :
		                   form == 1 ? 2 : 3;
		if (dlc_dressing_nk_form_default_override(
		        pl, form, ready_mask)) {
			WR32(sp, 0u);
			if (__atomic_fetch_add(
			        &nk_form_logged[pl - 33][bucket], 1,
			        __ATOMIC_RELAXED) < 16)
				fprintf(stderr,
				        "    dlc-nk-form: pl%d builder dressing/H form -1 -> 0 Pra/Uniform (guest satu-set default transform/Ninja dibatalkan, siap; Pasca eksplisit form=1 utuh)\n",
				        pl);
		} else if (__atomic_fetch_add(
			        &nk_form_logged[pl - 33][bucket], 1,
			        __ATOMIC_RELAXED) < 4) {
			fprintf(stderr,
			        "    dlc-nk-form: pl%d builder dressing/H form=%d asli (ready=%d; hanya form=-1 siap yang diubah ke Pra)\n",
			        pl, form,
			        dlc_dressing_ready(ready_mask, pl));
		}
	  } }
	in_part_builder = 1;
	fn_810eca58(c);
	in_part_builder = 0;
	if (senran_dlc_builder_pending.valid) {
		const uint32_t eq = senran_dlc_builder_pending.eq;
		int restored = 0;
		for (int i = 0; i < 4; i++) {
			if ((int32_t)RD32(eq + (uint32_t)i * 4u) ==
			    senran_dlc_builder_pending.norm[i] &&
			    senran_dlc_builder_pending.norm[i] !=
			    senran_dlc_builder_pending.orig[i]) {
				WR32(eq + (uint32_t)i * 4u,
				     (uint32_t)senran_dlc_builder_pending.orig[i]);
				restored++;
			}
		}
		static unsigned logged;
		if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 16)
			fprintf(stderr,
			        "    dlc-part-builder: pl%d copy equip=%#x f0-f3 asli %d/%d/%d/%d di-restore sesudah builder dressing (field=%d, part set final sudah terbentuk dari nilai ternormalisasi, save/copy-back utuh)\n",
			        senran_dlc_builder_pending.pl, eq,
			        senran_dlc_builder_pending.orig[0],
			        senran_dlc_builder_pending.orig[1],
			        senran_dlc_builder_pending.orig[2],
			        senran_dlc_builder_pending.orig[3],
			        restored);
		senran_dlc_builder_pending.valid = 0;
	}
	return 1;   /* fn asli sudah jalan */
}
/* v197 DLC remap chunk: loop init fn_811a0f4a state1
 * (0x811a10d6) memuat ChunkXX.bin hanya bila byte present
 * tabel hardcoded 0x813ac69e[path-id] nonzero (base:
 * Chunk00-05 saja; id 2..23 = Chunk00-21). Filename
 * gabungan tahap A menunjuk slot guest 6-21 hasil remap
 * chunk patch (repatch.h).
 * URUTAN (guest Wedding 2026-12-21, probe-wedding2.log):
 * versi lama menyetel present hanya slot yang SUDAH
 * terpetakan di repatch_dlc_guest_map_shared. Peta itu
 * baru terpublikasi saat filename gabungan difinalisasi,
 * yang ternyata sesudah loop Chunk*.bin state1 selesai
 * (log: open Chunk00-05.bin dulu, present Chunk06-14
 * sesudahnya) -> descriptor Chunk12 tidak terbentuk ->
 * equip FreeCos72 part-guard x7 + call-to-0 0x810efaed,
 * persis HP vc204. Jadi present TIDAK boleh menunggu
 * peta: toggle DLC ON + data update benar-benar terpasang
 * (gate repatch_dlc_toggle_enabled di repatch.h; vc227
 * polosan toggle tersimpan ON + update ABSENT tetap
 * menyetel present dan guest membuka 14 chunk yang tidak
 * ada) = setel semua slot guest 6-21
 * (kecuali 8 typo Chunk08tpk + 16 placeholder) di entry
 * state-machine, sebelum state1 membaca tabel. Loop
 * guest mencoba open tiap slot; slot tak terpetakan
 * open-gagal dan dilewati fn asli (cmp r7,#0 blt next),
 * slot terpetakan diserve repatch_apply dari
 * Chunk<patch>.bin (open Chunk bin sendiri memicu
 * repatch_chunk_ensure+finalize sinkron, jadi peta siap
 * saat serve walau filename belum selesai). Tabel
 * present hanya dibaca state1 ini (satu-satunya movw
 * 0xc69e di generated). Toggle OFF ATAU update/patch
 * belum terpasang = nol byte disentuh, persis base-only
 * (guest hanya membaca Chunk00-05, termasuk Free Battle).
 * Return 0: fn asli jalan utuh. */
int recomp_hook_senran_dlc_chunk_present(Cpu *c) {   /* fn_811a0f4a entry */
	const char *fs = getenv("RECOMP_FS");
	if (!repatch_dlc_toggle_enabled ||
	    !repatch_dlc_toggle_enabled(fs ? fs : "fs"))
		return 0;
	for (int guest = 6; guest <= 21; guest++) {
		if (guest == 8 || guest == 16) continue;
		WR8(0x813ac69eu + 2u + (uint32_t)guest, 1);
	}
	static int logged;
	if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED))
		fprintf(stderr,
		        "    dlc-remap: present Chunk06-21.bin disetel SEBELUM loop state1 (kecuali 08/16; entry fn_811a0f4a state=%u, tabel 0x813ac69e, tanpa menunggu peta remap; slot tak terpetakan open-gagal dilewati guest)\n",
		        RD32(c->r[0] + 0x24u));
	return 0;
}
/* CE0002 placement: fn_8107ab16 base mengembalikan -1 untuk
 * special global248-263. Intercept hanya global250/251 dan
 * hanya bila toggle ON + registrasi lengkap; return id guest
 * dinamis sp002/sp003 dari filename gabungan (bukan id patch
 * 7782/7783). Selain itu fungsi asli jalan persis, termasuk
 * OFF dan global248/249. Return 1 = skip fn asli, r0 hasil. */
int recomp_hook_senran_dlc_ce0002_placement(Cpu *c) {
	const int32_t arg = (int32_t)c->r[0];
	const int32_t global = arg == -1
		? (int32_t)RD32(0x819b3e90u) : arg;
	if (global != 250 && global != 251) return 0;
	const char *fs = getenv("RECOMP_FS");
	if (!repatch_dlc_ce0002_placement_id) return 0;
	const int file_id = repatch_dlc_ce0002_placement_id(
		fs ? fs : "fs", global);
	if (file_id < 0) return 0;   /* OFF/belum terdaftar: asli (-1) */
	c->r[0] = (uint32_t)file_id;
	fprintf(stderr,
	        "    dlc-ce0002: placement global=%d arg=%d -> guest file-id=%d (%s; hook fn_8107ab16, toggle DLC ON)\n",
	        global, arg, file_id,
	        global == 250 ? "sp002.cat" : "sp003.cat");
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
/* 0x812260a4: right after movt r0,#0x4270 builds the present pace
 * numerator 60.0f (0x42700000) in r0, before vmov s16,r0 / vdiv by
 * swap+1. Above 60 the numerator becomes float(rate) so the guest
 * busy-wait target is rate/(swap+1) = 90/120 fps at swap=0; at <=60
 * (30 movie/original, 45 host-paced, 60 native) r0 is left exactly as
 * the game built it. Guarded on reg==0 and the exact constant, so a
 * different instruction/register can never be rewritten. Activation
 * (and drop back to <=60) logs once per rate change, not per frame. */
void recomp_ihook_senran_pace_target(Cpu *c, int reg) {
	if (reg != 0 || c->r[0] != 0x42700000u) return;   /* 60.0f, the game's own numerator */
	const int rate = display_frame_rate();
	static int logged_rate = -1;
	if (rate <= 60) {
		if (logged_rate > 60)
			fprintf(stderr, "    pace-target: off (effective %d <= 60, numerator 60.0f asli tidak disentuh)\n", rate);
		logged_rate = rate;
		return;
	}
	const float target = (float)rate;
	memcpy(&c->r[0], &target, 4);
	if (logged_rate != rate) {
		logged_rate = rate;
		fprintf(stderr, "    pace-target: numerator 60.0f -> %.0ff (effective %d, guest busy-wait target %d fps di swap=0)\n",
		        target, rate, rate);
	}
}
void recomp_hook_senran_swap(Cpu *c) {   /* 0x81225bee: begin-frame entry */
	senran_fb_scene_watchdog();
	senran_fb_end_tick(c);   /* begin-frame: parent state2 bisa suspend update-nya sendiri */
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
	{ static uint64_t calls, near1, near133, near2, near075, near05, other, last_log_us; static double sum;   /* v90 near133: delta60 ~1.333 = Native 45 step; 2026-12-22 near075 ~0.667 = Native 90, near05 ~0.5 = Native 120 */
	  const float d = rdf(0x81b609f0u);
	  calls++; sum += d;
	  if (d > 1.15f && d < 1.55f) near133++; else if (d > 0.7f && d < 1.15f) near1++; else if (d > 1.6f && d < 2.6f) near2++; else if (d > 0.58f && d <= 0.7f) near075++; else if (d > 0.4f && d <= 0.58f) near05++; else other++;
	  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	  const uint64_t now = (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000;
	  if (!last_log_us) last_log_us = now;
	  else if (now - last_log_us >= 5000000ull) {
		const double sec = (now - last_log_us) / 1e6;
		fprintf(stderr, "    anim-cadence: begin-frame %.1f/s delta60 mean %.2f near1 %.0f%% near133 %.0f%% near2 %.0f%% other %.0f%% near075 %.0f%% near05 %.0f%% swap %u effective %d\n",
		        calls / sec, calls ? sum / (double)calls : 0.0,
		        calls ? 100.0 * (double)near1 / (double)calls : 0.0,
		        calls ? 100.0 * (double)near133 / (double)calls : 0.0,
		        calls ? 100.0 * (double)near2 / (double)calls : 0.0,
		        calls ? 100.0 * (double)other / (double)calls : 0.0,
		        calls ? 100.0 * (double)near075 / (double)calls : 0.0,
		        calls ? 100.0 * (double)near05 / (double)calls : 0.0,
		        RD32(0x81b609d8u), display_frame_rate());
		calls = near1 = near133 = near2 = near075 = near05 = other = 0; sum = 0; last_log_us = now;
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
static uint32_t senran_practice_player_cast, senran_practice_enemy_cast;
static int senran_practice_enemy_cast_gen = -1;   /* v174 anti cast basi */
static int senran_practice_player_cast_gen = -1;
/* Bukti akhir battle: HP ASLI cast+0x5f8/max+0x5f4
 * (init fn_810b0c04). Koreksi vc220: field lama
 * cast+0xa34/max+0xa30 adalah gauge pakaian, bukan HP;
 * log "HP musuh -2.6/211" vc216 = Break full, watchdog
 * lama bisa menembak walau HP masih >0. KO sekarang
 * HP asli <=0; pakaian dibaca terpisah untuk log
 * fb-end. Read-only. */
static int senran_fb_end_cast_hp(uint32_t cast, int want_param,
                                   int want_aidata, float *hp_out,
                                   float *max_out) {
	*hp_out = 0.0f; *max_out = 0.0f;
	if (!cast || RD32(cast + 0x1c) != 1 ||
	    (int)RD32(cast + 0x628) != want_param ||
	    (!!RD32(cast + 0xb84)) != !!want_aidata)
		return 0;
	const float hp_max = rdf(cast + 0x5f4);
	const float hp = rdf(cast + 0x5f8);
	if (!(hp_max > 0.0f) || hp_max > 1000000.0f || hp != hp ||
	    hp < -hp_max * 4.0f || hp > hp_max * 4.0f)
		return 0;
	*hp_out = hp; *max_out = hp_max;
	return 1;
}
static int senran_fb_end_evidence(void) {
	if (!fb_session_active()) return FB_END_EVIDENCE_UNKNOWN;
	const int generation = fb_session_generation();
	float php = 0.0f, pmax = 0.0f, ehp = 0.0f, emax = 0.0f;
	const int pok = senran_practice_player_cast_gen == generation &&
		senran_fb_end_cast_hp(senran_practice_player_cast,
		                        fb_session_player(), 0, &php, &pmax);
	const int eok = senran_practice_enemy_cast_gen == generation &&
		senran_fb_end_cast_hp(senran_practice_enemy_cast,
		                        fb_session_enemy(), 1, &ehp, &emax);
	if (pok && php > 0.0f && eok && ehp <= 0.0f)
		senran_fb_enemy_ko_clean_gen = generation;
	const int evidence = (pok && php <= 0.0f) || (eok && ehp <= 0.0f)
		? FB_END_EVIDENCE_KO
		: pok && eok && php > 0.0f && ehp > 0.0f
			? FB_END_EVIDENCE_ALIVE
		: (pok && php > 0.0f) || (eok && ehp > 0.0f)
			? FB_END_EVIDENCE_ALIVE_PARTIAL
			: FB_END_EVIDENCE_UNKNOWN;
	static int logged_ko_gen = -1;
	if (evidence == FB_END_EVIDENCE_KO && logged_ko_gen != generation) {
		logged_ko_gen = generation;
		fprintf(stderr,
		        "    freebattle fb-end: bukti KO generation=%d HP pemain %.1f/%.1f musuh %.1f/%.1f (cast terbaca %d/%d); trigger akhir battle gate-KO, hidup/Break HP>0 tidak dipotong\n",
		        generation, (double)php, (double)pmax,
		        (double)ehp, (double)emax, pok, eok);
	}
	return evidence;
}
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
		/* vc213: cast type1 kedua = musuh panel (param ==
		 * musuh; mirror dibedakan cast pemain generation ini
		 * yang sudah terdaftar). Musuh hanya maks di mode
		 * Keduanya dan di-cap senran_fb_enemy_level_cap
		 * (pl33/pl34 -> 44, baris ai33/ai34 45-49 HP0);
		 * tanpa ini descriptor 44 di-forcing balik ke 49 di
		 * sini. Pemain pl33/pl34 tetap 49 (tabel plNN). */
		const int panel_enemy =
			(int)param == fb_session_enemy() &&
			((int)param != fb_session_player() ||
			 (senran_practice_player_cast_gen ==
			      fb_session_generation() &&
			  senran_practice_player_cast &&
			  base != senran_practice_player_cast));
		if (panel_enemy) {
			if (senran_fb_level_mode(fb_session_level_max()) ==
			    SENRAN_FB_LEVEL_BOTH) {
				const int cap =
					senran_fb_enemy_level_cap((int)param);
				if (orig1 != cap) {
					c->r[1] = (uint32_t)cap;
					fprintf(stderr, "    freebattle level: enemy cast type=1 id=%u param=%u level %d -> %d (vc213 cast-init musuh panel, cap tabel aiNN; pl33/pl34 baris45-49 HP0 jadi maks44)\n",
					        id, param, orig1, cap);
				}
			}
			return;
		}
		if (senran_fb_level_mode(fb_session_level_max()) >= SENRAN_FB_LEVEL_PLAYER &&
		    orig1 != SENRAN_LEVEL_MAX_INDEX) {
			c->r[1] = SENRAN_LEVEL_MAX_INDEX;
			fprintf(stderr, "    freebattle level: player cast type=1 id=%u param=%u level %d -> %d (v153 session-only cast-init type1, stat tabel parameter indeks 49 = level 50)\n",
			        id, param, orig1, SENRAN_LEVEL_MAX_INDEX);
		}
		return;
	}
	/* vc213 init HP musuh fn_810b0dce: identitas lama cast_id
	 * (cast+0x1f80 selalu 0 di log) tidak pernah sama musuh
	 * panel, jadi pemaksaan di sini tidak pernah jalan dan
	 * tidak ter-log; HP final sepenuhnya dari level descriptor
	 * (49 -> baris ai33 HP0). Kenali musuh panel dari param
	 * cast+0x628, paksa cap yang sama, log selalu (sekali per
	 * spawn musuh) supaya log HP membuktikan HP-init kena. */
	if (enemy_init && type == 1 && param < 0x23 &&
	    (int)param == fb_session_enemy()) {
		const int orig_e = (int32_t)c->r[1];
		if (senran_fb_level_mode(fb_session_level_max()) ==
		    SENRAN_FB_LEVEL_BOTH) {
			const int cap = senran_fb_enemy_level_cap((int)param);
			if (orig_e != cap) c->r[1] = (uint32_t)cap;
			fprintf(stderr, "    freebattle level: enemy-hp init param=%u level %d -> %d (vc213 fn_810b0dce, baris ai%02u; pl33/pl34 cap44 HP2500, lain maks49)\n",
			        param, orig_e, cap, param);
		} else {
			fprintf(stderr, "    freebattle level: enemy-hp init param=%u level %d asli (vc213 fn_810b0dce, bukan mode Keduanya)\n",
			        param, orig_e);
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
/* Bukti aktivasi Ayame di log HP, log-only dan hanya berubah:
 * registry cast-init adalah cast2 (primary+0xb498); state cast2+0x654 (0/5 normal, 1/2 Tenshin, 3/4 Frantic),
 * byte form +0x638/+0x639, action +0x630/+0x634 (group15 sub7=
 * Tenshin306, sub26-28=Frantic325-327), bit +0xa74, timer
 * +0x66c/+0x698, scroll +0xa28, equip f0-f3, count part set
 * [cast+0xaec]+0x30+index*4. Cast pemain = type1 param28
 * aidata0 generation berjalan; mirror musuh aidata!=0 tidak
 * ikut. Tanpa baris state=1/2 lalu 3/4/action15/26-28, fix
 * tidak boleh diklaim dari log saja. */
static void senran_fb_ayame_state_log(void) {
	if (!fb_session_active() || fb_session_player() != 28 ||
	    !fb_ayame_ready())
		return;
	const int generation = fb_session_generation();
	uint32_t cast = 0;
	for (int i = 0; i < senran_cast_registry_n; i++) {
		const uint32_t cand = senran_cast_registry[i];
		if (senran_cast_registry_gen[i] != generation || !cand)
			continue;
		if (RD32(cand + 0x1c) == 1 &&
		    RD32(cand + 0x628) == 28 && !RD32(cand + 0xb84)) {
			cast = cand;
			break;
		}
	}
	if (!cast) return;
	const int state = (int32_t)RD32(cast + 0x654);
	const int byte638 = RD8(cast + 0x638);
	const int byte639 = RD8(cast + 0x639);
	const int group = (int32_t)RD32(cast + 0x630);
	const int sub = (int32_t)RD32(cast + 0x634);
	const uint32_t bits = RD32(cast + 0xa74);
	const int scroll = (int32_t)RD32(cast + 0xa28);
	const uint32_t parts = RD32(cast + 0xaec);
	int counts[6] = {-1, -1, -1, -1, -1, -1};
	if (parts)
		for (int i = 0; i < 6; i++)
			counts[i] = (int32_t)RD32(parts + 0x30u +
			                          (uint32_t)i * 4u);
	static int last_generation = -1, last_state = -999;
	static int last_byte638 = -1, last_byte639 = -1;
	static int last_group = -999, last_sub = -999, last_scroll = -999;
	static uint32_t last_cast, last_bits;
	static int last_counts[6] = {-2, -2, -2, -2, -2, -2};
	int changed = generation != last_generation || cast != last_cast ||
		state != last_state || byte638 != last_byte638 ||
		byte639 != last_byte639 || group != last_group ||
		sub != last_sub || scroll != last_scroll || bits != last_bits;
	for (int i = 0; i < 6; i++)
		changed = changed || counts[i] != last_counts[i];
	if (!changed) return;
	last_generation = generation; last_cast = cast;
	last_state = state; last_byte638 = byte638; last_byte639 = byte639;
	last_group = group; last_sub = sub; last_scroll = scroll;
	last_bits = bits;
	for (int i = 0; i < 6; i++) last_counts[i] = counts[i];
	const char *label = state == 0 || state == 5 ? "normal" :
		state == 1 || state == 2 ? "Tenshin" :
		state == 3 || state == 4 ? "Frantic" : "state-lain";
	const uint32_t rec = SENRAN_AYAME_EQUIP_ADDR;
	fprintf(stderr,
	        "    freebattle ayame-state: generation=%d cast=%#x state=%d(%s) byte638/639=%d/%d action=%d/%d bits-a74=%#x timer66c=%.3f timer698=%.3f scroll=%d equip=%d/%d/%d/%d part-counts=%d,%d,%d,%d,%d,%d\n",
	        generation, cast, state, label, byte638, byte639,
	        group, sub, bits, (double)rdf(cast + 0x66c),
	        (double)rdf(cast + 0x698), scroll,
	        (int32_t)RD32(rec), (int32_t)RD32(rec + 4u),
	        (int32_t)RD32(rec + 8u), (int32_t)RD32(rec + 12u),
	        counts[0], counts[1], counts[2], counts[3],
	        counts[4], counts[5]);
}

/* NK spawn Free Battle (vc219 visual Ninja walau
 * builder Uniform): cast player/enemy pl33/34 siap
 * yang pertama terlihat di generasi ini dengan
 * state1/2 Tenshin tanpa aksi Tenshin 15/7 =
 * spawn satu-set guest. Koreksi sekali per cast:
 * state cast+0x654 -> 0, byte form +0x638 -> 0.
 * Cast yang sama tidak dikoreksi lagi, jadi
 * Tenshin/Frantic manual sesudahnya utuh. Log
 * pertama tiap cast selalu (state/byte/action/
 * part-counts/equip record) + log perubahan
 * state sesudahnya cap kecil, supaya log HP
 * membedakan: spawn state1 dikoreksi, spawn
 * state0 tapi visual Ninja (part set normal
 * kosong/Uniform tak termuat), atau Tenshin
 * manual 15/7 -> state1 -> Frantic 3/4.
 * Hanya sesi Free Battle; story/boss manual
 * tidak disentuh. Equip record dibaca saja. */
static void senran_fb_nk_state_fix_log(void) {
	if (!fb_session_active()) return;
	const int player = fb_session_player();
	const int enemy = fb_session_enemy();
	if (player != 33 && player != 34 &&
	    enemy != 33 && enemy != 34)
		return;
	const int generation = fb_session_generation();
	const uint64_t ready_mask =
	    senran_dlc_ready_mask(getenv("RECOMP_FS"));
	static int seen_generation = -1;
	static uint32_t seen_cast[8];
	static int seen_pl[8], seen_state[8], seen_n;
	static unsigned change_logged;
	if (seen_generation != generation) {
		seen_generation = generation;
		seen_n = 0;
		change_logged = 0;
	}
	for (int i = 0; i < senran_cast_registry_n; i++) {
		const uint32_t cast = senran_cast_registry[i];
		if (senran_cast_registry_gen[i] != generation ||
		    !cast)
			continue;
		if (RD32(cast + 0x1c) != 1) continue;
		const int pl = (int32_t)RD32(cast + 0x628);
		if (pl != 33 && pl != 34) continue;
		if (pl != player && pl != enemy) continue;
		if (!dlc_dressing_ready(ready_mask, pl)) continue;
		const int is_enemy = RD32(cast + 0xb84) != 0;
		const int state = (int32_t)RD32(cast + 0x654);
		const int byte638 = RD8(cast + 0x638);
		const int byte639 = RD8(cast + 0x639);
		const int group = (int32_t)RD32(cast + 0x630);
		const int sub = (int32_t)RD32(cast + 0x634);
		const uint32_t parts = RD32(cast + 0xaec);
		int counts[6] = {-1, -1, -1, -1, -1, -1};
		if (parts)
			for (int j = 0; j < 6; j++)
				counts[j] = (int32_t)RD32(
				    parts + 0x30u + (uint32_t)j * 4u);
		int seen_idx = -1;
		for (int j = 0; j < seen_n; j++)
			if (seen_cast[j] == cast &&
			    seen_pl[j] == pl)
				seen_idx = j;
		const uint32_t rec = SENRAN_SAVE_BUF_ADDR + 0x2cu +
		    (uint32_t)pl * 0x10d8u;
		if (seen_idx < 0) {
			const int fix = dlc_dressing_nk_spawn_state_fix(
			    pl, state, group, sub, ready_mask);
			if (seen_n < 8) {
				seen_idx = seen_n++;
				seen_cast[seen_idx] = cast;
				seen_pl[seen_idx] = pl;
				seen_state[seen_idx] = fix ? 0 : state;
			}
			fprintf(stderr,
			        "    freebattle nk-state: generation=%d %s pl%d cast=%#x spawn state=%d byte638/639=%d/%d action=%d/%d part-counts=%d,%d,%d,%d,%d,%d equip=%d/%d/%d/%d %s\n",
			        generation, is_enemy ? "enemy" : "player",
			        pl, cast, state, byte638, byte639,
			        group, sub, counts[0], counts[1],
			        counts[2], counts[3], counts[4],
			        counts[5], (int32_t)RD32(rec),
			        (int32_t)RD32(rec + 4u),
			        (int32_t)RD32(rec + 8u),
			        (int32_t)RD32(rec + 12u),
			        fix ? "KOREKSI state1/2 spawn -> 0 normal/Uniform (sekali per cast, Tenshin manual sesudahnya utuh)"
			            : "tanpa koreksi (state normal/Frantic/aksi Tenshin aktif)");
			if (fix) {
				WR32(cast + 0x654u, 0u);
				WR8(cast + 0x638u, 0u);
			}
		} else if (state != seen_state[seen_idx]) {
			if (change_logged++ < 32)
				fprintf(stderr,
				        "    freebattle nk-state: generation=%d %s pl%d cast=%#x state %d -> %d byte638/639=%d/%d action=%d/%d part-counts=%d,%d,%d,%d,%d,%d (perubahan sesudah spawn, tanpa koreksi ulang)\n",
				        generation,
				        is_enemy ? "enemy" : "player",
				        pl, cast, seen_state[seen_idx],
				        state, byte638, byte639, group,
				        sub, counts[0], counts[1],
				        counts[2], counts[3], counts[4],
				        counts[5]);
			seen_state[seen_idx] = state;
		}
	}
}
/* NK setter spawn (vc220-fix, meniru Daidoji/Rin):
 * hook fn_810ee470(parts,byte) visibility,
 * fn_810b2288(cast,state), fn_810b1c7c(cast,byte).
 * Panggilan transform pertama per objek+generation
 * sesi Free Battle dipaksa 0 sebelum fn asli; Tenshin
 * manual sesudahnya utuh (once per objek). Gate:
 * pl33/34 siap, pemain/musuh panel, aksi cast bukan
 * Tenshin 15/7 (parts: cast registry pl sama dicek). */
/* Sekali DIPAKSA per objek+generation (bukan sekali
 * terlihat: init bisa menyetel 0 dulu baru transform;
 * Tenshin manual dilindungi gate aksi 15/7). */
static uint32_t senran_fb_nk_forced_obj[24];
static int senran_fb_nk_forced_kind[24];
static int senran_fb_nk_forced_gen[24], senran_fb_nk_forced_n;
static int senran_fb_nk_setter_already(uint32_t obj, int kind,
                                       int generation) {
	for (int i = 0; i < senran_fb_nk_forced_n; i++)
		if (senran_fb_nk_forced_obj[i] == obj &&
		    senran_fb_nk_forced_kind[i] == kind &&
		    senran_fb_nk_forced_gen[i] == generation)
			return 1;
	return 0;
}
static void senran_fb_nk_setter_mark(uint32_t obj, int kind,
                                     int generation) {
	if (senran_fb_nk_forced_n < 24) {
		const int i = senran_fb_nk_forced_n++;
		senran_fb_nk_forced_obj[i] = obj;
		senran_fb_nk_forced_kind[i] = kind;
		senran_fb_nk_forced_gen[i] = generation;
	}
}
static int senran_fb_nk_cast_action(int pl, int *group, int *sub) {
	*group = -1; *sub = -1;
	const int generation = fb_session_generation();
	for (int i = 0; i < senran_cast_registry_n; i++) {
		const uint32_t cast = senran_cast_registry[i];
		if (senran_cast_registry_gen[i] != generation ||
		    !cast || RD32(cast + 0x1c) != 1 ||
		    (int32_t)RD32(cast + 0x628) != pl)
			continue;
		*group = (int32_t)RD32(cast + 0x630);
		*sub = (int32_t)RD32(cast + 0x634);
		return 1;
	}
	return 0;
}
static void senran_fb_nk_setter(Cpu *c, int kind,
                                const char *name) {
	if (!fb_session_active()) return;
	const int player = fb_session_player();
	const int enemy = fb_session_enemy();
	if (player != 33 && player != 34 &&
	    enemy != 33 && enemy != 34)
		return;
	const uint32_t obj = c->r[0];
	if (!obj) return;
	/* kind0 parts: pl di parts+0x4c; kind1/2 cast: +0x628 */
	const int pl = kind == 0
		? (int32_t)RD32(obj + 0x4cu)
		: (int32_t)RD32(obj + 0x628u);
	if (pl != player && pl != enemy) return;
	const int value = (int32_t)(c->r[1] & 0xffu);
	int group, sub;
	if (kind == 0)
		senran_fb_nk_cast_action(pl, &group, &sub);
	else {
		group = (int32_t)RD32(obj + 0x630u);
		sub = (int32_t)RD32(obj + 0x634u);
	}
	const int generation = fb_session_generation();
	const uint64_t ready_mask =
	    senran_dlc_ready_mask(getenv("RECOMP_FS"));
	const int already =
	    senran_fb_nk_setter_already(obj, kind, generation);
	if (!dlc_dressing_nk_setter_force_normal(
	        pl, value, kind == 1, group, sub, ready_mask,
	        1, already))
		return;
	fprintf(stderr,
	        "    freebattle nk-spawn-form: generation=%d pl%d %s obj=%#x nilai %d -> 0 (spawn normal Uniform seperti Daidoji/Rin, sekali per objek, Tenshin manual sesudahnya utuh)\n",
	        generation, pl, name, obj, value);
	senran_fb_nk_setter_mark(obj, kind, generation);
	c->r[1] &= ~0xffu;
}
int recomp_hook_senran_nk_parts_form(Cpu *c) { /* fn_810ee470 */
	senran_fb_nk_setter(c, 0, "parts-form fn_810ee470");
	return 0;
}
int recomp_hook_senran_nk_cast_state(Cpu *c) { /* fn_810b2288 */
	senran_fb_nk_setter(c, 1, "cast-state fn_810b2288");
	return 0;
}
int recomp_hook_senran_nk_cast_byte(Cpu *c) { /* fn_810b1c7c */
	senran_fb_nk_setter(c, 2, "cast-byte fn_810b1c7c");
	return 0;
}

/* Ryofu/Yoruichi Frantic (2026-12-22): log-only bukti jalur kode
 * Frantic di log T820 berikutnya. Ryofu pl31 tidak punya Tenshin
 * (aksi 306) / Frantic (325-327) / ct_tensin / ct_inoci di data,
 * jadi macro R+Triangle tidak punya state tujuan; engine hanya
 * men-spawn tabel com_inochi00-05 selama cast state 3/4.
 * Fungsi ini TIDAK menulis guest memory: hanya mencatat state
 * cast+0x654, action +0x630/+0x634, bit +0xa74 pemain pl31
 * generation berjalan saat berubah, supaya log membuktikan
 * state tetap normal (0/5) sesudah macro, bukan menebak.
 * yoruichi-frantic-gate dari repatch.h ikut dicatat: 1 hanya
 * bila mod Yoruichi ON memenangkan effect/pl31.cat atau
 * pl31_anim.bin; jalur dibuat ulang = gate + trigger cue asli
 * di file mod, bukan paksa state=3/4. */
static void senran_fb_ryofu_state_log(void) {
	if (!fb_session_active() || fb_session_player() != 31)
		return;
	const int generation = fb_session_generation();
	uint32_t cast = 0;
	for (int i = 0; i < senran_cast_registry_n; i++) {
		const uint32_t cand = senran_cast_registry[i];
		if (senran_cast_registry_gen[i] != generation || !cand)
			continue;
		if (RD32(cand + 0x1c) == 1 &&
		    RD32(cand + 0x628) == 31 && !RD32(cand + 0xb84)) {
			cast = cand;
			break;
		}
	}
	if (!cast) return;
	const int state = (int32_t)RD32(cast + 0x654);
	const int group = (int32_t)RD32(cast + 0x630);
	const int sub = (int32_t)RD32(cast + 0x634);
	const uint32_t bits = RD32(cast + 0xa74);
	const int gate = repatch_yoruichi_frantic_gate_on
		? repatch_yoruichi_frantic_gate_on() : 0;
	static int last_generation = -1, last_state = -999;
	static int last_group = -999, last_sub = -999, last_gate = -999;
	static uint32_t last_cast, last_bits;
	if (generation == last_generation && cast == last_cast &&
	    state == last_state && group == last_group &&
	    sub == last_sub && bits == last_bits && gate == last_gate)
		return;
	last_generation = generation; last_cast = cast;
	last_state = state; last_group = group;
	last_sub = sub; last_bits = bits; last_gate = gate;
	const char *label = state == 0 || state == 5 ? "normal" :
		state == 1 || state == 2 ? "Tenshin" :
		state == 3 || state == 4 ? "Frantic" : "state-lain";
	fprintf(stderr,
	        "    freebattle ryofu-state: generation=%d cast=%#x state=%d(%s) action=%d/%d bits-a74=%#x yoruichi-frantic-gate=%d (log-only, tanpa tulis guest; Frantic asli butuh state 3/4 + aksi 325-327 yang absen di pl31, gate khusus mod tidak memaksa state)\n",
	        generation, cast, state, label, group, sub, bits, gate);
}

/* Yoruichi Frantic jalur APK/engine (2026-12-22, arahan Nelliel
 * "coba pake jalur apk/engine"; source+simulasi, belum build/HP).
 * Trigger cue di file mod v0.14 tidak muncul di HP karena Ryofu
 * tidak pernah state 3/4. Hook entry fn_810caea2 (update efek
 * Frantic asli) khusus pemain pl31 + gate mod Yoruichi: state
 * cast+0x654 disetel 3 HANYA selama satu panggilan fungsi asli
 * itu, lalu dipulihkan persis sebelum kode guest lain jalan.
 * Engine sendiri yang spawn 12 emitter com_inochi00-05 tabel
 * 0x81374068 (elbow/hand/knee/ankle L/R), menyimpan handle
 * obj+0x17c[12] + flag obj+0x1ac, dan meng-kill lewat cabang
 * cleanup-nya bila gate mati. Moveset/part/stat/save tidak
 * disentuh; musuh pl31 (aidata), pl lain, mod OFF, dan Frantic
 * asli state 3/4 berjalan original persis. Warna cue mengikuti
 * effect/com.cat pemenang serve (mod v0.14 = oren-kuning).
 * Kill-switch RECOMP_YORUICHI_FRANTIC_ENGINE=0. */
int recomp_hook_senran_yoruichi_frantic(Cpu *c) { /* fn_810caea2; 1=skip */
	static int in_hook;
	if (in_hook) return 0;   /* panggilan asli dari hook ini */
	const uint32_t obj = c->r[0];
	if (!obj) return 0;
	const uint32_t vtable = RD32(obj);
	if (!vtable) return 0;
	const int32_t cast_off = (int32_t)RD32(vtable - 0xcu);
	const uint32_t cast = obj + (uint32_t)cast_off;
	const int gate = repatch_yoruichi_frantic_gate_on
		? repatch_yoruichi_frantic_gate_on() : 0;
	static int kill_switch = -1;
	if (kill_switch < 0) {
		const char *e = getenv("RECOMP_YORUICHI_FRANTIC_ENGINE");
		kill_switch = e && !strcmp(e, "0");
	}
	const int state = (int32_t)RD32(cast + YORUICHI_CAST_STATE_OFF);
	if (!yoruichi_frantic_engine_decide(
			gate, kill_switch, in_hook,
			(int32_t)RD32(cast + YORUICHI_CAST_TYPE_OFF),
			RD32(cast + YORUICHI_CAST_AIDATA_OFF) != 0,
			(int32_t)RD32(cast + YORUICHI_CAST_PL_OFF),
			state))
		return 0;
	const int handles_before = (int32_t)RD32(
		obj + YORUICHI_FRANTIC_OBJ_HANDLES_OFF);
	WR32(cast + YORUICHI_CAST_STATE_OFF,
	     YORUICHI_FRANTIC_SPOOF_STATE);
	in_hook = 1;
	c->r[14] = YORUICHI_FRANTIC_FN_ADDR;
	fn_810caea2(c);   /* engine spawn/kill sendiri */
	in_hook = 0;
	WR32(cast + YORUICHI_CAST_STATE_OFF, (uint32_t)state);
	static uint32_t logged_cast;
	static int logged_handles;
	int handles = 0;
	for (int i = 0; i < YORUICHI_FRANTIC_EMITTERS; i++)
		if ((int32_t)RD32(obj + YORUICHI_FRANTIC_OBJ_HANDLES_OFF
		                  + (uint32_t)i * 4u) > 0)
			handles++;
	if (cast != logged_cast || handles != logged_handles) {
		logged_cast = cast;
		logged_handles = handles;
		fprintf(stderr,
		        "    yoruichi-frantic engine: cast=%#x state-asli=%d->3-sesaat->%d handles %d/12 (sebelum %d) flag=%d gate=1 (fn_810caea2 asli spawn com_inochi00-05 elbow/hand/knee/ankle L/R, state dipulihkan, moveset/part tidak disentuh)\\n",
		        cast, state, state, handles,
		        handles_before > 0 ? 1 : 0,
		        RD8(obj + YORUICHI_FRANTIC_OBJ_ACTIVE_OFF));
	}
	return 1;
}

/* Filter efek oren khusus Ryofu (2026-12-22, arahan Nelliel
 * "filter efek Ryofu saja semua efek oren"; source+simulasi,
 * belum build/HP). Mod v0.15 tidak membawa effect/com.cat
 * (original untuk semua karakter) dan mentransplant semua 206
 * cue com oren-kuning ke effect/pl31.cat cue 71..276 nama/hash
 * duplikat persis. Hook entry spawn fn_8103636e(manager,
 * descriptor): hanya bila gate transplant menyala DAN pemilik
 * descriptor+0xbc = pemain pl31 (type1, tanpa aidata) DAN cue
 * termasuk 206 cue com, descriptor+0x48 diarahkan sesaat ke
 * registry effect/pl31.cat (ditemukan dinamis dari path
 * registry+0x08, wajib loaded) selama fn asli jalan, lalu
 * dipulihkan persis. Nama/hash tidak diganti (transplant
 * duplikat). Karakter lain, musuh Ryofu, zako, mod OFF/v0.14:
 * nol tulis, spawn original com.cat warna asli. Registry
 * pl31 absen = gagal tertutup original (spawn eksplisit gagal
 * tanpa fallback, jadi tidak boleh menebak indeks). Cue juga
 * wajib terbukti ada di object registry pl31 (cue count+0x44,
 * array+4 stride120 fn_81042628): gate latch per proses bisa
 * basi sesudah toggle mod OFF (berlaku load berikutnya tanpa
 * restart), registry pl31 stock tidak punya cue com, redirect
 * ke sana membuat efek hilang bukan original (audit 2026-12-23).
 * Kill-switch RECOMP_YORUICHI_ORANGE_FILTER=0. */
/* Hit/guard dari attacker (2026-12-23, arahan Nelliel fix
 * filter hit guard dari attacker): descriptor tidak punya
 * field attacker (decode fn_8103445c: satu pointer cast
 * +0xbc, hanya valid mode+0x6c==1; mode0 +0xbc sampah stack).
 * Attacker dicatat dari pendaftaran hitbox fn_810d554a
 * (struct+0 attacker, +0x7c hash cue hit), jendela 2500 ms.
 * Keluarga hit/guard terbatas diarahkan bila attacker
 * terakhir pemain Ryofu, atau attacker basi tetapi pemain
 * Ryofu ada di battle (heuristik; risiko hit musuh-ke-zako/
 * partner ikut kuning). Attacker terakhir bukan pemain =
 * original, termasuk hit/guard-break di badan Ryofu.
 * Vc230: keluarga 15->18 cue (+com_st_blow00/01,
 * com_st_slash01; transplant pl31 basis cue 232/233/235
 * terverifikasi) dan com_just_guard00 pertahanan sendiri
 * ikut emas bila owner mode1 terbukti pemain Ryofu walau
 * attacker musuh; musuh Ryofu just-guard (owner pl31 bukan
 * pemain) original, owner tak terbukti fail-closed +
 * log yoruichi-diag terbatas (kandidat hijau 107/111/112/
 * 140/141/175 + art_hatudou + non-206 owner pemain). */
static int senran_yoruichi_attacker_state; /* 1 pemain -1 lain */
static int64_t senran_yoruichi_attacker_ms;
static uint32_t senran_yoruichi_attacker_cast;
static uint32_t senran_yoruichi_player_cast;
static int64_t senran_yoruichi_now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static int senran_yoruichi_cast_is_player_ryofu(uint32_t cast) {
	return cast &&
		(int32_t)RD32(cast + YORUICHI_CAST_TYPE_OFF) == 1 &&
		RD32(cast + YORUICHI_CAST_AIDATA_OFF) == 0 &&
		(int32_t)RD32(cast + YORUICHI_CAST_PL_OFF) == 31;
}
static int senran_yoruichi_player_present(void) {
	if (senran_yoruichi_cast_is_player_ryofu(
			senran_yoruichi_player_cast))
		return 1;
	senran_yoruichi_player_cast = 0;
	for (int i = 0; i < senran_cast_registry_n; i++) {
		const uint32_t cast = senran_cast_registry[i];
		if (senran_yoruichi_cast_is_player_ryofu(cast)) {
			senran_yoruichi_player_cast = cast;
			return 1;
		}
	}
	return 0;
}
static int senran_yoruichi_attacker_recent(void) {
	if (!senran_yoruichi_attacker_state) return 0;
	if (senran_yoruichi_now_ms() - senran_yoruichi_attacker_ms >
	    YORUICHI_ORANGE_ATTACKER_WINDOW_MS)
		return 0;
	return senran_yoruichi_attacker_state;
}
int recomp_hook_senran_yoruichi_hitbox(Cpu *c) { /* fn_810d554a; 0=asli */
	const int gate = repatch_yoruichi_orange_gate_on
		? repatch_yoruichi_orange_gate_on() : 0;
	if (!gate) return 0;
	const uint32_t st = c->r[1];
	if (!st) return 0;
	const uint32_t attacker =
		RD32(st + YORUICHI_ORANGE_HITBOX_ATTACKER_OFF);
	if (!attacker) return 0;
	const int is_player =
		senran_yoruichi_cast_is_player_ryofu(attacker);
	senran_yoruichi_attacker_state = is_player ? 1 : -1;
	senran_yoruichi_attacker_ms = senran_yoruichi_now_ms();
	senran_yoruichi_attacker_cast = attacker;
	if (is_player)
		senran_yoruichi_player_cast = attacker;
	static int said_player, said_other;
	if ((is_player && said_player < 4) ||
	    (!is_player && said_other < 4)) {
		if (is_player) said_player++; else said_other++;
		fprintf(stderr,
		        "    yoruichi-attacker hitbox: attacker=%#x pemain-ryofu=%d pl=%d type=%d aidata=%d cue-hash=%#x (fn_810d554a struct+0/+0x7c, jendela %d ms untuk hit/guard)\n",
		        attacker, is_player,
		        (int32_t)RD32(attacker + YORUICHI_CAST_PL_OFF),
		        (int32_t)RD32(attacker + YORUICHI_CAST_TYPE_OFF),
		        RD32(attacker + YORUICHI_CAST_AIDATA_OFF) != 0,
		        RD32(st + YORUICHI_ORANGE_HITBOX_CUE_OFF),
		        YORUICHI_ORANGE_ATTACKER_WINDOW_MS);
	}
	return 0;
}
static void senran_yoruichi_orange_read_str(uint32_t addr, char *out,
                                            size_t cap) {
	size_t i = 0;
	if (!addr || cap == 0) { if (cap) out[0] = 0; return; }
	for (; i + 1 < cap; i++) {
		const char ch = (char)RD8(addr + (uint32_t)i);
		out[i] = ch;
		if (!ch) return;
	}
	out[i] = 0;
}
int recomp_hook_senran_yoruichi_orange(Cpu *c) { /* fn_8103636e; 1=skip */
	static int in_hook;
	if (in_hook) return 0;   /* panggilan asli dari hook ini */
	const int gate = repatch_yoruichi_orange_gate_on
		? repatch_yoruichi_orange_gate_on() : 0;
	if (!gate) return 0;
	static int kill_switch = -1;
	if (kill_switch < 0) {
		const char *e = getenv("RECOMP_YORUICHI_ORANGE_FILTER");
		kill_switch = e && !strcmp(e, "0");
	}
	if (kill_switch) return 0;
	const uint32_t manager = c->r[0];
	const uint32_t desc = c->r[1];
	if (!manager || !desc) return 0;
	/* Owner +0xbc hanya valid mode attach 1; mode0 world
	 * +0xbc sampah stack, jangan deref (decode 2026-12-23). */
	const int desc_mode =
		(int32_t)RD32(desc + YORUICHI_ORANGE_DESC_MODE_OFF);
	const uint32_t owner = desc_mode == 1
		? RD32(desc + YORUICHI_ORANGE_DESC_OWNER_OFF) : 0;
	const int owner_type = owner
		? (int32_t)RD32(owner + YORUICHI_CAST_TYPE_OFF) : -1;
	const int owner_aidata = owner
		? RD32(owner + YORUICHI_CAST_AIDATA_OFF) != 0 : -1;
	const int owner_pl = owner
		? (int32_t)RD32(owner + YORUICHI_CAST_PL_OFF) : -1;
	const int owner_is_player =
		senran_yoruichi_cast_is_player_ryofu(owner);
	if (owner_is_player)
		senran_yoruichi_player_cast = owner;
	uint32_t cue_hash = RD32(desc + YORUICHI_ORANGE_DESC_HASH_OFF);
	char cue_name[YORUICHI_ORANGE_DESC_NAME_MAX + 1];
	senran_yoruichi_orange_read_str(
		desc + YORUICHI_ORANGE_DESC_NAME_OFF,
		cue_name, sizeof cue_name);
	if (!cue_hash && cue_name[0])
		cue_hash = yoruichi_orange_name_hash(cue_name);
	if (!yoruichi_orange_cue_is_com(cue_hash)) {
		/* Diag audit hijau vc230: spawn non-206 owner
		 * pemain (mis. com_tu) sebelumnya early-return
		 * tanpa log. Log saja, perilaku tidak diubah,
		 * terbatas sekali per hash unik (cap 32). */
		if (owner_is_player) {
			static uint32_t diag_hashes[32];
			static int diag_n;
			int seen_diag = 0;
			for (int i = 0; i < diag_n; i++)
				if (diag_hashes[i] == cue_hash)
					seen_diag = 1;
			if (!seen_diag && diag_n < 32) {
				diag_hashes[diag_n++] = cue_hash;
				fprintf(stderr,
				        "    yoruichi-diag non206-owner-pemain: cue=%s hash=%#x mode=%d owner-pl=%d attacker=%d registry=%d (non-206 com, original, log saja)\\n",
				        cue_name[0] ? cue_name
				                    : "(hash-only)",
				        cue_hash, desc_mode, owner_pl,
				        senran_yoruichi_attacker_recent(),
				        (int32_t)RD32(desc
					+ YORUICHI_ORANGE_DESC_REGISTRY_OFF));
			}
		}
		return 0;
	}
	/* Cue com + gate menyala: cari registry pl31 loaded.
	 * Vc231: path loader semua registry "fx00", jadi
	 * identitas utama entry +0x10 == 6520 (path cadangan).
	 * Entry/path terpilih dicatat untuk log skip/redirect. */
	int pl31_registry = -1;
	int pl31_entry = -1;
	char pl31_path[256] = "";
	for (int i = 0; i < YORUICHI_ORANGE_REGISTRY_COUNT; i++) {
		const uint32_t reg = manager
			+ YORUICHI_ORANGE_MANAGER_REGISTRY_BASE
			+ (uint32_t)i * YORUICHI_ORANGE_MANAGER_REGISTRY_STRIDE;
		if (!RD32(reg + YORUICHI_ORANGE_REGISTRY_LOADED_OFF))
			continue;
		char path[256];
		senran_yoruichi_orange_read_str(
			RD32(reg + YORUICHI_ORANGE_REGISTRY_PATH_OFF),
			path, sizeof path);
		const int entry = (int32_t)RD32(
			reg + YORUICHI_ORANGE_REGISTRY_ENTRY_OFF);
		if (yoruichi_orange_registry_is_pl31(entry, path)) {
			pl31_registry = i;
			pl31_entry = entry;
			snprintf(pl31_path, sizeof pl31_path, "%s", path);
			break;
		}
	}
	const int desc_registry =
		(int32_t)RD32(desc + YORUICHI_ORANGE_DESC_REGISTRY_OFF);
	/* Bukti cue ada di registry pl31 (fn_81042628 persis:
	 * object+0x44 count, object+4 array stride120 hash+0).
	 * Count di luar akal / array kosong = tidak terbukti. */
	int registry_has_cue = 0;
	int registry_cue_count = -1;
	if (pl31_registry >= 0) {
		const uint32_t object = manager
			+ (uint32_t)pl31_registry
				* YORUICHI_ORANGE_OBJECT_STRIDE
			+ YORUICHI_ORANGE_OBJECT_BASE_OFF;
		registry_cue_count = (int32_t)RD32(
			object + YORUICHI_ORANGE_OBJECT_CUE_COUNT_OFF);
		const uint32_t cue_array = RD32(
			object + YORUICHI_ORANGE_OBJECT_CUE_ARRAY_OFF);
		if (cue_array && registry_cue_count > 0 &&
		    registry_cue_count <= YORUICHI_ORANGE_CUE_COUNT_MAX) {
			for (int i = 0; i < registry_cue_count; i++) {
				if (RD32(cue_array + (uint32_t)i
					 * YORUICHI_ORANGE_CUE_REC_SIZE)
				    == cue_hash) {
					registry_has_cue = 1;
					break;
				}
			}
		}
	}
	const int attacker_state = senran_yoruichi_attacker_recent();
	const int player_present = owner_is_player ||
		senran_yoruichi_player_present();
	if (!yoruichi_orange_filter_decide3(gate, kill_switch, in_hook,
			owner_is_player, owner_pl, player_present,
			attacker_state,
			cue_hash, pl31_registry, desc_registry,
			registry_has_cue)) {
		/* Diag audit hijau vc230 (log saja): kandidat
		 * 107/111/112/140/141/175 + art_hatudou yang
		 * skip, sekali per cue unik; just_guard owner
		 * tidak terbukti (mode0/owner kosong) fail-closed
		 * original, sekali per keadaan attacker. */
		if (yoruichi_orange_cue_is_diag_candidate(cue_hash)) {
			static uint32_t cand_hashes[7];
			static int cand_n;
			int seen_cand = 0;
			for (int i = 0; i < cand_n; i++)
				if (cand_hashes[i] == cue_hash)
					seen_cand = 1;
			if (!seen_cand && cand_n < 7) {
				cand_hashes[cand_n++] = cue_hash;
				fprintf(stderr,
				        "    yoruichi-diag skip-kandidat-hijau: cue=%s hash=%#x mode=%d owner-pl=%d owner-pemain=%d pemain-ada=%d attacker=%d registry=%d pl31-registry=%d pl31-cue=%d/%d (original, log saja, perilaku tidak diubah)\\n",
				        cue_name[0] ? cue_name
				                    : "(hash-only)",
				        cue_hash, desc_mode, owner_pl,
				        owner_is_player, player_present,
				        attacker_state, desc_registry,
				        pl31_registry, registry_has_cue,
				        registry_cue_count);
			}
		}
		if (cue_hash == YORUICHI_ORANGE_JUST_GUARD_HASH &&
		    !owner_is_player && owner_pl < 0) {
			static int jg_said[3];
			const int jg_idx = attacker_state + 1;
			if (jg_idx >= 0 && jg_idx < 3 &&
			    !jg_said[jg_idx]) {
				jg_said[jg_idx] = 1;
				fprintf(stderr,
				        "    yoruichi-diag just-guard-owner-tak-terbukti: hash=%#x mode=%d owner-pl=%d pemain-ada=%d attacker=%d (fail-closed original, tanpa heuristik basi)\\n",
				        cue_hash, desc_mode, owner_pl,
				        player_present, attacker_state);
			}
		}
		/* Bukti log per cue unik (bukan 16 total): cue com
		 * yang TIDAK diarahkan + mode/attacker supaya log HP
		 * membuktikan arah hit/guard, bukan diasumsikan. */
		static uint32_t skip_hashes[YORUICHI_ORANGE_CUE_COUNT];
		static int skip_n;
		int seen_skip = 0;
		for (int i = 0; i < skip_n; i++)
			if (skip_hashes[i] == cue_hash) seen_skip = 1;
		if (!seen_skip && skip_n < YORUICHI_ORANGE_CUE_COUNT) {
			skip_hashes[skip_n++] = cue_hash;
			fprintf(stderr,
			        "    yoruichi-orange skip: cue=%s hash=%#x mode=%d owner-pl=%d type=%d aidata=%d owner-pemain=%d pemain-ada=%d attacker=%d registry=%d pl31-registry=%d pl31-entry=%d pl31-path=%s manager=%#x pl31-cue=%d/%d (original, warna asli; attacker 1=pemain -1=bukan 0=basi)\\n",
			        cue_name[0] ? cue_name : "(hash-only)",
			        cue_hash, desc_mode, owner_pl, owner_type,
			        owner_aidata, owner_is_player,
			        player_present, attacker_state,
			        desc_registry, pl31_registry, pl31_entry,
			        pl31_path[0] ? pl31_path : "-", manager,
			        registry_has_cue, registry_cue_count);
		}
		return 0;
	}
	WR32(desc + YORUICHI_ORANGE_DESC_REGISTRY_OFF,
	     (uint32_t)pl31_registry);
	in_hook = 1;
	c->r[14] = YORUICHI_ORANGE_SPAWN_FN;
	fn_8103636e(c);   /* spawn asli dari registry pl31 oren */
	in_hook = 0;
	WR32(desc + YORUICHI_ORANGE_DESC_REGISTRY_OFF,
	     (uint32_t)desc_registry);
	static uint32_t logged_hashes[YORUICHI_ORANGE_CUE_COUNT];
	static int logged_n;
	int seen = 0;
	for (int i = 0; i < logged_n; i++)
		if (logged_hashes[i] == cue_hash) seen = 1;
	if (!seen && logged_n < YORUICHI_ORANGE_CUE_COUNT) {
		logged_hashes[logged_n++] = cue_hash;
		fprintf(stderr,
		        "    yoruichi-orange redirect: cue=%s hash=%#x mode=%d owner-pl=%d owner-pemain=%d pemain-ada=%d attacker=%d registry %d->%d pl31-entry=%d pl31-path=%s manager=%#x (hit/guard dari attacker, descriptor dipulihkan) [%d/206 cue terbukti]\\n",
		        cue_name[0] ? cue_name : "(hash-only)", cue_hash,
		        desc_mode, owner_pl, owner_is_player,
		        player_present, attacker_state,
		        desc_registry, pl31_registry, pl31_entry,
		        pl31_path[0] ? pl31_path : "-", manager, logged_n);
	}
	return 1;
}

/* Perbesar limit loader efek (arahan Nelliel 2026-12-22
 * "perbesar limit loader efeknya"; source+simulasi, belum build/HP).
 * Log vc224: effect/pl31.cat Yoruichi v0.15-blend cue277/model139/
 * texture216 force-close saat Free Battle loading.  Akarnya dua
 * array pointer model kapasitas 128: stack caller fn_810373aa
 * (sp+0x10, counter sp+0x210/0x214, canary sp+0x218) dan inline
 * registry fn_81035e40 (manager+idx*0x214+0x1594, field alloc
 * tepat sesudah slot128).  Cue277 heap count-driven dan texture216
 * di bawah array stack loader 512, jadi yang diperbesar hanya
 * array model: 128 -> heap guest 512.
 *
 * Caller: state2 di-pre-scan count semua entry (fn_81053302
 * murni baca). Semua <=128 = fn asli persis (vc228 com104
 * stock tidak disentuh selain pre-scan+log). Ada >128 =
 * replikasi persis dengan scratch heap 512 mengganti stack
 * array; alloc scratch gagal = fail-closed return tanpa
 * ubah obj (jangan jalur asli overflow vc224).  Urutan helper guest, indeks model awal
 * r6=0 selalu (decode ulang audit 2026-12-23: r6 guest disetel
 * dari r0=0 di 0x810373cc/d2, flag manager hanya argumen assert
 * r0; model i -> array[i], final obj+44/+48=0, return 0.
 * Replikasi lama memakai r6=manager?1:0 sehingga array model
 * terotasi satu + state akhir 1, hanya jalur >128), cabang
 * path child>=2/<2, assert/log guest, append entry ke
 * obj+0x54 sama seperti generated fn_810373aa.  Count>512 ditolak per entry
 * (loader dilewati, entry tetap di-append) supaya tidak overflow.
 *
 * Loader: count<=128 fn asli persis.  Count129..512 mengalokasi
 * heap array per manager+registry slot; tiga situs generated
 * pembentuk alamat inline memakai senran_effect_model_array_offset
 * sehingga copy loop, loop init vtable, dan object+0x58 semua
 * menunjuk heap yang sama.  Consumer membaca object+0x58, jadi
 * spawn cue model indeks>=128 memakai pointer heap.  Reload slot
 * yang sama memakai ulang heap; unload satu/semua/destroy
 * membebaskannya dan mengembalikan object+0x58 ke inline sebelum
 * fn asli memset registry.  Kill-switch
 * RECOMP_EFFECT_LOADER_GROW=0 = jalur original vc224. */
typedef struct {
	uint32_t manager;
	int idx;
	uint32_t heap;
	int count;
	int state; /* 0 kosong 1 ready 2 reserved-alloc 3 freeing */
} SenranEffectGrow;
static SenranEffectGrow senran_effect_grow[64];
static pthread_mutex_t senran_effect_grow_mu = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int senran_effect_caller_in_hook;

static int senran_effect_grow_enabled(void)
{
	static int enabled = -1;
	if (enabled < 0) {
		const char *e = getenv("RECOMP_EFFECT_LOADER_GROW");
		enabled = !(e && !strcmp(e, "0"));
	}
	return enabled;
}

/* Dipanggil tiga situs generated fn_81035e40 yang semula membentuk
 * manager_base+0x1594.  Tanpa heap grow, offset asli persis. */
uint32_t senran_effect_model_array_offset(uint32_t manager_base)
{
	if (!senran_effect_grow_enabled())
		return EFFECT_LOADER_MODEL_ARRAY_OFF;
	uint32_t heap = 0;
	pthread_mutex_lock(&senran_effect_grow_mu);
	for (int i = 0; i < 64; i++) {
		if (!senran_effect_grow[i].heap ||
		    (senran_effect_grow[i].state != 1 &&
		     senran_effect_grow[i].state != 3))
			continue;
		if (effect_loader_manager_base(senran_effect_grow[i].manager,
		                               senran_effect_grow[i].idx)
		    == manager_base) {
			heap = senran_effect_grow[i].heap;
			break;
		}
	}
	pthread_mutex_unlock(&senran_effect_grow_mu);
	return effect_loader_array_offset(manager_base, heap);
}

static uint32_t senran_effect_guest_call(Cpu *c, GuestFn fn, uint32_t lr,
                                         uint32_t a0, uint32_t a1,
                                         uint32_t a2, uint32_t a3,
                                         const uint32_t stack_args[4],
                                         int n_stack_args)
{
	uint32_t saved[16];
	uint64_t vsaved[32];
	uint32_t flags[5] = { c->n, c->z, c->c, c->v, c->q };
	const uint32_t fpscr = c->fpscr;
	memcpy(saved, c->r, sizeof saved);
	memcpy(vsaved, c->vfp.d, sizeof vsaved);
	if (n_stack_args > 0) {
		c->r[13] = saved[13] - 16u;
		for (int i = 0; i < 4; i++)
			WR32(c->r[13] + (uint32_t)i * 4u,
			     i < n_stack_args ? stack_args[i] : 0);
	}
	c->r[0] = a0; c->r[1] = a1; c->r[2] = a2; c->r[3] = a3;
	c->r[14] = lr;
	fn(c);
	const uint32_t ret = c->r[0];
	const uint32_t stop = c->stop;
	memcpy(c->r, saved, sizeof saved);
	memcpy(c->vfp.d, vsaved, sizeof vsaved);
	c->n = flags[0]; c->z = flags[1]; c->c = flags[2];
	c->v = flags[3]; c->q = flags[4]; c->fpscr = fpscr;
	c->stop = stop;
	return ret;
}

int recomp_hook_senran_effect_caller(Cpu *c) {   /* fn_810373aa; 1=skip */
	if (!senran_effect_grow_enabled() || senran_effect_caller_in_hook)
		return 0;
	const uint32_t obj = c->r[0];
	if (!obj)
		return 0;
	if ((int32_t)RD32(obj + 0x44u) <= 0)
		return 0;   /* fn asli return1 */
	if ((int32_t)RD32(obj + 0x48u) != 2)
		return 0;   /* state0/1/>2 fn asli persis */
	const uint32_t manager = RD32(obj + 0x4cu);
	/* r6 guest selalu 0 (0x810373cc movs r0,#0; 0x810373d2
	 * adds r6,r0; flag manager sesudahnya hanya r0 assert).
	 * Indeks model mulai 0, stack arg loader child<2 = r6,
	 * final obj+44/+48 = r6, return r6. */
	const uint32_t r6 = 0;
	/* Pre-scan count semua entry: fn_81053302 murni baca
	 * int16 entry_rec+0x50. Jangan panggil fn_810526fc di
	 * sini (bagian urutan asli/replikasi). Semua <=128 =
	 * fungsi asli persis; log semua count state2. */
	const int prescan_entries = (int32_t)RD32(obj + 0x44u);
	int prescan_max = 0;
	char prescan_counts[160];
	size_t prescan_len = 0;
	prescan_counts[0] = 0;
	senran_effect_caller_in_hook = 1;
	for (int i = 0; i < prescan_entries && !c->stop; i++) {
		const uint32_t entry = RD32(obj + 0x4u + (uint32_t)i * 4u);
		const int32_t count = (int32_t)senran_effect_guest_call(
			c, fn_81053302, 0x8103744bu, entry, 0, 0, 0, NULL, 0);
		if (count > prescan_max)
			prescan_max = count;
		if (i < 16 && prescan_len + 16 < sizeof prescan_counts) {
			const int wrote = snprintf(
				prescan_counts + prescan_len,
				sizeof prescan_counts - prescan_len,
				"%s%d", i ? "," : "", count);
			if (wrote > 0)
				prescan_len += (size_t)wrote;
		}
	}
	senran_effect_caller_in_hook = 0;
	if (c->stop) {
		fprintf(stderr,
		        "    effect-loader-grow caller: pre-scan STOP obj=%#x manager=%#x entries=%d counts=[%s] max-model=%d, fn asli dilewati\n",
		        obj, manager, prescan_entries, prescan_counts,
		        prescan_max);
		c->r[0] = 1;   /* bukan sukses state2 (return asli 0) */
		return 1;
	}
	if (!effect_loader_caller_replicate(prescan_max)) {
		fprintf(stderr,
		        "    effect-loader-grow caller: obj=%#x manager=%#x entries=%d counts=[%s] max-model=%d keputusan=original (semua <=%d, fn asli persis)\n",
		        obj, manager, prescan_entries, prescan_counts,
		        prescan_max, EFFECT_LOADER_INLINE_MAX);
		return 0;
	}
	const uint32_t scratch = senran_part_guest_alloc_align(
		c, 16, EFFECT_LOADER_GROW_MAX * 4u);
	if (!scratch) {
		/* Fail-closed: jangan return 0 ke jalur asli
		 * (overflow stack vc224). Obj+0x44/+0x48 tidak
		 * diubah supaya state2 bisa dicoba lagi. */
		fprintf(stderr,
		        "    effect-loader-grow caller: GAGAL alloc scratch heap %d model obj=%#x manager=%#x entries=%d counts=[%s] max-model=%d, FAIL-CLOSED tanpa ubah obj (bukan jalur original overflow)\n",
		        EFFECT_LOADER_GROW_MAX, obj, manager,
		        prescan_entries, prescan_counts, prescan_max);
		c->r[0] = 1;   /* bukan sukses state2 (return asli 0) */
		return 1;
	}
	memset(G(scratch), 0, EFFECT_LOADER_GROW_MAX * 4u);
	senran_effect_caller_in_hook = 1;
	int entries = 0, grown = 0, rejected = 0, max_count = 0;
	for (int i = 0; i < (int32_t)RD32(obj + 0x44u) && !c->stop; i++) {
		const uint32_t entry = RD32(obj + 0x4u + (uint32_t)i * 4u);
		senran_effect_guest_call(c, fn_810526fc, 0x81037441u,
		                         entry, 0, 0, 0, NULL, 0);
		if (c->stop)
			break;
		const int32_t count = (int32_t)senran_effect_guest_call(
			c, fn_81053302, 0x8103744bu, entry, 0, 0, 0, NULL, 0);
		if (c->stop)
			break;
		if (count > max_count)
			max_count = count;
		const enum effect_loader_action action =
			effect_loader_action_for_count(count);
		if (action == EFFECT_LOADER_REJECT) {
			rejected++;
			fprintf(stderr,
			        "    effect-loader-grow caller: TOLAK entry=%d count=%d >%d obj=%#x manager=%#x (loader dilewati, tidak overflow stack/registry)\\n",
			        entry, count, EFFECT_LOADER_GROW_MAX, obj, manager);
		} else {
			if (action == EFFECT_LOADER_GROW)
				grown++;
			/* Persis guest: model 0..count-1 -> array[m]
			 * (r7=[sp+0x214]=r6=0, str [r6,#0x10] r6+=4).
			 * Loader copy/init count slot yang sama, tidak
			 * ada rotasi dan tidak ada slot sisa stack. */
			for (int32_t m = 0; m < count && !c->stop; m++) {
				const uint32_t model = senran_effect_guest_call(
					c, fn_81052f34, 0x8103745fu,
					entry, (uint32_t)m, 0, 0, NULL, 0);
				WR32(scratch + (uint32_t)m * 4u, model);
			}
			if (c->stop)
				break;
			const uint32_t node = senran_effect_guest_call(
				c, fn_81052ec6, 0x81037471u,
				entry, 0, 0, 0, NULL, 0);
			if (c->stop)
				break;
			if (node) {
				const uint32_t path = senran_effect_guest_call(
					c, fn_81224d8e, 0x81037497u,
					node, 5, 0, 0, NULL, 0);
				const int32_t children = (int32_t)
					senran_effect_guest_call(
						c, fn_81224d7c, 0x810374a1u,
						node, 5, 0, 0, NULL, 0);
				if (c->stop)
					break;
				if (children >= 2) {
					senran_effect_guest_call(
						c, fn_81229a80, 0x810374bbu,
						((int32_t)RD32(obj + 0x50u) >= 0)
							? 1u : 0u,
						0x81363b94u, 0, 0, NULL, 0);
					const uint32_t child =
						senran_effect_guest_call(
							c, fn_81224d8e, 0x810374c5u,
							node, 5, 1, 0, NULL, 0);
					const uint32_t stack_args[4] = {
						(uint32_t)count, child,
						RD32(obj + 0x50u), 0xffffffffu
					};
					senran_effect_guest_call(
						c, fn_81035e40, 0x810374e5u,
						manager, path, entry, scratch,
						stack_args, 4);
					if (!c->stop)
						senran_effect_guest_call(
							c, fn_81229a5c, 0x810374f7u,
							0x81363bc4u, RD32(obj + 0x50u),
							entry, 0, NULL, 0);
				} else {
					const uint32_t stack_args[4] = {
						(uint32_t)count, r6,
						0xffffffffu, 0xffffffffu
					};
					senran_effect_guest_call(
						c, fn_81035e40, 0x81037529u,
						manager, path, entry, scratch,
						stack_args, 4);
				}
				if (c->stop)
					break;
				const uint32_t loaded = RD32(obj + 0x94u);
				WR32(obj + 0x54u + loaded * 4u, entry);
				WR32(obj + 0x94u, loaded + 1u);
				entries++;
			}
		}
		if (action == EFFECT_LOADER_REJECT && !c->stop) {
			/* Samakan append attempted-load hanya bila node path
			 * ada, seperti cabang loader; registry entry absen. */
			const uint32_t node = senran_effect_guest_call(
				c, fn_81052ec6, 0x81037471u,
				entry, 0, 0, 0, NULL, 0);
			if (node && !c->stop) {
				const uint32_t loaded = RD32(obj + 0x94u);
				WR32(obj + 0x54u + loaded * 4u, entry);
				WR32(obj + 0x94u, loaded + 1u);
				entries++;
			}
		}
	}
	senran_effect_caller_in_hook = 0;
	if (!c->stop) {
		WR32(obj + 0x44u, r6);
		WR32(obj + 0x48u, r6);
	}
	/* Scratch caller hanya sumber copy loader; registry grow
	 * punya heap array sendiri, jadi scratch selalu dibebaskan. */
	{
		uint32_t saved[16];
		uint64_t vsaved[32];
		memcpy(saved, c->r, sizeof saved);
		memcpy(vsaved, c->vfp.d, sizeof vsaved);
		senran_part_guest_free(c, scratch);
		memcpy(c->r, saved, sizeof saved);
		memcpy(c->vfp.d, vsaved, sizeof vsaved);
	}
	fprintf(stderr,
	        "    effect-loader-grow caller: obj=%#x manager=%#x entries=%d counts=[%s] max-model=%d keputusan=replicate grow=%d tolak=%d scratch=%#x kapasitas %d->%d (state2 heap, stock original)\n",
	        obj, manager, entries, prescan_counts, max_count,
	        grown, rejected, scratch, EFFECT_LOADER_INLINE_MAX,
	        EFFECT_LOADER_GROW_MAX);
	c->r[0] = r6;
	return 1;
}

/* Bebaskan heap grow satu slot (idx<0 = slot ready mana pun
 * manager ini). Record ditandai freeing di dalam lock,
 * alloc/free guest di luar lock (guest malloc/free bisa
 * memicu hook lain yang mengambil mutex ini). Validasi
 * kepemilikan: object+0x58 harus == heap; bila tidak sama
 * record stale (manager dibebaskan/dialokasi ulang alamat
 * sama) -> hapus record TANPA free dan tanpa menulis field
 * (leak kecil lebih aman dari double-free/korupsi objek
 * baru). Return 1 bila ada record ready yang dilepas. */
static int senran_effect_grow_release(Cpu *c, uint32_t manager,
                                      int idx, const char *via)
{
	SenranEffectGrow *slot = NULL;
	pthread_mutex_lock(&senran_effect_grow_mu);
	for (int i = 0; i < 64; i++) {
		if (senran_effect_grow[i].state != 1 ||
		    senran_effect_grow[i].manager != manager)
			continue;
		if (idx >= 0 && senran_effect_grow[i].idx != idx)
			continue;
		slot = &senran_effect_grow[i];
		slot->state = 3; /* freeing */
		break;
	}
	if (!slot) {
		pthread_mutex_unlock(&senran_effect_grow_mu);
		return 0;
	}
	const int slot_idx = slot->idx;
	const uint32_t heap = slot->heap;
	const int count = slot->count;
	pthread_mutex_unlock(&senran_effect_grow_mu);
	const uint32_t field =
		effect_loader_object_model_array_field(manager, slot_idx);
	const uint32_t field_value = RD32(field);
	if (field_value == heap) {
		/* Kembalikan object+0x58 ke inline (yang akan
		 * dinolkan unload asli) sebelum heap dibebaskan,
		 * supaya tidak ada dangling heap pointer. */
		WR32(field, effect_loader_inline_array(manager, slot_idx));
		uint32_t saved[16];
		uint64_t vsaved[32];
		memcpy(saved, c->r, sizeof saved);
		memcpy(vsaved, c->vfp.d, sizeof vsaved);
		senran_part_guest_free(c, heap);
		memcpy(c->r, saved, sizeof saved);
		memcpy(c->vfp.d, vsaved, sizeof vsaved);
		fprintf(stderr,
		        "    effect-loader-grow unload: via=%s manager=%#x registry=%d count=%d heap=%#x dibebaskan object+0x58->inline=%#x\n",
		        via, manager, slot_idx, count, heap,
		        effect_loader_inline_array(manager, slot_idx));
	} else {
		fprintf(stderr,
		        "    effect-loader-grow unload: via=%s manager=%#x registry=%d count=%d heap=%#x STALE object+0x58=%#x != heap, record dihapus tanpa free/tulis field (anti double-free)\n",
		        via, manager, slot_idx, count, heap, field_value);
	}
	pthread_mutex_lock(&senran_effect_grow_mu);
	slot->manager = 0;
	slot->idx = 0;
	slot->heap = 0;
	slot->count = 0;
	slot->state = 0;
	pthread_mutex_unlock(&senran_effect_grow_mu);
	return 1;
}

int recomp_hook_senran_effect_loader(Cpu *c) {   /* fn_81035e40; 1=skip */
	if (!senran_effect_grow_enabled())
		return 0;
	const uint32_t manager = c->r[0];
	const uint32_t path = c->r[1];
	const int32_t entry = (int32_t)c->r[2];
	const int32_t count = (int32_t)RD32(c->r[13]);
	const int32_t requested = (int32_t)RD32(c->r[13] + 12u);
	char path_str[256];
	senran_yoruichi_orange_read_str(path, path_str, sizeof path_str);
	const enum effect_loader_action action =
		effect_loader_action_for_count(count);
	if (action == EFFECT_LOADER_REJECT) {
		fprintf(stderr,
		        "    effect-loader-grow loader: TOLAK count=%d >%d manager=%#x entry=%d path=%s requested=%d keputusan=reject (tidak overflow)\n",
		        count, EFFECT_LOADER_GROW_MAX, manager, entry,
		        path_str[0] ? path_str : "(path kosong)", requested);
		return 1;
	}
	if (!manager) {
		if (action == EFFECT_LOADER_GROW) {
			fprintf(stderr,
			        "    effect-loader-grow loader: TOLAK count=%d manager=0 entry=%d path=%s keputusan=reject\n",
			        count, entry,
			        path_str[0] ? path_str : "(path kosong)");
			return 1;
		}
		fprintf(stderr,
		        "    effect-loader-grow loader: manager=0 entry=%d count=%d path=%s requested=%d keputusan=original\n",
		        entry, count,
		        path_str[0] ? path_str : "(path kosong)", requested);
		return 0;
	}
	uint32_t loaded[EFFECT_LOADER_REGISTRY_N];
	for (int i = 0; i < EFFECT_LOADER_REGISTRY_N; i++)
		loaded[i] = RD32(manager + EFFECT_LOADER_LOADED_OFF
		                 + (uint32_t)i * EFFECT_LOADER_REGISTRY_STRIDE);
	const int idx = effect_loader_pick_registry(requested, loaded);
	if (action == EFFECT_LOADER_ORIGINAL) {
		/* Stock <=128: fn asli persis. Bila slot tujuan
		 * masih punya heap grow (reload stock sesudah
		 * grow), bebaskan + object+0x58=inline dulu
		 * supaya benar-benar stock dan heap tidak bocor
		 * sampai unload. */
		int released = 0;
		if (idx >= 0)
			released = senran_effect_grow_release(
				c, manager, idx, "stock-reload");
		fprintf(stderr,
		        "    effect-loader-grow loader: manager=%#x registry=%d entry=%d count=%d path=%s requested=%d keputusan=original%s (fn asli persis)\n",
		        manager, idx, entry, count,
		        path_str[0] ? path_str : "(path kosong)", requested,
		        released ? " heap-grow-dibebaskan" : "");
		return 0;
	}
	if (idx < 0) {
		if (requested >= 0) {
			fprintf(stderr,
			        "    effect-loader-grow loader: TOLAK slot eksplisit %d count=%d manager=%#x entry=%d path=%s keputusan=reject\n",
			        requested, count, manager, entry,
			        path_str[0] ? path_str : "(path kosong)");
			return 1;
		}
		fprintf(stderr,
		        "    effect-loader-grow loader: manager=%#x registry=-1 entry=%d count=%d path=%s requested=%d keputusan=original-8slot-penuh (fn asli no-op)\n",
		        manager, entry, count,
		        path_str[0] ? path_str : "(path kosong)", requested);
		return 0;   /* 8 slot penuh: fn asli no-op sebelum copy */
	}
	pthread_mutex_lock(&senran_effect_grow_mu);
	SenranEffectGrow *slot = NULL, *empty = NULL;
	for (int i = 0; i < 64; i++) {
		if (senran_effect_grow[i].state != 0
		    && senran_effect_grow[i].manager == manager
		    && senran_effect_grow[i].idx == idx)
			slot = &senran_effect_grow[i];
		if (senran_effect_grow[i].state == 0 && !empty)
			empty = &senran_effect_grow[i];
	}
	if (slot && slot->state == 1) {
		memset(G(slot->heap), 0, EFFECT_LOADER_GROW_MAX * 4u);
		slot->count = count;
		const uint32_t heap = slot->heap;
		pthread_mutex_unlock(&senran_effect_grow_mu);
		fprintf(stderr,
		        "    effect-loader-grow loader: REUSE manager=%#x registry=%d entry=%d count=%d path=%s kapasitas %d->%d heap=%#x inline=%#x object-model-field=%#x keputusan=grow-reuse\n",
		        manager, idx, entry, count,
		        path_str[0] ? path_str : "(path kosong)",
		        EFFECT_LOADER_INLINE_MAX, EFFECT_LOADER_GROW_MAX,
		        heap, effect_loader_inline_array(manager, idx),
		        effect_loader_object_model_array_field(manager, idx));
		return 0;   /* fn asli copy/init/object ke heap via offset */
	}
	if (slot) {
		const int busy_state = slot->state;
		pthread_mutex_unlock(&senran_effect_grow_mu);
		fprintf(stderr,
		        "    effect-loader-grow loader: TOLAK slot sibuk state=%d count=%d manager=%#x registry=%d entry=%d path=%s keputusan=reject\n",
		        busy_state, count, manager, idx, entry,
		        path_str[0] ? path_str : "(path kosong)");
		return 1;
	}
	if (!empty) {
		pthread_mutex_unlock(&senran_effect_grow_mu);
		fprintf(stderr,
		        "    effect-loader-grow loader: TOLAK tabel heap penuh count=%d manager=%#x registry=%d entry=%d path=%s keputusan=reject\n",
		        count, manager, idx, entry,
		        path_str[0] ? path_str : "(path kosong)");
		return 1;
	}
	/* Reserve di dalam lock, alloc guest di luar lock,
	 * publish di dalam lock. */
	empty->manager = manager;
	empty->idx = idx;
	empty->heap = 0;
	empty->count = count;
	empty->state = 2; /* reserved */
	pthread_mutex_unlock(&senran_effect_grow_mu);
	const uint32_t heap = senran_part_guest_alloc_align(
		c, 16, EFFECT_LOADER_GROW_MAX * 4u);
	if (!heap) {
		pthread_mutex_lock(&senran_effect_grow_mu);
		empty->manager = 0;
		empty->idx = 0;
		empty->count = 0;
		empty->state = 0;
		pthread_mutex_unlock(&senran_effect_grow_mu);
		fprintf(stderr,
		        "    effect-loader-grow loader: GAGAL alloc heap count=%d manager=%#x registry=%d entry=%d path=%s keputusan=reject (loader dilewati, tidak overflow)\n",
		        count, manager, idx, entry,
		        path_str[0] ? path_str : "(path kosong)");
		return 1;
	}
	memset(G(heap), 0, EFFECT_LOADER_GROW_MAX * 4u);
	pthread_mutex_lock(&senran_effect_grow_mu);
	empty->heap = heap;
	empty->state = 1; /* ready */
	pthread_mutex_unlock(&senran_effect_grow_mu);
	fprintf(stderr,
	        "    effect-loader-grow loader: manager=%#x registry=%d entry=%d count=%d path=%s kapasitas %d->%d heap=%#x inline=%#x object-model-field=%#x keputusan=grow (copy/init/object+0x58 heap)\n",
	        manager, idx, entry, count,
	        path_str[0] ? path_str : "(path kosong)",
	        EFFECT_LOADER_INLINE_MAX, EFFECT_LOADER_GROW_MAX, heap,
	        effect_loader_inline_array(manager, idx),
	        effect_loader_object_model_array_field(manager, idx));
	return 0;   /* fn asli jalan, tiga situs inline dialihkan heap */
}

static int senran_effect_grow_unload(Cpu *c, uint32_t manager, int idx,
                                     const char *via)
{
	if (!manager)
		return 0;
	while (senran_effect_grow_release(c, manager, idx, via))
		;
	return 0;   /* unload/destroy guest asli tetap jalan */
}

int recomp_hook_senran_effect_unload_one(Cpu *c) {   /* fn_81035c0a */
	return senran_effect_grow_unload(c, c->r[0], (int32_t)c->r[1],
	                                 "fn_81035c0a");
}

int recomp_hook_senran_effect_unload_all(Cpu *c) {   /* fn_81035c8e */
	return senran_effect_grow_unload(c, c->r[0], -1, "fn_81035c8e");
}

int recomp_hook_senran_effect_destroy(Cpu *c) {   /* fn_81035d28 */
	return senran_effect_grow_unload(c, c->r[0], -1, "fn_81035d28");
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
	/* vc213: musuh panel tidak ter-log karena counter global
	 * sudah >16 oleh zako param50 sebelum boss spawn (call#17+),
	 * walau cast-init-nya jalan (enemy cast identified +
	 * registry n=4). Cast type1 di sesi selalu di-log (pemain+
	 * musuh saja, zako type2 tetap throttle). */
	if (++calls <= 3 || calls % 100 == 0 ||
	    (fb_session_active() && calls <= 16) ||
	    (fb_session_active() && c->r[0] &&
	     RD32(c->r[0] + 0x1c) == 1))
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
			senran_practice_player_cast_gen = -1;
		}
		if (!senran_practice_player_cast) {
			senran_practice_player_cast = c->r[0];
			senran_practice_player_cast_gen = gen_seen;
		}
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
		    ? senran_fb_enemy_level_cap(want_enemy) : orig_level;
		if (level != orig_level) WR32(desc + 0x28, (uint32_t)level);
		fprintf(stderr, "    practice ai: boss descriptor param=%d ai=%s(%d) level %d -> %d generation=%d (v173 AI perilaku saja, level tidak diskala Practice)\n",
		        want_enemy, senran_practice_names[ai], ai, orig_level, level,
		        fb_session_generation());
	} else if (level_mode == SENRAN_FB_LEVEL_BOTH &&
	           orig_level != senran_fb_enemy_level_cap(want_enemy)) {
		WR32(desc + 0x28,
		     (uint32_t)senran_fb_enemy_level_cap(want_enemy));
		fprintf(stderr, "    freebattle level: enemy boss descriptor param=%d level %d -> %d generation=%d (v153 session-only, vc213 cap aiNN pl33/pl34=44)\n",
		        want_enemy, orig_level,
		        senran_fb_enemy_level_cap(want_enemy),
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
	const int next = (int32_t)RD32(0x8142612cu);
	/* Pending-exit + SetData manual di scene12: complete
	 * exit lama dulu (restore), baru SetData jalan sebagai
	 * misi manual murni. Di scene11 pending tetap utuh:
	 * cabang pause-abort/retry di bawah yang memutuskan. */
	if (fb_exit_pending() && !senran_fb_internal_setdata &&
	    current == FB_SESSION_SCENE_DOJO)
		senran_fb_complete_pending_exit("setdata-manual-scene12",
		                               FB_EXIT_COMPLETE_LANDED12);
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
		/* Retry hanya membatalkan pending-exit bila guest
		 * benar-benar membatalkan transisi (next balik -1
		 * selagi current=11). next=12 tetap terantre =
		 * exit lanjut, pending tidak disentuh. */
		if (fb_exit_pending() && next == -1) {
			fb_exit_pending_cancel(
				"retry SetData(1,25) guest batalkan exit next=-1");
			/* Intercept exit sudah menyetel byte8f4c=1
			 * (pane3 Nirkabel); exit batal = battle
			 * lanjut, byte wajib dibersihkan supaya
			 * tidak bocor ke entri Dojo manual
			 * berikutnya (integrasi 2026-12-23). */
			if (RD8(FB_GUEST_WIRELESS_RETURN_ADDR)) {
				WR8(FB_GUEST_WIRELESS_RETURN_ADDR, 0);
				fprintf(stderr,
				        "    freebattle session: byte8f4c 1->0 retry batalkan exit, wireless-return tidak bocor\n");
			}
		}
		fb_session_descriptor_reset("retry SetData(1,25) di battle (v172)");
		/* Retry generation sama: cast lama bisa dibebaskan/
		 * dipakai ulang, jendela fb-end battle lama tidak
		 * boleh terbawa. Cast baru diidentifikasi cast-init. */
		senran_practice_player_cast = senran_practice_enemy_cast = 0;
		senran_practice_player_cast_gen = -1;
		senran_practice_enemy_cast_gen = -1;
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
/* Miyabi botak dressing (log v195): index6/7 builder fn_810eca58
 * adalah rambut (sb6/sb7, tabel string _hair), bukan aksesoris
 * kosong. hr01_L mod ter-serve, tetapi arena CAT-nya gagal
 * placement lender fn_81050972 (kapasitas lender terlampaui:
 * kursor CPU mod mencapai 0x91d40, orig ~0x1d580), jadi base
 * arena 0 dan descriptor tmd=0x20 sub=0x91d40 diskip part-guard.
 * Fix sempit dari mekanisme v165/v166 joint_grow.h tanpa
 * joint-grow/hair-drive: sesudah fn_8105256e asli, arena yang
 * base-nya kosong padahal cap terisi dideploy di luar lender
 * (pool seperti jalur lender<0, fallback guest-malloc bila pool
 * penuh), dinolkan, dipasang, dicatat untuk reuse, dan di-unlink
 * dari list lender agar compaction fn_81052c22 tidak
 * memindahkannya kembali. Entry stok ter-deploy tidak disentuh.
 * Kill switch RECOMP_SENRAN_CAT_ARENA_OFF. Detail cat_arena.h +
 * audit-miyabi-bald-20261220/simulate_dressing_arena.py. */
#include "cat_arena.h"
void fn_8105256e(Cpu *c);   /* CAT arena size/place(file,raw) */
void fn_810575e6(Cpu *c);   /* pool alloc(type,align,size,file,tag,line) */
static struct { uint32_t file, ptr, size; int gpu; }
	senran_cat_arenas[CAT_ARENA_REGISTRY_MAX];
static unsigned senran_cat_arena_n, senran_cat_arena_count;
static _Thread_local int senran_cat_arena_guard;
static int senran_cat_arena_off(void) {
	static int off = -1;
	if (off < 0) {
		const char *e = getenv("RECOMP_SENRAN_CAT_ARENA_OFF");
		off = e && *e && *e != '0';
	}
	return off;
}
static uint32_t senran_cat_chunk_entry(uint32_t file) {
	const uint32_t base = RD32(CAT_ARENA_CHUNK_BASE);
	const uint32_t count = RD32(CAT_ARENA_CHUNK_COUNT);
	if (!cat_arena_ptr_ok(base) || file >= count || count > 8192u)
		return 0;
	return base + file * CAT_ARENA_ENTRY_STRIDE;
}
static uint32_t senran_cat_pool_alloc(Cpu *c, int gpu, uint32_t size) {
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	uint64_t vsaved[32]; memcpy(vsaved, c->vfp.d, sizeof vsaved);
	c->r[13] -= 16u;
	WR32(c->r[13], 0x81364210u);       /* Chunk.cpp-ish file string */
	WR32(c->r[13] + 4u, gpu ? 0x71fu : 0x711u);
	c->r[0] = (uint32_t)cat_arena_pool_type(gpu);
	c->r[1] = cat_arena_align(gpu); c->r[2] = size;
	c->r[3] = 0x81364014u;             /* tag, jalur lender<0 */
	c->r[14] = 0x8105265au;
	fn_810575e6(c);
	const uint32_t p = c->r[0];
	memcpy(c->r, saved, sizeof saved);
	memcpy(c->vfp.d, vsaved, sizeof vsaved);
	return p;
}
static void senran_cat_unlink(uint32_t entry, int32_t lender, int gpu) {
	if (!cat_arena_lender_ok(lender)) return;
	const uint32_t po = cat_arena_prev_off(gpu);
	const uint32_t no = cat_arena_next_off(gpu);
	const uint32_t prev = RD32(entry + po), next = RD32(entry + no);
	if (cat_arena_ptr_ok(prev) && prev != entry) WR32(prev + no, next);
	if (cat_arena_ptr_ok(next) && next != entry) WR32(next + po, prev);
	const uint32_t head = CAT_ARENA_CHUNK_GLOBAL +
	                      cat_arena_head_off(gpu, lender);
	if ((int32_t)RD32(head) == (int32_t)RD32(entry))
		WR32(head, (next == entry || !cat_arena_ptr_ok(next))
		               ? 0xffffffffu : RD32(next));
	WR32(entry + po, entry); WR32(entry + no, entry);
}
static void senran_cat_arena_one(Cpu *c, uint32_t file, uint32_t entry,
                                 int gpu) {
	const uint32_t cap = RD32(entry + cat_arena_cap_off(gpu));
	const uint32_t base = RD32(entry + cat_arena_base_off(gpu));
	if (!cat_arena_should_deploy(cap, base)) return;
	const int32_t lender = (int32_t)RD32(entry + 8u);
	const uint32_t offset = RD32(entry + 0xcu);
	for (unsigned i = 0; i < senran_cat_arena_n; i++) {
		if (senran_cat_arenas[i].file == file &&
		    senran_cat_arenas[i].gpu == gpu &&
		    senran_cat_arenas[i].size >= cap &&
		    cat_arena_ptr_ok(senran_cat_arenas[i].ptr)) {
			WR32(entry + cat_arena_base_off(gpu),
			     senran_cat_arenas[i].ptr);
			WR32(entry + cat_arena_cursor_off(gpu), 0);
			senran_cat_unlink(entry, lender, gpu);
			fprintf(stderr,
			        "    cat-arena reuse file=%#x %s cap=%u base=%#x lender=%d (arena tercatat, tanpa alloc ulang)\\n",
			        file, gpu ? "gpu" : "cpu", cap,
			        senran_cat_arenas[i].ptr, lender);
			return;
		}
	}
	uint32_t ptr = senran_cat_pool_alloc(c, gpu, cap);
	const char *src = "pool";
	if (!cat_arena_ptr_ok(ptr)) {
		ptr = senran_part_guest_alloc_align(c, cat_arena_align(gpu), cap);
		src = "malloc-fallback(pool-full)";
	}
	if (!cat_arena_ptr_ok(ptr)) {
		fprintf(stderr,
		        "    cat-arena GAGAL file=%#x %s cap=%u base=%#x lender=%d offset=%#x (pool+malloc gagal, part-guard menahan, bagian bisa hilang)\\n",
		        file, gpu ? "gpu" : "cpu", cap, base, lender, offset);
		return;
	}
	memset(G(ptr), 0, cap);
	WR32(entry + cat_arena_base_off(gpu), ptr);
	WR32(entry + cat_arena_cursor_off(gpu), 0);
	senran_cat_unlink(entry, lender, gpu);
	if (senran_cat_arena_n < CAT_ARENA_REGISTRY_MAX) {
		senran_cat_arenas[senran_cat_arena_n].file = file;
		senran_cat_arenas[senran_cat_arena_n].ptr = ptr;
		senran_cat_arenas[senran_cat_arena_n].size = cap;
		senran_cat_arenas[senran_cat_arena_n].gpu = gpu;
		senran_cat_arena_n++;
	}
	fprintf(stderr,
	        "    cat-arena-deploy #%u file=%#x %s cap=%u base=%#x->%#x lender=%d offset=%#x src=%s (placement lender gagal, arena ter-deploy, compaction di-unlink; dressing rambut index6/7 harus tmd sehat)\\n",
	        ++senran_cat_arena_count, file, gpu ? "gpu" : "cpu", cap,
	        base, ptr, lender, offset, src);
}
int recomp_hook_senran_cat_arena(Cpu *c) {   /* fn_8105256e, 1=skip */
	if (senran_cat_arena_off() || senran_cat_arena_guard) return 0;
	const uint32_t file = c->r[0];
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	senran_cat_arena_guard = 1;
	fn_8105256e(c);   /* sizing + placement lender asli */
	senran_cat_arena_guard = 0;
	memcpy(c->r, saved, sizeof saved);
	const uint32_t entry = senran_cat_chunk_entry(file);
	if (entry) {
		senran_cat_arena_one(c, file, entry, 0);
		senran_cat_arena_one(c, file, entry, 1);
	}
	return 1;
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
/* v186 dressing: placeholder index6/7 diskip + size0 (jaring
 * terakhir; akar arena CAT belum ter-deploy kini ditangani
 * cat-arena-deploy di atas). Dummy TMD v182-v185 terbukti
 * call-to-0 fn_8105a2f8; jangan bangun objek palsu. Index6/7
 * adalah rambut, bukan aksesoris kosong (koreksi decode
 * fn_810eca58, log v195). */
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
	/* vc233 diag gen2: part-create cast type2 index0 di sesi
	 * Free Battle saja (log saja, nol tulis). Membuktikan di
	 * log HP berikutnya apakah zako gen2 benar dibangun ulang
	 * (create jalan, c4 sehat) sebelum visibility fn_810f5fee,
	 * atau create tidak jalan dan flag/c4 sisa generasi lama.
	 * Batas 16 baris per proses supaya tidak banjir. */
	if (fb_session_active() && index == 0 &&
	    part_guard_ptr_ok(owner) && RD32(owner + 0x1c) == 2) {
		static unsigned fb_type2_create_logs;
		if (++fb_type2_create_logs <= 16)
			fprintf(stderr, "    part-diag: create type2 index0 #%u owner=%#x param=%u count=%u parts=%#x flag=%d c0=%#x c4=%#x c8=%#x vt4=%#x e_c4_8=%#x ra=%#x gen=%d (vc233 diag saja)\n",
			        fb_type2_create_logs, owner,
			        RD32(owner + 0x628), count, parts,
			        sb ? (int)(int8_t)RD8(sb) : -999,
			        c0, c4, c8, vt4, e_c4_8, c->r[14],
			        fb_session_generation());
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
/* vc233 Free Battle gen2: visibility setter fn_810f5fee
 * (owner,index,byte) adalah anggota keluarga part yang belum
 * dijaga v172. Log 2026-12-23 12.19 dua sesi: cast type2
 * param50 zako tersuppress, index0 byte0, flag bit0+bit1=1,
 * blx [[part+0xc4]] vtable+0x64 = 0 (lr 0x810f6097) sebelum
 * boss descriptor musuh terbit. Part sehat jalan persis
 * asli; subobjek mati tidak dipanggil, flag dibersihkan
 * bit0=0/bit1=byte supaya panggilan berikutnya mengambil
 * jalur flag-saja guest sendiri. Log terhitung menyebut
 * owner/type/param/index/count/parts/flag/c4/vt/entry/ra/gen
 * supaya log HP berikutnya membuktikan akar (install/create
 * tidak jalan ulang vs subobjek dibebaskan) dan boss spawn
 * sesudahnya. Bukan watchdog: nol delay/retry/state paksa. */
int recomp_hook_senran_part_visibility(Cpu *c) {  /* fn_810f5fee; 1=skip */
	static unsigned skipped;
	const uint32_t owner = c->r[0], index = c->r[1];
	const int want = (int)(c->r[2] & 1u);
	uint32_t count = 0, parts = 0, part = 0, c4 = 0, vt4 = 0;
	uint32_t e64 = 0, e44 = 0, e48 = 0, e50 = 0;
	int flag = 0, owner18 = 0;
	if (part_guard_ptr_ok(owner)) {
		count = RD32(owner + 0x24); parts = RD32(owner + 0x28);
		owner18 = RD8(owner + 0x18);
		if (part_guard_ptr_ok(parts) && index < count && count <= 512) {
			part = parts + index * 0x188u;
			flag = (int)(int8_t)RD8(part);
			c4 = RD32(part + 0xc4);
			e64 = senran_part_vt_entry(c4, 0x64, &vt4);
			if (part_guard_vt_ok(vt4)) {
				e44 = RD32(vt4 + 0x44);
				e48 = RD32(vt4 + 0x48);
				e50 = RD32(vt4 + 0x50);
			}
		}
	}
	const int reason = part_guard_visibility_reason(
		owner, index, count, parts, flag, owner18, want,
		c4, vt4, e64, e44, e48, e50);
	if (reason == PART_GUARD_OK) return 0;
	int flag_after = flag;
	if (part) {
		flag_after = part_guard_visibility_flag_sanitized(flag, want);
		WR8(part, (uint8_t)flag_after);
	}
	if (++skipped <= 8 || skipped % 50 == 0)
		fprintf(stderr, "    part-guard: skip visibility fn_810f5fee #%u alasan=%s owner=%#x ownervt=%#x type=%u param=%u index=%u count=%u parts=%#x flag=%d->%d want=%d owner18=%d c4=%#x vt=%#x e64=%#x e44=%#x e48=%#x e50=%#x ra=%#x gen=%d session=%d (vc233 gen2 zako subobjek mati, cegah call-to-0 lr810f6097)\n",
		        skipped, part_guard_reason_name(reason), owner,
		        part_guard_ptr_ok(owner) ? RD32(owner) : 0,
		        part_guard_ptr_ok(owner) ? RD32(owner + 0x1c) : 0,
		        part_guard_ptr_ok(owner) ? RD32(owner + 0x628) : 0,
		        index, count, parts, flag, flag_after, want, owner18,
		        c4, vt4, e64, e44, e48, e50, c->r[14],
		        fb_session_active() ? fb_session_generation() : 0,
		        fb_session_active());
	return 1;
}
int senran_cast_registry_get(uint32_t *out, int max) {
	const int gen = fb_session_active() ? fb_session_generation() : 0;
	int n = 0;
	for (int i = 0; i < senran_cast_registry_n && n < max; i++)
		if (senran_cast_registry_gen[i] == gen)
			out[n++] = senran_cast_registry[i];
	return n;
}
