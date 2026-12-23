/*
 * Built-in cheats for Senran Kagura: Estival Versus US PCSE00787 base 1.00
 * ONLY (v113; guard/diagnostic rework v127). Every address/field below was
 * proven from this exact eboot (SHA-256
 * 012d3906eab67a9307485b21ce80281d4fdad6c4ffa9a8d2b752632f5c469387, the
 * pack's [versions."1.00"] guard; the importer is single-title and the
 * recompiled code only exists for that eboot). The caller additionally
 * verifies the guest image layout (code 0x81000000, data 0x81408000) before
 * passing layout_ok, and every write here is behind a sanity guard, so a
 * different game/version/state writes nothing.
 *
 * Evidence (guest addresses, recompiled listing; re-verified by disassembly
 * of the same eboot for v127):
 *  - Zeni: the save buffer is 0x81933e90 (0x80000 bytes, fn_810827ca /
 *    fn_810828f4 load "savedata.dat" into it). Shop buy (0x81172d92) reads
 *    [save+8], subtracts [item+4] (price) and stores back to [save+8];
 *    the can-afford check (0x811733fc) compares [save+8] with the price;
 *    shop code (0x81177dca) adds and clamps [save+8] to 0x98967f =
 *    9,999,999; the shop UI (fn_8117aa46) displays [save+8] against the
 *    same cap. Header [save+0] is 0x00010006 in every local save slot.
 *  - Player cast: global object [0x8141058c] (callers e.g. 0x81060972,
 *    0x810aaab6 load it, null-check, call fn_811116e0); fn_811116fa
 *    returns its active-player index [obj+0x26f4]; fn_811116e0 returns
 *    the active cast pointer [obj+0x26d0+idx*4] (only rejecting idx<0).
 *    That pointer is a subobject: the game's own getters (fn_81111690,
 *    fn_81111702) adjust it by the vtable offset-to-top ([[ptr]-0xc])
 *    before reading [base+0x1c] (type, 1 = playable cast, fn_810f2836)
 *    and [base+0x1f80] (cast id). fn_81111702 scans all 4 cast slots for
 *    type 1 + cast id. The cast constructor/init fn_810abf3c uses that
 *    same base for +0x1f80 and for the gauge/HP fields below, so HP/SP
 *    fields are relative to the adjusted base.
 *  - SP / ninja gauge: fn_810b18a8 (add gauge fraction) and fn_810b1982
 *    (add scroll) use +0xa24 float fraction 0..1, +0xa28 current scroll
 *    count, +0xa2c max scroll count (clamped; full = fraction held at
 *    the top, effect "act_heat_gauge_max"). Init fn_810b0c04 sets max
 *    scroll from the parameter table and, for a full gauge, fraction
 *    bits 0x3f7fbe77 (just under 1.0) with scroll = max.
 *  - HP: init fn_810b0c04 stores the same parameter-table value as float
 *    to +0xa30 and +0xa34 (max/current); damage (0x810ad176) subtracts
 *    from [cast+0xa34]; the regen path (0x810b6c5c) restores +0xa34
 *    from +0xa30.
 *
 * v127 (Nelliel: "cheat sp dan hp gak work"; logs t820-1501 v123,
 * t820-v120-1250 v120, t820-0812 v119 all show "built-in hp=1 sp=1
 * zeni=1" then only "applied hp=0 sp=0 zeni=1 cast=0", never an HP/SP
 * apply in long battle sessions): settings sync, the pointer chain and
 * the field offsets above are all proven, so one of v113's INVENTED
 * sanity guards -- none of which the game itself checks -- was silently
 * rejecting the real cast every frame (vtable restricted to the code
 * segment, offset-to-top >= -0x4000 although the cast object spans past
 * base+0x2028, type must be 1 on the active slot, HP must not exceed
 * max, scroll max <= 10), and the log could not say which. The guards
 * are now corroborating instead of absolute (see senran_cheats_apply),
 * the 4-slot scan of fn_81111702 is the fallback when the active slot
 * does not resolve, and a SenranDiag snapshot names the exact failing
 * guard so the next phone log proves activation or the remaining cause.
 *
 * Deliberately NOT included: unlock-all. The item/progress bitfield at
 * save+0x5e6ac (fn_8108047c) is shared with mission/completion flags and
 * the shop clears bits on exit (fn_81172990), so setting it wholesale
 * could corrupt story progress. No safe unlock is proven.
 *
 * Applied once per presented frame from cheats.c, like a VitaCheat code.
 * HP is a per-frame refill to max, not invulnerability: a single hit
 * that kills between frames can still kill, and a dead cast (HP <= 0)
 * is never revived. Zeni is written in RAM only; the game itself saves.
 */
