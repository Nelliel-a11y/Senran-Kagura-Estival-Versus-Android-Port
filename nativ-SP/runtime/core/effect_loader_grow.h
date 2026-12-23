/* Perbesar limit loader efek (log vc224 Yoruichi v0.15-blend):
 * effect/pl31.cat transplant 206 cue com punya model 139, sedangkan
 * caller fn_810373aa dan registry fn_81035e40 sama-sama hanya muat
 * 128 pointer model.  Header murni ini mengunci keputusan kapasitas
 * dan alamat registry; hooks.c yang mengalokasi/membebaskan array
 * heap guest dan memanggil fungsi guest asli.
 *
 * Batas lain yang sudah diaudit dari generated code:
 * - cue 277: heap count-driven, lookup linear tanpa cap tetap.
 * - texture 216: array stack loader muat 512 pointer.
 * - model: array ukuran stack loader muat sekitar 642.
 * Karena itu kapasitas grow 512 tidak melewati batas texture/model
 * berikutnya.  Di atas 512 loader ditolak tertutup, bukan overflow.
 */
#pragma once
#include <stdint.h>

#define EFFECT_LOADER_INLINE_MAX 128
#define EFFECT_LOADER_GROW_MAX 512
#define EFFECT_LOADER_REGISTRY_N 8
#define EFFECT_LOADER_REGISTRY_STRIDE 0x214u
#define EFFECT_LOADER_REGISTRY_BASE_OFF 0x1584u
#define EFFECT_LOADER_LOADED_OFF 0x1588u
#define EFFECT_LOADER_MODEL_ARRAY_OFF 0x1594u
#define EFFECT_LOADER_OBJECT_STRIDE 0xb8u
#define EFFECT_LOADER_OBJECT_BASE_OFF 0x34d8u
#define EFFECT_LOADER_OBJECT_MODEL_ARRAY_OFF 0x58u

enum effect_loader_action {
	EFFECT_LOADER_ORIGINAL = 0, /* count <= 128: jalur guest persis */
	EFFECT_LOADER_GROW = 1,     /* 129..512: array model heap guest */
	EFFECT_LOADER_REJECT = 2,   /* >512: jangan overflow stack/registry */
};

static inline enum effect_loader_action
effect_loader_action_for_count(int32_t model_count)
{
	if (model_count <= EFFECT_LOADER_INLINE_MAX)
		return EFFECT_LOADER_ORIGINAL;
	if (model_count <= EFFECT_LOADER_GROW_MAX)
		return EFFECT_LOADER_GROW;
	return EFFECT_LOADER_REJECT;
}

/* Caller fn_810373aa state2: pre-scan count semua entry dulu.
 * Semua <=128 = fungsi asli persis (stack array, sisa slot
 * terakhir, urutan helper sama stock; vc228 com104 tidak
 * disentuh selain pre-scan baca + log). Ada entry >128
 * (129..512 grow atau >512 tolak per-entry) = replikasi
 * scratch heap. Return 1 = replikasi. */
static inline int effect_loader_caller_replicate(int32_t max_count)
{
	return max_count > EFFECT_LOADER_INLINE_MAX;
}

/* requested >= 0 adalah slot eksplisit guest.  requested < 0 memilih
 * slot bebas pertama, persis pencarian fn_81035e40.  Slot eksplisit
 * yang sudah loaded tetap dipilih karena guest asli memang memuat
 * ulang slot itu; hooks.c memakai ulang heap array slot tersebut.
 * Return -1 bila slot eksplisit di luar 0..7 atau tidak ada slot bebas. */
static inline int effect_loader_pick_registry(int32_t requested,
					      const uint32_t loaded[8])
{
	if (requested >= 0)
		return requested < EFFECT_LOADER_REGISTRY_N ? requested : -1;
	for (int i = 0; i < EFFECT_LOADER_REGISTRY_N; i++)
		if (!loaded[i])
			return i;
	return -1;
}

static inline uint32_t effect_loader_manager_base(uint32_t manager, int idx)
{
	return manager + (uint32_t)idx * EFFECT_LOADER_REGISTRY_STRIDE;
}

static inline uint32_t effect_loader_registry_addr(uint32_t manager, int idx)
{
	return effect_loader_manager_base(manager, idx) +
	       EFFECT_LOADER_REGISTRY_BASE_OFF;
}

static inline uint32_t effect_loader_inline_array(uint32_t manager, int idx)
{
	return effect_loader_manager_base(manager, idx) +
	       EFFECT_LOADER_MODEL_ARRAY_OFF;
}

static inline uint32_t effect_loader_object_addr(uint32_t manager, int idx)
{
	return manager + (uint32_t)idx * EFFECT_LOADER_OBJECT_STRIDE +
	       EFFECT_LOADER_OBJECT_BASE_OFF;
}

static inline uint32_t effect_loader_object_model_array_field(uint32_t manager,
							      int idx)
{
	return effect_loader_object_addr(manager, idx) +
	       EFFECT_LOADER_OBJECT_MODEL_ARRAY_OFF;
}

/* Generated loader membentuk alamat array sebagai manager_base +
 * 0x1594 di tiga situs.  Helper hooks.c mengembalikan offset ini
 * (heap - manager_base) supaya tiga situs tetap satu pola dan jalur
 * inline menghasilkan offset asli persis. */
static inline uint32_t effect_loader_array_offset(uint32_t manager_base,
						  uint32_t heap_array)
{
	return heap_array ? heap_array - manager_base
			  : EFFECT_LOADER_MODEL_ARRAY_OFF;
}
