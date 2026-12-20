/* Senran v112: effects/shadow classification (gfx/effects_shadow.h).
 * cc -O1 -Wall -I ../gfx effects_shadow_test.c -o /tmp/effects_shadow_test */
#include <stdio.h>
#include "effects_shadow.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static FxDrawInfo particle(void) {   /* a depth-tested blended particle quad */
	FxDrawInfo d = { 1, 1, 0, 0, 0, 3, 0, 0, 0, 6 };
	return d;
}

int main(void) {
	FxDrawInfo d = particle();
	CHECK(fx_is_effect(&d));
	CHECK(fx_skip(FX_OFF, &d, 0) && fx_skip(FX_OFF, &d, 1));
	CHECK(!fx_skip(FX_FULL, &d, 0) && !fx_skip(FX_FULL, &d, 1));
	CHECK(!fx_skip(FX_REDUCED, &d, 0) && fx_skip(FX_REDUCED, &d, 1));   /* thin every 2nd small */
	CHECK(fx_layer_scale(FX_FULL) == 1.0f && fx_layer_scale(FX_REDUCED) == 0.5f && fx_layer_scale(FX_OFF) == 1.0f);
	CHECK(fx_mode_clamp(-3) == 0 && fx_mode_clamp(9) == 2);

	d = particle(); d.count = 600;   /* v114 large effect mesh: Off skips, Reduced thins half */
	CHECK(fx_skip(FX_OFF, &d, 1) && fx_skip(FX_REDUCED, &d, 1) && !fx_skip(FX_REDUCED, &d, 0));
	d = particle(); d.count = 96; CHECK(fx_skip(FX_REDUCED, &d, 3));
	d = particle(); d.count = 97; CHECK(fx_skip(FX_REDUCED, &d, 3));

	/* never effects, even at Off: */
	d = particle(); d.presented = 0; CHECK(!fx_skip(FX_OFF, &d, 0));        /* offscreen/post scene */
	d = particle(); d.blended = 0; CHECK(!fx_skip(FX_OFF, &d, 0));          /* opaque world/character */
	d = particle(); d.depth_write = 1; CHECK(!fx_skip(FX_OFF, &d, 0));      /* opaque/alpha-tested geometry */
	d = particle(); d.depth_func = 7; CHECK(!fx_skip(FX_OFF, &d, 0));       /* 2D/UI/dialogue/HUD/fade */
	d = particle(); d.stencil_writes = 1; CHECK(!fx_skip(FX_OFF, &d, 0));
	d = particle(); d.vis_query = 1; CHECK(!fx_skip(FX_OFF, &d, 0));
	d = particle(); d.fp_disabled = 1; CHECK(!fx_skip(FX_OFF, &d, 0));

	d = particle(); d.blended = 0; d.frag_blend = 1; CHECK(fx_is_effect(&d));   /* FRAGCOLOR alpha-squared */
	d = particle(); d.blended = 0; d.points = 1; CHECK(fx_is_effect(&d));       /* point-sprite particles */
	d = particle(); d.depth_func = 0; CHECK(fx_is_effect(&d));                  /* NEVER: still transparent layer */

	/* shadow caster scene learning + skip */
	ShadowSurface learned[2] = { { 0x1000, 512, 512 }, { 0x2000, 256, 256 } };
	CHECK(shadow_scene_match(learned, 2, 0x1000, 512, 512, 0));
	CHECK(shadow_scene_match(learned, 2, 0x2000, 256, 256, 0));
	CHECK(!shadow_scene_match(learned, 2, 0x1000, 512, 512, 1));   /* presented scene: never */
	CHECK(!shadow_scene_match(learned, 2, 0x1000, 960, 544, 0));   /* size mismatch (reuse guard) */
	CHECK(!shadow_scene_match(learned, 2, 0x3000, 512, 512, 0));   /* unknown surface */
	CHECK(!shadow_scene_match(learned, 2, 0, 512, 512, 0));
	CHECK(shadow_pass_skip(SHADOW_OFF, 1, 0) && shadow_pass_skip(SHADOW_OFF, 1, 1));
	CHECK(!shadow_pass_skip(SHADOW_HALF, 1, 0) && shadow_pass_skip(SHADOW_HALF, 1, 1)
	      && !shadow_pass_skip(SHADOW_HALF, 1, 2) && shadow_pass_skip(SHADOW_HALF, 1, 3));
	CHECK(!shadow_pass_skip(SHADOW_NATIVE, 1, 1));
	CHECK(!shadow_pass_skip(SHADOW_OFF, 0, 1));   /* unlearned: pass runs, white bind still hides shadow */


	/* v114: Reduced halves ALL effect draws (large meshes too), not only
	 * <=96-index quads -- G85 Lowest/Reduced would otherwise keep the
	 * large transparent effect meshes that dominate overdraw. */
	d = particle(); d.count = 600;
	CHECK(!fx_skip(FX_REDUCED, &d, 0) && fx_skip(FX_REDUCED, &d, 1));
	/* v114 rejection reasons for the diagnostic counter line */
	d = particle(); CHECK(fx_reject(&d) == FX_REJ_NONE);
	d = particle(); d.presented = 0; CHECK(fx_reject(&d) == FX_REJ_OFFSCREEN);
	d = particle(); d.blended = 0; CHECK(fx_reject(&d) == FX_REJ_OPAQUE);
	d = particle(); d.depth_write = 1; CHECK(fx_reject(&d) == FX_REJ_DEPTH_WRITE);
	d = particle(); d.depth_func = 7; CHECK(fx_reject(&d) == FX_REJ_DEPTH_ALWAYS);
	d = particle(); d.stencil_writes = 1; CHECK(fx_reject(&d) == FX_REJ_STENCIL_VIS_FP);
	printf("effects_shadow: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