#ifndef SENRAN_CHEATS_H
#define SENRAN_CHEATS_H
#include <stdint.h>
#include <string.h>
#include "cheats.h"

#define SENRAN_CHEAT_HP   1
#define SENRAN_CHEAT_SP   2
#define SENRAN_CHEAT_ZENI 4

/* Free Battle HP/SP penuh (v129 dipaksa nyala, v131 bisa on/off dari panel
 * Game > FREE BATTLE): preferensi pemain freebattle_hpsp_full (default 1,
 * perilaku v129/v130) hanya berlaku selama Free Battle aktif
 * (freebattle_active, ditulis panel saat Apply/disable). Toggle mati =
 * HP/SP normal; toggle nyala saat Free Battle mati tidak bocor ke misi
 * biasa. freebattle_fullmax tetap ditulis panel sebagai hasil efektif
 * (aktif && preferensi) untuk downgrade/log, dan jadi fallback "aktif"
 * untuk setting lama v129/v130 yang belum punya freebattle_active --
 * Free Battle yang sedang nyala dari v130 tetap full sesudah update. */
static inline int senran_fb_active(int active_present, int active, int legacy_fullmax) {
	return active_present ? !!active : !!legacy_fullmax;
}
static inline int senran_fb_hpsp_full(int fb_active, int pref_on) {
	return !!fb_active && !!pref_on;
}

/* v132 Free Battle level/stat maks + Practice AI (antrean Nelliel
 * 2026-12-18). Bukti dari eboot + data PCSE00787 1.00 sendiri:
 *  - Init cast fn_810b0c04(cast, level, full_gauge): level disimpan di
 *    cast+0xa50; baris stat diambil dari tabel parameter per karakter
 *    (plNN_param1, record 0x68c, baris 16 byte mulai +0x5c; aiNN_param1
 *    record 0x500, baris 12 byte) dan game sendiri mengisi HP maks/kini
 *    (cast+0x5f4/+0x5f8 dari baris+0), scroll maks (+0xa2c baris+8),
 *    gauge/clothing (+0xa30/+0xa34 baris+6) dan pointer baris
 *    (+0x202c, dibaca damage/stat). Baris indeks 50 ke atas nol di
 *    pl01/ai15_param1 dan jalur level-up (0x810c9274) menolak naik
 *    bila cast+0xa50 >= 0x31, jadi indeks maks = 49 (level 50 tampil).
 *    Memaksa argumen level = 49 di hook init = stat maks asli dari
 *    tabel game, bukan angka karangan dan bukan sekadar HP/SP penuh.
 *  - Init HP musuh fn_810b0dce(cast, level) dipanggil sesudahnya untuk
 *    musuh dan menimpa HP/level/pointer baris dari tabel aiNN, jadi
 *    musuh harus dipaksa di kedua hook atau HP-nya balik normal.
 *  - Descriptor spawn (0x70 byte, fn_811011a4 sebelum fn_81101362):
 *    +0x00 param id (<0x23 pemain plNN, >=0x23 musuh aiNN/zako),
 *    +0x28 level (diteruskan ke kedua init di atas), +0x2c enum kecil
 *    yang diteruskan ke setter musuh vtable+0x58 dan di-clamp game
 *    sendiri ke 0..4 untuk param 0x36 (0x8110130e). Practice menulis
 *    kedua field itu untuk musuh saja: enum = tingkat AI pilihan dan
 *    level musuh diskala seperti kolom difficulty misi (unit arcade
 *    i16@10/@12/@14 = 0/15/30 di misi 1, naik per misi). Semantik
 *    persis enum di dalam AI belum terbukti di HP -- yang terbukti:
 *    field itu milik musuh, rentangnya 0..4, dan level mengubah
 *    stat musuh dari tabelnya. Log "practice ai: applied" + counter
 *    di hooks.c adalah bukti aktivasinya di Upload log.
 * Mode level maks: 0 normal, 1 pemain saja (default), 2 pemain+musuh.
 * v169: mode 2 menang atas Practice untuk LEVEL/stat musuh (panel
 * pemain+musuh maks berarti indeks 49 walau AI Diam); Practice hanya
 * mengatur perilaku AI. Mode 0/1 tetap memakai level Practice. */
