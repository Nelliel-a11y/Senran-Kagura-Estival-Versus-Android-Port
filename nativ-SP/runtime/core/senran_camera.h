/* Senran kamera global lifecycle (v174, log HP v173 11:31).
 *
 * Bukti log: gen1 Jasmine/pl20 vs Sayuri/pl27 bg10 Practice Pasif
 * masuk battle (cast level indeks49), exit scene11->12 menu
 * Nirkabel asli tanpa panel; dressing aman; gen2 Murakumo/pl11 vs
 * Sayuri bg10 Pasif crash SEBELUM cast-init, call-to-0 lr
 * 0x81085a9f, file terakhir Ui/act_pl11/pl27/pl00/pl05_tex.cat
 * lalu SceLibcMalloc, dbgalloc used1721/8192 tidak penuh, nol
 * part-guard. Jadi bukan tabel debug-alloc (v173) dan bukan part.
 *
 * Decode recomp fn_81085a5c (update kamera root tiap frame):
 *   obj = [0x8140e378]; if (!obj) goto 0x81085f3c (jalur null
 *   bawaan game, aman); vt = [obj]; entry = [vt+0x1c];
 *   blx entry (lr 0x81085a9f = persis crash log); lalu entry
 *   kedua [vt+0x24]. Setter fn_81085f68(r0=obj,r1,r2) menulis
 *   [0x8140e378] = r0.
 * Objek basi menunjuk blok Dojo yang sudah terhapus
 * (0x27400010..0x2749d7f8, Dojo task gen2 = 0x27400010 di log):
 * global tidak dibersihkan saat Dojo return3 menghapus task-nya,
 * lalu load battle gen2 memakai ulang/zero wilayah itu sebelum
 * kamera battle dipasang setter, sehingga [obj] terbaca 0 dan
 * entry [0+0x1c]... terbaca dari wilayah ter-zero = 0, blx 0.
 *
 * Fix akar sempit: kosongkan global tepat saat Mulai Free Battle
 * diterima, sesudah prep/flow-skip dan sebelum next-scene=11 /
 * Dojo return3 (hooks.c). Update kamera berikutnya mengambil
 * jalur null bawaan game sampai setter memasang kamera battle.
 * Bukan guard membabi buta di fn_81085a5c: objek sehat tidak
 * disentuh, dan setter di-log old->new hanya saat berubah supaya
 * log HP membuktikan urutan clear -> setter battle. */
#ifndef SENRAN_CAMERA_H
#define SENRAN_CAMERA_H
#include <stdint.h>

#define SENRAN_CAMERA_GLOBAL 0x8140e378u
#define SENRAN_CAMERA_UPDATE_FN 0x81085a5cu
#define SENRAN_CAMERA_SETTER_FN 0x81085f68u
#define SENRAN_CAMERA_NULL_PATH 0x81085f3cu

enum {
	SENRAN_CAMERA_PATH_NULL = 0,   /* obj 0: jalur null game, aman */
	SENRAN_CAMERA_PATH_CALL = 1,   /* obj+vt+entry sehat: blx jalan */
	SENRAN_CAMERA_PATH_STALE = 2   /* obj non-null, entry 0: call-to-0 */
};

/* Jalur yang diambil fn_81085a5c untuk isi global saat ini.
 * entry1c/entry24 = [vt+0x1c]/[vt+0x24] (0 bila vt tidak terbaca). */
static inline int senran_camera_update_path(uint32_t obj, uint32_t vt,
                                            uint32_t entry1c,
                                            uint32_t entry24) {
	if (!obj) return SENRAN_CAMERA_PATH_NULL;
	if (!vt || !entry1c || !entry24) return SENRAN_CAMERA_PATH_STALE;
	return SENRAN_CAMERA_PATH_CALL;
}

/* Clear hanya bila ada isi lama; global yang sudah 0 dibiarkan
 * (log membedakan cleared vs already-null). */
static inline int senran_camera_should_clear(uint32_t old_obj) {
	return old_obj != 0;
}

#endif
