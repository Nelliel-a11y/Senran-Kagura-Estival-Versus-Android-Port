/* Miyabi bald dressing: CAT arena lender-placement failure.
 * v195 owner3 hair index6/7 desc tmd=0x20 sub=0x91d40 (arena
 * base 0 + cursor), part-guard skips. Deploy decision must fire
 * only for sized-but-undeployed arenas; stock deployed entries
 * and empty/implausible caps stay untouched. */
#include <stdio.h>
#include "cat_arena.h"
#include "part_guard.h"
static int fails;
static void check(const char *n, int ok) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", n); fails += !ok;
}
int main(void) {
	/* v195 placeholder: cap beyond sub cursor, base 0 */
	check("v195 hair arena undeployed -> deploy",
	      cat_arena_should_deploy(0x91d40u + 0x1000u, 0));
	check("placeholder desc tmd=0x20 ditolak guard",
	      part_guard_desc_reason(0x2533f9a8u, 0x20u, 0x91d40u, 0) ==
	      PART_GUARD_DESC_TMD);
	/* after deploy at a real base, same cursors pass the guard
	 * (sub entry validated separately by part-create) */
	const uint32_t base = 0x1e000000u;
	check("sesudah deploy tmd/sub ptr-ok",
	      cat_arena_ptr_ok(base + 0x20u) &&
	      cat_arena_ptr_ok(base + 0x91d40u) &&
	      part_guard_desc_reason(0x2533f9a8u, base + 0x20u, 0, 0) ==
	      PART_GUARD_OK);
	/* stock deployed / empty / implausible: untouched */
	check("stok ter-deploy tidak disentuh",
	      !cat_arena_should_deploy(0x80000u, 0x1c880000u) &&
	      !cat_arena_should_deploy(0x80000u, 0x1cf18000u));
	check("cap 0 / cap sampah tidak deploy",
	      !cat_arena_should_deploy(0, 0) &&
	      !cat_arena_should_deploy(CAT_ARENA_MAX_CAP + 1u, 0) &&
	      cat_arena_should_deploy(CAT_ARENA_MAX_CAP, 0));
	check("base offset-like/float-like deploy, heap tinggi tidak",
	      cat_arena_should_deploy(0x1000u, 0x20u) &&
	      !cat_arena_should_deploy(0x1000u, 0x7f000000u));
	/* entry layout offsets (joint_grow v165 verified) */
	check("offset entry cpu/gpu",
	      cat_arena_cap_off(0) == 0x68u && cat_arena_cap_off(1) == 0x6cu &&
	      cat_arena_base_off(0) == 0x70u && cat_arena_base_off(1) == 0x74u &&
	      cat_arena_cursor_off(0) == 0x60u &&
	      cat_arena_cursor_off(1) == 0x64u &&
	      cat_arena_prev_off(0) == 0x78u && cat_arena_next_off(0) == 0x7cu &&
	      cat_arena_prev_off(1) == 0x80u && cat_arena_next_off(1) == 0x84u);
	check("head lender + align/type pool",
	      cat_arena_head_off(0, 1) == 0xcu &&
	      cat_arena_head_off(1, 1) == 0x148u &&
	      cat_arena_lender_ok(0) && cat_arena_lender_ok(0x4e) &&
	      !cat_arena_lender_ok(-1) && !cat_arena_lender_ok(0x4f) &&
	      cat_arena_align(0) == 16u && cat_arena_align(1) == 256u &&
	      cat_arena_pool_type(0) == 0 && cat_arena_pool_type(1) == 1);
	printf("cat_arena_test: %s\n", fails ? "FAIL" : "ok");
	return fails ? 1 : 0;
}