#define SENRAN_LEVEL_MAX_INDEX 49
#define SENRAN_FB_LEVEL_NORMAL 0
#define SENRAN_FB_LEVEL_PLAYER 1
#define SENRAN_FB_LEVEL_BOTH   2
#define SENRAN_PRACTICE_DIAM   0
#define SENRAN_PRACTICE_PASIF  1
#define SENRAN_PRACTICE_NORMAL 2
#define SENRAN_PRACTICE_AGRESIF 3
#define SENRAN_PRACTICE_MAKS   4
static inline int senran_fb_level_mode(int v) {
	return v < 0 ? SENRAN_FB_LEVEL_PLAYER
	     : v > SENRAN_FB_LEVEL_BOTH ? SENRAN_FB_LEVEL_BOTH : v;
}
static inline int senran_practice_ai(int v) {
	return v < SENRAN_PRACTICE_DIAM ? SENRAN_PRACTICE_DIAM
	     : v > SENRAN_PRACTICE_MAKS ? SENRAN_PRACTICE_MAKS : v;
}
/* v173 (Nelliel): Practice/AI TIDAK mengubah level sama sekali.
 * Diam/Pasif/Normal/Agresif/Maks hanya perilaku brain; level hanya
 * dari Level/stat maks (Keduanya = pemain+musuh indeks 49/display
 * 50) atau level asli misi/save. Fungsi dipertahankan agar pemanggil
 * lama eksplisit tidak menskala. */
static inline int senran_practice_enemy_level(int ai, int orig_level) {
	(void)ai;
	if (orig_level < 0) orig_level = 0;
	if (orig_level > SENRAN_LEVEL_MAX_INDEX) orig_level = SENRAN_LEVEL_MAX_INDEX;
	return orig_level;
}
/* v156/v157 Practice brain gate. Root cause Diam tidak jalan: descriptor
 * +0x2c enum hanya dibaca fn_811011a4 untuk zako; boss karakter
 * param<0x23 jalur mgr+0x14 vtable+0x60 tidak pernah membacanya.
 * Titik kontrol: enemy brain update fn_810e6726 (vtable enemy brain
 * 0x813ec2e8 slot+0x30; player brain 0x813ec290 update fn_810e50ac,
 * tidak pernah masuk fungsi ini). brain+0x10=cast, brain+0x130=param,
 * brain+0x158=aidata, cast+0xb84=aidata (human player 0).
 * Diam = skip brain update + sekali cast+0x60a=1 (flag gerak spawn).
 * Pasif/Agresif/Maks = skala parameter brain SEKALI per brain+generation
 * (SetAIData fn_810e2604 me-reset tiap spawn): brain+0x16c basis timer
 * tunggu keputusan, brain+0xf8 jarak engage. Bukan skala dt (timer
 * melambat tidak merata) dan bukan hanya level. Permille di bawah. */
static inline int senran_practice_brain_wait_permille(int ai) {
	switch (senran_practice_ai(ai)) {
	case SENRAN_PRACTICE_PASIF:   return 3000;
	case SENRAN_PRACTICE_AGRESIF: return 500;
	case SENRAN_PRACTICE_MAKS:    return 250;
	default:                      return 1000;
	}
}
/* v188: row49 terbukti wait30 engage17 dan terasa agresif walau
 * Normal. Practice memakai target absolut monoton dari basis itu:
 * Pasif wait120 engage8, Normal60/12, Agresif30/17, Maks15/25.5.
 * Level stat tetap 49; ini hanya perilaku brain. */
