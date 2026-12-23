/* CAT arena deploy (Miyabi bald dressing, log v195; mechanism
 * proven v165/v166 in joint_grow.h, extracted narrowly without
 * joint-grow/hair-drive/Kurumi code).
 *
 * fn_8105256e(file,raw) sizes CPU/GPU arenas (entry+0x68/+0x6c)
 * and places them via lender fn_81050972 (entry+0x70/+0x74).
 * Over lender capacity placement returns 0; constructors then
 * bump cursors entry+0x60/+0x64 from base 0, so entry+0x38
 * (TMD array) = 0x20 and entry+0x3c (sub array) = a bare cursor
 * offset. Dressing builder fn_810eca58 slot sb6/sb7 is hair
 * (index6/7, string table _hair): v195 owner3 desc tmd=0x20
 * sub=0x91d40, part-guard skips desc-tmd-kosong, Miyabi bald
 * although hr01_L mod bytes were served. Mod hr01_L CPU arena
 * cursor reaches 0x91d40 (orig hair ~0x1d580/0x208b0 span).
 *
 * Fix: after original sizing/placement, only a missing arena
 * base with nonzero plausible capacity is deployed outside the
 * lender (pool alloc like the lender<0 path, guest-malloc
 * fallback when the pool is full), zeroed, installed, tracked
 * for reuse, and unlinked from the lender list so compaction
 * fn_81052c22 cannot move it back into the over-capacity
 * lender. Stock deployed entries are untouched. */
#ifndef CAT_ARENA_H
#define CAT_ARENA_H
#include <stdint.h>

#define CAT_ARENA_CHUNK_COUNT 0x81826b60u
#define CAT_ARENA_CHUNK_BASE  0x81827068u  /* global+0x508 */
#define CAT_ARENA_CHUNK_GLOBAL 0x81826b60u
#define CAT_ARENA_ENTRY_STRIDE 0x90u
#define CAT_ARENA_MAX_CAP 0x4000000u
#define CAT_ARENA_REGISTRY_MAX 128

static inline int cat_arena_ptr_ok(uint32_t a) {
	return a && !(a & 3u) &&
	       ((a >= 0x10000000u && a < 0x80000000u) ||
	        (a >= 0x80000000u && a < 0x84000000u));
}
/* Deploy only when lender placement failed: capacity sized by
 * the original, base still not a plausible pointer. */
static inline int cat_arena_should_deploy(uint32_t cap, uint32_t base) {
	return cap && cap <= CAT_ARENA_MAX_CAP && !cat_arena_ptr_ok(base);
}
static inline uint32_t cat_arena_cap_off(int gpu)  { return gpu ? 0x6cu : 0x68u; }
static inline uint32_t cat_arena_base_off(int gpu) { return gpu ? 0x74u : 0x70u; }
static inline uint32_t cat_arena_cursor_off(int gpu) { return gpu ? 0x64u : 0x60u; }
static inline uint32_t cat_arena_prev_off(int gpu) { return gpu ? 0x80u : 0x78u; }
static inline uint32_t cat_arena_next_off(int gpu) { return gpu ? 0x84u : 0x7cu; }
static inline uint32_t cat_arena_head_off(int gpu, int32_t lender) {
	return (gpu ? 0x144u : 0x8u) + (uint32_t)lender * 4u;
}
static inline int cat_arena_lender_ok(int32_t lender) {
	return lender >= 0 && lender <= 0x4e;
}
static inline uint32_t cat_arena_align(int gpu) { return gpu ? 256u : 16u; }
static inline int cat_arena_pool_type(int gpu) { return gpu ? 1 : 0; }
#endif
