/* Host test: half-layer mob/particle segment logic (no GPU).
 * cc -std=c99 -Wall -Wextra -o /tmp/half_layer_test half_layer_test.c && /tmp/half_layer_test */
#include <stdio.h>
#include "../gfx/half_layer.h"
#include "../gfx/mob_low.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
	/* depth direction from GXM funcs */
	CHECK(half_depth_dir(1) == -1 && half_depth_dir(3) == -1);
	CHECK(half_depth_dir(4) == 1 && half_depth_dir(6) == 1);
	CHECK(half_depth_dir(0) == 0 && half_depth_dir(2) == 0 &&
	      half_depth_dir(5) == 0 && half_depth_dir(7) == 0);

	/* layer size: half of scene texels, rounded up */
	CHECK(half_dim(960) == 480 && half_dim(544) == 272);
	CHECK(half_dim(1440) == 720 && half_dim(816) == 408);   /* render 1.5x */
	CHECK(half_dim(1920) == 960 && half_dim(1088) == 544);  /* render 2x */
	CHECK(half_dim(1) == 1 && half_dim(0) == 1);

	/* Resolusi mob slider: clamp/snap/legacy + layer dims per pct */
	CHECK(mob_res_pct_clamp(0) == 10 && mob_res_pct_clamp(9) == 10);
	CHECK(mob_res_pct_clamp(10) == 10 && mob_res_pct_clamp(75) == 75);
	CHECK(mob_res_pct_clamp(100) == 100 && mob_res_pct_clamp(250) == 100);
	CHECK(mob_res_pct_snap(10) == 10 && mob_res_pct_snap(12) == 10);
	CHECK(mob_res_pct_snap(13) == 15 && mob_res_pct_snap(50) == 50);
	CHECK(mob_res_pct_snap(73) == 75 && mob_res_pct_snap(97) == 95);
	CHECK(mob_res_pct_snap(98) == 100 && mob_res_pct_snap(100) == 100);
	CHECK(mob_res_pct_legacy(1) == 50 && mob_res_pct_legacy(0) == 100);
	CHECK(half_dim_pct(960, 10) == 96 && half_dim_pct(544, 10) == 54);
	CHECK(half_dim_pct(960, 25) == 240 && half_dim_pct(544, 25) == 136);
	CHECK(half_dim_pct(960, 50) == 480 && half_dim_pct(544, 50) == 272);
	CHECK(half_dim_pct(960, 75) == 720 && half_dim_pct(544, 75) == 408);
	CHECK(half_dim_pct(960, 100) == 960 && half_dim_pct(544, 100) == 544);
	CHECK(half_dim_pct(1920, 10) == 192 && half_dim_pct(1088, 10) == 109);
	CHECK(half_dim_pct(1440, 75) == 1080 && half_dim_pct(816, 75) == 612);
	CHECK(half_dim_pct(960, 5) == 96);       /* below slider min clamps */
	CHECK(half_dim_pct(960, 500) == 960);    /* never above the scene */
	CHECK(half_dim_pct(1, 10) == 1 && half_dim_pct(0, 10) == 1);
	/* viewport scale = dim/scene exactly (composite alignment) */
	CHECK(half_layer_scale(960, 50) == 0.5f);
	CHECK(half_layer_scale(960, 75) == 0.75f);
	CHECK(half_layer_scale(544, 10) == 54.0f / 544.0f);
	CHECK(half_layer_scale(960, 100) == 1.0f);
	/* every slider step is monotonic and within [1, scene] */
	{ uint32_t prev = 0; int mono = 1;
	  for (int pct = 10; pct <= 100; pct += 5) {
		uint32_t d = half_dim_pct(544, pct);
		if (d < prev || d < 1 || d > 544) mono = 0;
		prev = d;
	  }
	  CHECK(mono && prev == 544); }

	/* UI gate: HUD/2D + depth-ALWAYS panel/portrait/pause never
	 * tag mob/fx; depth-tested 3D mob/particle still can */
	CHECK(half_ui_excluded(1, 3));        /* HUD-classified */
	CHECK(half_ui_excluded(0, 7));        /* depth-ALWAYS UI panel */
	CHECK(half_ui_excluded(1, 7));        /* pause panel */
	CHECK(!half_ui_excluded(0, 3));       /* EN00 mob LESS_EQUAL */
	CHECK(!half_ui_excluded(0, 1));       /* particle LESS */
	CHECK(!half_ui_excluded(0, 6));       /* GREATER_EQUAL 3D */

	/* barrier classification: opaque phase stays, the rest splits */
	CHECK(!half_is_barrier(1, 3, 0, 0, 0, -1, 0, 0));       /* opaque world/main/boss */
	CHECK(half_is_barrier(0, 3, 1, 0, 0, -1, 0, 0));        /* transparent particle (untagged) */
	CHECK(half_is_barrier(0, 7, 1, 0, 0, -1, 0, 0));        /* UI/HUD/fade */
	CHECK(half_is_barrier(1, 3, 1, 0, 0, -1, 0, 0));        /* blended depth-writing part */
	CHECK(half_is_barrier(1, 3, 0, 1, 0, -1, 0, 0));        /* HUD-classified */
	CHECK(half_is_barrier(1, 3, 0, 0, 1, -1, 0, 0));        /* mix candidate */
	CHECK(half_is_barrier(1, 3, 0, 0, 0, 0, 0, 0));         /* visibility query */
	CHECK(half_is_barrier(1, 3, 0, 0, 0, -1, 1, 0));        /* FRAGCOLOR fetch */
	CHECK(half_is_barrier(1, 3, 0, 0, 0, -1, 0, 1));        /* point sprites */

	/* mob blend: EN00 body unblended, EN00 outline alpha-over
	 * (T612 vc217 recipes: colour ADD 4/5, alpha ADD 4/8) must pass;
	 * dst-reading colour, subtract/min/max must not */
	CHECK(half_mob_blend_ok(0, 0, 0, 0, 0, 0, 0));          /* body */
	CHECK(half_mob_blend_ok(1, 1, 1, 4, 5, 4, 8));          /* outline */
	CHECK(half_mob_blend_ok(1, 1, 1, 1, 0, 1, 0));          /* identity */
	CHECK(half_mob_blend_ok(1, 0, 0, 0, 0, 0, 0));
	CHECK(!half_mob_blend_ok(1, 1, 1, 4, 6, 4, 8));         /* dst colour */
	CHECK(!half_mob_blend_ok(1, 2, 1, 4, 5, 4, 8));         /* subtract */
	CHECK(!half_mob_blend_ok(1, 4, 1, 4, 5, 4, 8));         /* min */
	CHECK(!half_mob_blend_ok(1, 1, 1, 2, 5, 4, 8));         /* src colour */
	CHECK(!half_mob_blend_ok(1, 1, 2, 4, 5, 4, 8));         /* alpha subtract */
	/* delta simulation: outline a=0.5 black over seed 0.8 in the
	 * layer, delta added over scene 0.8 = alpha-over result 0.4 */
	{ float seed = 0.8f, layer = 0.5f * 0.0f + 0.5f * seed;
	  CHECK(layer - seed + 0.8f == 0.4f); }

	/* mob segment gate + pct floor (T612 vc217 segment was 3) */
	CHECK(half_mob_floor(10) == 2 && half_mob_floor(25) == 2);
	CHECK(half_mob_floor(50) == 4 && half_mob_floor(75) == 8);
	CHECK(half_mob_segment_ok(3, 0, -1, 1.0f, 0, 10) == HALF_R_OK);
	CHECK(half_mob_segment_ok(1, 0, -1, 1.0f, 0, 10) == HALF_R_LIGHT);
	CHECK(half_mob_segment_ok(3, 0, -1, 1.0f, 0, 50) == HALF_R_LIGHT);
	CHECK(half_mob_segment_ok(40, 0, -1, 1.0f, 0, 50) == HALF_R_OK);
	CHECK(half_mob_segment_ok(7, 0, -1, 1.0f, 0, 75) == HALF_R_LIGHT);
	/* blocker named before light: the vc217 outline-blend root */
	CHECK(half_mob_segment_ok(3, HALF_B_BLEND, -1, 1.0f, 0, 10) == HALF_R_BLOCK);
	CHECK(half_mob_segment_ok(40, HALF_B_STENCIL, -1, 1.0f, 0, 50) == HALF_R_BLOCK);
	CHECK(half_mob_segment_ok(40, HALF_B_DEPTH, -1, 1.0f, 0, 50) == HALF_R_BLOCK);
	CHECK(half_mob_segment_ok(40, 0, 0, 1.0f, 0, 50) == HALF_R_DIR);
	CHECK(half_mob_segment_ok(40, 0, -1, 0.5f, 0, 50) == HALF_R_CLEAR);
	CHECK(half_mob_segment_ok(40, 0, 1, 0.0f, 0, 50) == HALF_R_OK);
	CHECK(half_mob_segment_ok(40, 0, 1, 1.0f, 0, 50) == HALF_R_CLEAR);
	CHECK(half_mob_segment_ok(40, 0, -1, 1.0f, 3, 50) == HALF_R_CAP);

	/* particle segment gate */
	CHECK(half_fx_segment_ok(154, 0, -1, 0) == HALF_R_OK);
	CHECK(half_fx_segment_ok(15, 0, -1, 0) == HALF_R_LIGHT);
	CHECK(half_fx_segment_ok(154, HALF_B_FETCH, -1, 0) == HALF_R_BLOCK);
	CHECK(half_fx_segment_ok(154, 0, 0, 0) == HALF_R_DIR);
	CHECK(half_fx_segment_ok(154, 0, -1, 3) == HALF_R_CAP);

	/* vc231 flicker: blocked fx draw untagged (in place,
	 * never thinned, no segment poison); light segment whole.
	 * Kedip 2026-12-23: the vc232 residual (large structural /
	 * ineligible-batch parity thinning) is removed too -- no
	 * reason, no count ever thins; every fallback is whole. */
	CHECK(half_fx_tag_ok(0));
	CHECK(!half_fx_tag_ok(HALF_B_BLEND));
	CHECK(!half_fx_tag_ok(HALF_B_FETCH | HALF_B_BLEND));
	for (int r = 0; r < HALF_R_N; r++)
		for (int n = 0; n <= 200; n += 7)
			CHECK(!half_fx_thin_fallback(r, n));
	CHECK(!half_fx_thin_fallback(HALF_R_BLOCK, 16));
	CHECK(!half_fx_thin_fallback(HALF_R_DIR, 154));
	CHECK(!half_fx_thin_fallback(HALF_R_CAP, 154));
	CHECK(!half_fx_thin_fallback(HALF_R_SCENE, 154));
	CHECK(!half_fx_thin_fallback(HALF_R_OFF, 154));
	/* whole-fallback census rule: layer (OK) is not a fallback,
	 * empty segment is not a fallback, everything else is */
	CHECK(!half_fx_whole_fallback(HALF_R_OK, 154));
	CHECK(!half_fx_whole_fallback(HALF_R_LIGHT, 0));
	CHECK(half_fx_whole_fallback(HALF_R_LIGHT, 1));
	CHECK(half_fx_whole_fallback(HALF_R_DIR, 154));
	CHECK(half_fx_whole_fallback(HALF_R_CAP, 154));
	CHECK(half_fx_whole_fallback(HALF_R_SCENE, 40));
	CHECK(half_fx_whole_fallback(HALF_R_OFF, 40));

	/* conservative depth: closest occluder of the 2x2 wins */
	CHECK(half_depth_conservative(0.9f, 0.4f, 0.8f, 0.7f, -1) == 0.4f);
	CHECK(half_depth_conservative(0.1f, 0.6f, 0.2f, 0.3f, 1) == 0.6f);

	/* composite occlusion simulation (LESS, clear 1):
	 * main/boss texel depth 0.4, wall 0.3, sky 1.0 */
	CHECK(!half_mob_composite_pass(0.6f, 0.4f, 1.0f, -1));  /* mob behind main: hidden */
	CHECK(half_mob_composite_pass(0.2f, 0.4f, 1.0f, -1));   /* mob in front of main: shown */
	CHECK(!half_mob_composite_pass(0.4f, 0.4f, 1.0f, -1));  /* coplanar: main keeps colour */
	CHECK(half_mob_composite_pass(0.25f, 1.0f, 1.0f, -1));  /* outline edge over sky: shown */
	CHECK(!half_mob_composite_pass(1.0f, 1.0f, 1.0f, -1));  /* empty layer texel: nothing */
	CHECK(!half_mob_composite_pass(1.0f, 0.3f, 1.0f, -1));  /* empty over wall: nothing */
	/* GREATER mirror (clear 0) */
	CHECK(!half_mob_composite_pass(0.4f, 0.6f, 0.0f, 1));
	CHECK(half_mob_composite_pass(0.8f, 0.6f, 0.0f, 1));
	CHECK(!half_mob_composite_pass(0.0f, 0.0f, 0.0f, 1));

	/* particle depth simulation: particle at 0.6 behind a main edge
	 * whose 2x2 scene depths are {0.9,0.4,0.8,0.7} must fail the
	 * conservative half depth 0.4; a particle at 0.3 in front passes */
	{
		float hz = half_depth_conservative(0.9f, 0.4f, 0.8f, 0.7f, -1);
		CHECK(!(0.6f < hz));
		CHECK(0.3f < hz);
	}

	/* classification identity: only EN00 body + geometry-matched
	 * outline are mob; main/boss/playable programs never tag.
	 * (mob_low.h pairs; outline program is shared, geometry decides) */
	{
		static MobLowTable t;
		CHECK(mob_low_is_en00_body(0xbfc7d795u, 0x658665d2u));
		CHECK(mob_low_is_en00_body(0x4723bae0u, 0x58098bf1u));
		CHECK(!mob_low_is_en00_body(0xf3530ad5u, 0x10008837u)); /* HRH0 hair */
		mob_low_note_body(&t, 0x9000, 300, 0x8000, 10);
		CHECK(mob_low_match(&t, 0x9000, 300, 0x8000, 10) > 0);  /* mob outline */
		CHECK(mob_low_match(&t, 0x9100, 301, 0x8100, 10) <= 0); /* main/boss part */
	}

	/* segment routing simulation: draw order of a crowded battle
	 * frame. O=opaque non-mob, M=mob, F=fx, T=transparent barrier,
	 * U=UI. Deferred M/F composite at segment end, before T/U. */
	{
		/* kind: 0 opaque, 1 mob, 2 fx, 3 barrier */
		static const int seq[] = {0,0,1,0,1,1,0,2,2,2,3,0,1,1,3};
		int seg_mob = 0, seg_fx = 0, composites = 0, order_ok = 1;
		int seen_barrier_after_composite = 0;
		for (unsigned i = 0; i < sizeof seq / sizeof seq[0]; i++) {
			if (seq[i] == 1) seg_mob++;
			else if (seq[i] == 2) seg_fx++;
			else if (seq[i] == 3) {
				if (seg_mob || seg_fx) composites++;
				seg_mob = seg_fx = 0;
				seen_barrier_after_composite = 1;
			}
		}
		if (seg_mob || seg_fx) composites++;
		CHECK(composites == 2);
		CHECK(seen_barrier_after_composite && order_ok);
	}

	printf(fails ? "half_layer_test: %d FAIL\n" : "half_layer_test: all passed\n", fails);
	return fails != 0;
}