static inline float senran_practice_brain_wait_target(int ai) {
	switch (senran_practice_ai(ai)) {
	case SENRAN_PRACTICE_PASIF: return 120.0f;
	case SENRAN_PRACTICE_AGRESIF: return 30.0f;
	case SENRAN_PRACTICE_MAKS: return 15.0f;
	default: return 60.0f;
	}
}
static inline float senran_practice_brain_engage_target(int ai) {
	switch (senran_practice_ai(ai)) {
	case SENRAN_PRACTICE_PASIF: return 8.0f;
	case SENRAN_PRACTICE_AGRESIF: return 17.0f;
	case SENRAN_PRACTICE_MAKS: return 25.5f;
	default: return 12.0f;
	}
}
/* v188 identitas cast cheat: param cast+0x628, aidata cast+0xb84.
 * Pemain manusia aidata=0; musuh aidata!=0. id cast+0x1f80 selalu 0
 * untuk pemain+musuh di log, jadi tidak boleh jadi identitas. */
static inline int senran_cast_is_player(int type,int param,int aidata_nonnull,int fb_active,int player){
 return type==1 && !aidata_nonnull && (!fb_active || param==player);
}
static inline int senran_practice_brain_engage_permille(int ai) {
	switch (senran_practice_ai(ai)) {
	case SENRAN_PRACTICE_PASIF:   return 500;
	case SENRAN_PRACTICE_AGRESIF: return 1500;
	case SENRAN_PRACTICE_MAKS:    return 2000;
	default:                      return 1000;
	}
}
/* v174 diagnosis brain tidak terpicu (log v173 gen1 Sayuri Pasif:
 * boss descriptor param27 + enemy cast teridentifikasi, tetapi
 * TIDAK ada log brain Pasif wait; log lama yang diperiksa juga
 * nol log brain). Syarat gate TIDAK diubah tanpa bukti akar:
 * fungsi ini hanya memberi alasan persis kenapa gate menolak,
 * hooks.c me-log near-miss sekali per generation+alasan untuk
 * brain yang cast-nya = cast musuh teridentifikasi atau
 * param-nya = musuh panel. Normal tidak disentuh sama sekali. */
enum {
	SENRAN_BRAIN_GATE_OK = 0,
	SENRAN_BRAIN_GATE_NO_SESSION = 1,
	SENRAN_BRAIN_GATE_NO_BRAIN = 2,
	SENRAN_BRAIN_GATE_NO_CAST = 3,
	SENRAN_BRAIN_GATE_CAST_TYPE = 4,
	SENRAN_BRAIN_GATE_PARAM = 5,
	SENRAN_BRAIN_GATE_CAST_PARAM = 6,
	SENRAN_BRAIN_GATE_NO_AIDATA = 7
};
static inline const char *senran_practice_brain_gate_name(int reason) {
	switch (reason) {
	case SENRAN_BRAIN_GATE_OK:         return "ok";
	case SENRAN_BRAIN_GATE_NO_SESSION: return "bukan-sesi-practice";
	case SENRAN_BRAIN_GATE_NO_BRAIN:   return "brain-null";
	case SENRAN_BRAIN_GATE_NO_CAST:    return "cast-null";
	case SENRAN_BRAIN_GATE_CAST_TYPE:  return "cast-type-bukan-1";
	case SENRAN_BRAIN_GATE_PARAM:      return "brain-param-bukan-musuh";
	case SENRAN_BRAIN_GATE_CAST_PARAM: return "cast-param-beda-brain";
	case SENRAN_BRAIN_GATE_NO_AIDATA:  return "aidata-null";
	default:                           return "tidak-dikenal";
	}
}
/* Urutan cek persis gate lama hooks.c: sesi+Practice, brain,
 * cast+type1, brain+0x130 param == musuh panel (0..0x22),
 * cast+0x628 == param, cast+0xb84 + brain+0x158 aidata. */
