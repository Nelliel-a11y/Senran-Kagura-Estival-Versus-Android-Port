/* Yoruichi Frantic jalur APK/engine (2026-12-22, source+simulasi,
 * belum build, belum terbukti HP).
 *
 * Decode eboot PCSE00787:
 * - fn_810caea2 = update efek Frantic asli. Bila cast state
 *   (cast+0x654) 3/4, ia men-spawn 12 emitter tabel 0x81374068
 *   (stride 0x92: 3 varian nama cue com_inochi00-05 @+0/+0x20/
 *   +0x40, 3 varian nama bone elbow/hand/knee/ankle L/R
 *   @+0x60/+0x70/+0x80, flag @+0x90/+0x91) lewat spawn guest
 *   fn_8103636e(manager [0x8140b720], descriptor), handle
 *   disimpan obj+0x17c[12], flag aktif obj+0x1ac=1.
 * - Bila state bukan 3/4 dan flag 1ac set, fungsi yang sama
 *   meng-kill semua handle (fn_81036f62) dan membersihkan flag.
 * - Varian cue dipilih vtable+0x464: return 2 -> varian1,
 *   12 -> varian2, lain varian0.
 *
 * Ryofu pl31 tidak punya data Tenshin/Frantic, jadi state tidak
 * pernah 3/4 dan trigger cue di file mod tidak muncul di HP
 * (laporan Nelliel v0.14). Jalur engine di sini TIDAK memaksa
 * state permanen dan TIDAK menulis moveset/part/stat: hook
 * entry fn_810caea2 khusus pemain pl31 saat gate mod Yoruichi
 * menyala menyetel state=3 hanya selama satu panggilan fungsi
 * Frantic asli itu sendiri, lalu memulihkan state persis
 * sebelum kode guest lain berjalan. Spawn/handle/kill tetap
 * milik engine; panggilan berikutnya handle sudah ada sehingga
 * engine tidak spawn ulang, dan bila gate mati panggilan asli
 * berikutnya membersihkan handle lewat cabang cleanup-nya.
 *
 * Warna: cue yang di-spawn adalah com_inochi00-05 dari
 * effect/com.cat yang menang serve. Mod Yoruichi v0.14 membawa
 * com.cat dengan inochi oren-kuning; tanpa com.cat mod, warna
 * kembali merah-oranye-kuning asli game.
 */
#ifndef YORUICHI_FRANTIC_H
#define YORUICHI_FRANTIC_H
#include <stdint.h>

#define YORUICHI_FRANTIC_FN_ADDR 0x810caea2u
#define YORUICHI_FRANTIC_TABLE_ADDR 0x81374068u
#define YORUICHI_FRANTIC_TABLE_STRIDE 0x92u
#define YORUICHI_FRANTIC_EMITTERS 12
#define YORUICHI_FRANTIC_SPAWN_FN 0x8103636eu
#define YORUICHI_FRANTIC_KILL_FN 0x81036f62u
#define YORUICHI_FRANTIC_MANAGER_GLOBAL 0x8140b720u
#define YORUICHI_FRANTIC_OBJ_HANDLES_OFF 0x17cu
#define YORUICHI_FRANTIC_OBJ_ACTIVE_OFF 0x1acu
#define YORUICHI_CAST_PL_OFF 0x628u
#define YORUICHI_CAST_STATE_OFF 0x654u
#define YORUICHI_CAST_TYPE_OFF 0x1cu
#define YORUICHI_CAST_AIDATA_OFF 0xb84u
#define YORUICHI_PL_RYOFU 31
#define YORUICHI_FRANTIC_SPOOF_STATE 3

/* Keputusan murni (disimulasikan yoruichi_frantic_test):
 * 1 = jalankan fn Frantic asli dengan state sesaat 3.
 * Syarat semua: gate mod Yoruichi menyala, kill-switch mati,
 * bukan re-entry hook sendiri, cast pemain (type1, tanpa
 * aidata musuh), pl31, state asli bukan 3/4 (sudah Frantic
 * asli = jalur original tanpa sentuhan). */
static inline int yoruichi_frantic_engine_decide(
		int gate_on, int kill_switch, int in_hook,
		int cast_type, int cast_aidata, int pl, int state) {
	if (!gate_on || kill_switch || in_hook) return 0;
	if (cast_type != 1 || cast_aidata != 0) return 0;
	if (pl != YORUICHI_PL_RYOFU) return 0;
	if (state == 3 || state == 4) return 0;
	return 1;
}

/* Varian cue persis decode fn_810caea2 (vtable+0x464 return). */
static inline int yoruichi_frantic_variant(int vtable_464_ret) {
	if (vtable_464_ret == 2) return 1;
	if (vtable_464_ret == 12) return 2;
	return 0;
}

#endif