static inline int senran_practice_brain_gate(int session_practice,
                                             int have_brain, int have_cast,
                                             int cast_type, int param,
                                             int enemy, int cast_param,
                                             int cast_aidata,
                                             int brain_aidata) {
	if (!session_practice) return SENRAN_BRAIN_GATE_NO_SESSION;
	if (!have_brain) return SENRAN_BRAIN_GATE_NO_BRAIN;
	if (!have_cast) return SENRAN_BRAIN_GATE_NO_CAST;
	if (cast_type != 1) return SENRAN_BRAIN_GATE_CAST_TYPE;
	if (param < 0 || param > 0x22 || param != enemy)
		return SENRAN_BRAIN_GATE_PARAM;
	if (cast_param != param) return SENRAN_BRAIN_GATE_CAST_PARAM;
	if (!cast_aidata || !brain_aidata) return SENRAN_BRAIN_GATE_NO_AIDATA;
	return SENRAN_BRAIN_GATE_OK;
}
/* v177 identitas brain musuh dari SetAIData fn_810e2604
 * (log v176: brain armed, nol wait/engage/near-miss di gen1
 * Normal maupun Pasif; scaling tidak pernah engage). Decode:
 * SetAIData(brain, aidata, row) menulis brain+0x158=aidata,
 * brain+0x15c=row (indeks baris difficulty aidata stride 132,
 * wait dari row+0x8c/+0x90 -> brain+0x16c, engage brain+0xf8),
 * brain+0x130=cast vtable+0x464() (bukan terbukti param plNN),
 * brain+0x10=cast. Gate lama menuntut brain+0x130==musuh DAN
 * cast==cast kedua type1 dari cast-init; salah satu identitas
 * itu meleset sehingga near-miss pun diam (relevansi menuntut
 * param/cast yang sama). Fix: hook SetAIData mencatat brain
 * yang cast-nya type1, cast+0x628==musuh panel, dan bukan
 * cast pemain; update fn_810e6726 memakai identitas pointer
 * brain+cast+generation itu. Row difficulty asli di-log
 * (snapshot ai -> session ai -> row -> wait/engage), row
 * TIDAK diubah: arah/batas baris aidata belum terbukti dari
 * data, mengarang nilai difficulty dilarang; perilaku
 * Diam/Pasif/Normal/Agresif/Maks diterapkan pada field
 * wait/engage terbukti sesudah SetAIData, sekali per
 * brain+generation, Normal tidak disentuh. State direset
 * tiap generation berubah (Mulai/exit), tidak ada sisa
 * scaling Maks/Agresif antar-run karena SetAIData game
 * sendiri me-reset wait/engage tiap spawn dan identitas
 * generation lama ditolak. */
static inline int senran_practice_brain_identity(int session_practice,
                                                 int cast_type,
                                                 int cast_param, int enemy,
                                                 int cast_is_player) {
	return session_practice && cast_type == 1 &&
	       cast_param >= 0 && cast_param < 0x23 &&
	       cast_param == enemy && !cast_is_player;
}
static inline int senran_practice_brain_identity_match(
		uint32_t brain, uint32_t cast, int generation,
		uint32_t want_brain, uint32_t want_cast, int want_generation) {
	return brain && want_brain && brain == want_brain &&
	       cast == want_cast && generation == want_generation;
}

/* vc213 Naraku pl33 mati instan sebagai musuh level-max Keduanya
 * (log 2026-12-22 gen1 pemain pl34 musuh pl33, descriptor level
 * 0->49): tabel HP musuh ai33_param1/ai34_param1 (base Chunk00,
 * patch size0 = warisan base, identik keduanya) baris 45-49 =
 * (0,0,0,0,8,0) HP NOL, beda ai00-ai28 yang baris 45-49-nya cap
 * (5000,100,100,100,8,0) dan ai29-ai32 placeholder linear HP2550
 * di baris49. Baris terkuat asli ai33/ai34 = 44 (2500,120,85,55,
 * 9,0). Init HP musuh fn_810b0dce menimpa HP dari baris aiNN
 * indeks level descriptor, jadi memaksa 49 = HP0 = tergeletak
 * mati saat spawn, walau pl33_param1 baris49 HP1500 (alias
 * id6360 benar; pemain pl34 baris49 HP1520 hidup). Cap musuh
 * pl33/pl34 di 44 di semua jalur (descriptor + init umum +
 * init HP musuh); pemain pl33/pl34 tetap 49 dari tabel plNN.
 * Nilai 5000 cap ai00-28 TIDAK dikarang untuk ai33/34. */
static inline int senran_fb_enemy_level_cap(int enemy_param) {
	return enemy_param == 33 || enemy_param == 34
	     ? 44 : SENRAN_LEVEL_MAX_INDEX;
}
/* Level yang dipaksa di hook init cast, atau -1 = biarkan asli.
 * is_enemy: param id >= 0x23 (aiNN/zako) atau init HP musuh;
 * pemain dikenali dari id pilihan + param id pemain, musuh boss dari
 * id pilihan + param id musuh, jadi pilihan karakter sama tetap
 * terbedakan. Zako (id di luar pilihan) tidak di-maks-kan. */
static inline int senran_fb_init_level(int fb_active, int level_mode,
                                       int practice, int ai,
                                       int is_enemy, int cast_id, int param_id,
                                       int player, int enemy, int orig_level) {
	if (!fb_active) return -1;
	level_mode = senran_fb_level_mode(level_mode);
	if (!is_enemy) {
		if (cast_id == player && param_id >= 0 && param_id < 0x23 &&
		    level_mode >= SENRAN_FB_LEVEL_PLAYER)
			return SENRAN_LEVEL_MAX_INDEX;
		return -1;
	}
	/* is_enemy sudah diputuskan pemanggil (param id >= 0x23 di init
	 * umum, atau init HP musuh fn_810b0dce yang selalu musuh) */
	if (cast_id != enemy) return -1;
	if (level_mode == SENRAN_FB_LEVEL_BOTH)
		return senran_fb_enemy_level_cap(enemy);
	(void)practice; (void)ai; (void)orig_level; /* v173: AI tidak mengubah level */
	return -1;
}

#define SENRAN_SAVE_BUF    0x81933e90u
#define SENRAN_SAVE_HEADER 0x00010006u
#define SENRAN_ZENI_MAX    9999999u
#define SENRAN_PLAYER_OBJ  0x8141058cu   /* global: [obj+0x26f4] active idx, [obj+0x26d0+idx*4] cast */
#define SENRAN_CODE_LO     0x81000000u
#define SENRAN_IMAGE_HI    0x81c6c5e8u   /* data segment end 0x81408000+0x8645e8 (ELF PT_LOADs); a vtable may live in either segment */
#define SENRAN_SP_FULL_BITS 0x3f7fbe77u  /* fn_810b0c04 full-gauge fraction */

/* Why HP/SP did not apply (cheats.c logs this, throttled). */
enum {
	SENRAN_WHY_OK = 0, SENRAN_WHY_NO_OBJ, SENRAN_WHY_OBJ_RANGE,
	SENRAN_WHY_BAD_IDX, SENRAN_WHY_NO_STORED, SENRAN_WHY_VT_RANGE,
	SENRAN_WHY_OFF_RANGE, SENRAN_WHY_BASE_RANGE, SENRAN_WHY_TYPE,
	SENRAN_WHY_HP_GUARD, SENRAN_WHY_SP_GUARD
};
typedef struct {
	uint32_t obj, stored, vt, base, type;
	uint32_t hp_bits, hp_max_bits, frac_bits;
	int32_t idx, off, scroll, scroll_max;
	int why, slot;                    /* slot: cast slot used, -1 none */
} SenranDiag;

static inline int senran_ok(CheatMem *m, uint32_t a, uint32_t n) { return m->ok(m->ctx, a, n); }
static inline uint32_t senran_rd(CheatMem *m, uint32_t a) { return m->rd(m->ctx, a, 4); }
static inline float senran_f32(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static inline int senran_finite(float f) { return f == f && f < 1e30f && f > -1e30f; }

/* Field sanity, shared by the write guards and the type corroboration.
 * HP above max (buffs/regen overshoot) is sane but never written down;
 * a dead cast (HP <= 0) is not sane for writing and never revived. */
static inline int senran_hp_sane(CheatMem *m, uint32_t base, SenranDiag *d) {
	const uint32_t max_bits = senran_rd(m, base + 0xa30);
	const uint32_t hp_bits = senran_rd(m, base + 0xa34);
	if (d) { d->hp_max_bits = max_bits; d->hp_bits = hp_bits; }
	const float hp_max = senran_f32(max_bits), hp = senran_f32(hp_bits);
	return senran_finite(hp_max) && senran_finite(hp) &&
	       hp_max > 0.0f && hp_max <= 1000000.0f && hp > 0.0f && hp <= hp_max * 4.0f;
}
static inline int senran_sp_sane(CheatMem *m, uint32_t base, SenranDiag *d) {
	const uint32_t frac_bits = senran_rd(m, base + 0xa24);
	const int32_t scroll = (int32_t)senran_rd(m, base + 0xa28);
	const int32_t scroll_max = (int32_t)senran_rd(m, base + 0xa2c);
	if (d) { d->frac_bits = frac_bits; d->scroll = scroll; d->scroll_max = scroll_max; }
	const float frac = senran_f32(frac_bits);
	return senran_finite(frac) && frac >= 0.0f && frac <= 1.0f &&
	       scroll_max >= 1 && scroll_max <= 20 && scroll >= 0 && scroll <= scroll_max + 5;
}

/* One cast slot -> adjusted base, or 0 with d->why set. Structural only:
 * type/field judgement is the caller's (it differs for the active slot
 * vs a scanned slot). */
static inline uint32_t senran_cast_at(CheatMem *m, uint32_t obj, int slot, SenranDiag *d) {
	const uint32_t stored = senran_rd(m, obj + 0x26d0 + (uint32_t)slot * 4);
	if (d) { d->stored = stored; d->slot = slot; }
	if (!senran_ok(m, stored, 4)) { if (d) d->why = SENRAN_WHY_NO_STORED; return 0; }
	const uint32_t vt = senran_rd(m, stored);
	if (d) d->vt = vt;
	if (vt < SENRAN_CODE_LO + 0xc || vt >= SENRAN_IMAGE_HI || !senran_ok(m, vt - 0xc, 4)) {
		if (d) d->why = SENRAN_WHY_VT_RANGE;
		return 0;
	}
	const int32_t off = (int32_t)senran_rd(m, vt - 0xc);      /* offset-to-top, as fn_81111690/702 */
	if (d) d->off = off;
	if (off > 0 || off < -0x10000) { if (d) d->why = SENRAN_WHY_OFF_RANGE; return 0; }
	const uint32_t base = stored + (uint32_t)off;
	if (d) d->base = base;
	if (!senran_ok(m, base + 0x1c, 4) || !senran_ok(m, base + 0xa24, 0x14)) {
		if (d) d->why = SENRAN_WHY_BASE_RANGE;
		return 0;
	}
	if (d) d->type = senran_rd(m, base + 0x1c);
	return base;
}

/* The player's cast base (adjusted), or 0. The active slot (fn_811116e0)
 * first; if it does not resolve structurally, the fn_81111702 scan of
 * all 4 slots for a type-1 cast whose HP and SP fields are both sane.
 * A resolved active slot is returned even when its type is not 1: the
 * apply step then demands both field sets sane as corroboration. */
static inline uint32_t senran_player_cast(CheatMem *m, SenranDiag *d) {
	if (d) memset(d, 0, sizeof *d), d->slot = -1, d->idx = -1;
	if (!senran_ok(m, SENRAN_PLAYER_OBJ, 4)) { if (d) d->why = SENRAN_WHY_NO_OBJ; return 0; }
	const uint32_t obj = senran_rd(m, SENRAN_PLAYER_OBJ);
	if (d) d->obj = obj;
	if (!obj || !senran_ok(m, obj + 0x26d0, 0x28)) {   /* cast array + active index */
		if (d) d->why = obj ? SENRAN_WHY_OBJ_RANGE : SENRAN_WHY_NO_OBJ;
		return 0;
	}
	const int32_t idx = (int32_t)senran_rd(m, obj + 0x26f4);
	if (d) d->idx = idx;
	if (idx >= 0 && idx < 4) {
		const uint32_t base = senran_cast_at(m, obj, (int)idx, d);
		if (base) return base;
	} else if (d) d->why = SENRAN_WHY_BAD_IDX;
	SenranDiag keep;
	if (d) keep = *d;                 /* the active slot's failure is the diagnostic if the scan finds nothing */
	for (int slot = 0; slot < 4; slot++) {
		if (slot == idx) continue;
		SenranDiag sd; memset(&sd, 0, sizeof sd); sd.obj = obj; sd.idx = idx; sd.slot = -1;
		const uint32_t base = senran_cast_at(m, obj, slot, &sd);
		if (base && sd.type == 1 && senran_hp_sane(m, base, &sd) && senran_sp_sane(m, base, &sd)) {
			if (d) *d = sd;
			return base;
		}
	}
	if (d) *d = keep;
	return 0;
}

/* Apply the enabled built-in cheats once. Returns the mask actually applied
 * this frame (a cheat whose guard fails -- menu, shop, no cast yet -- is
 * simply not in the mask and is retried next frame). cast_out, if given,
 * receives the player cast base used (0 when none); diag, if given, the
 * snapshot cheats.c logs when HP/SP stay unapplied. */
static inline int senran_cheats_apply_diag(CheatMem *m, int enabled, int layout_ok,
                                           uint32_t *cast_out, SenranDiag *diag) {
	SenranDiag local; SenranDiag *d = diag ? diag : &local;
	memset(d, 0, sizeof *d); d->slot = -1; d->idx = -1;
	if (cast_out) *cast_out = 0;
	if (!enabled || !layout_ok) return 0;
	int applied = 0;
	if (enabled & SENRAN_CHEAT_ZENI) {
		if (senran_ok(m, SENRAN_SAVE_BUF, 0xc) &&
		    senran_rd(m, SENRAN_SAVE_BUF) == SENRAN_SAVE_HEADER) {
			const uint32_t z = senran_rd(m, SENRAN_SAVE_BUF + 8);
			if (z <= SENRAN_ZENI_MAX) {
				if (z < SENRAN_ZENI_MAX) m->wr(m->ctx, SENRAN_SAVE_BUF + 8, 4, SENRAN_ZENI_MAX);
				applied |= SENRAN_CHEAT_ZENI;
			}
		}
	}
	if (enabled & (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP)) {
		const uint32_t cast = senran_player_cast(m, d);
		if (cast) {
			if (cast_out) *cast_out = cast;
			const int hp_ok = senran_hp_sane(m, cast, d);
			const int sp_ok = senran_sp_sane(m, cast, d);
			/* type 1 is the game's playable cast; the active slot with
			 * another type is trusted only when BOTH field sets are
			 * sane at once (a wrong object does not pass that). */
			if (d->type != 1 && !(hp_ok && sp_ok)) {
				d->why = SENRAN_WHY_TYPE;
				return applied;
			}
			if (enabled & SENRAN_CHEAT_HP) {
				if (hp_ok) {
					if (senran_f32(d->hp_bits) < senran_f32(d->hp_max_bits))
						m->wr(m->ctx, cast + 0xa34, 4, d->hp_max_bits);
					applied |= SENRAN_CHEAT_HP;
				} else d->why = SENRAN_WHY_HP_GUARD;
			}
			if (enabled & SENRAN_CHEAT_SP) {
				if (sp_ok) {
					if (d->scroll < d->scroll_max)
						m->wr(m->ctx, cast + 0xa28, 4, (uint32_t)d->scroll_max);
					if (d->scroll <= d->scroll_max &&
					    senran_f32(d->frac_bits) < senran_f32(SENRAN_SP_FULL_BITS))
						m->wr(m->ctx, cast + 0xa24, 4, SENRAN_SP_FULL_BITS);
					applied |= SENRAN_CHEAT_SP;
				} else if (d->why == SENRAN_WHY_OK) d->why = SENRAN_WHY_SP_GUARD;
			}
			if ((applied & enabled & (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP)) ==
			    (enabled & (SENRAN_CHEAT_HP | SENRAN_CHEAT_SP)))
				d->why = SENRAN_WHY_OK;
		}
	}
	return applied;
}
static inline int senran_cheats_apply(CheatMem *m, int enabled, int layout_ok, uint32_t *cast_out) {
	return senran_cheats_apply_diag(m, enabled, layout_ok, cast_out, 0);
}

#endif
