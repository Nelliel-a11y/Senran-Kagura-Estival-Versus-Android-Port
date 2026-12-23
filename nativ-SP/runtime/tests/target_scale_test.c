/* target_scale_test.c -- RECOMP_TARGET_SCALE's rules (runtime/gfx/target_scale.h), as gfx_gpu.c applies them per target:
 *  - "720x408:1.3333" draws Uncharted's 720x408 world at 4/3 the render scale (5x at 4x), and only with full_res_world on;
 *  - "360x204:0" (UC-LAMP) keeps that size at the game's own resolution at any render scale, full_res_world or not, and a
 *    wider aspect still widens it; other sizes take the render scale.
 * Fail-before: the old parser took factors 1..4 only and stopped at "360x204:0", so every glow buffer drew at the render
 * scale (Uncharted's lamps: a grid of squares at 4x). Build: README.md here.
 */
#include <stdio.h>
#include "../gfx/target_scale.h"

static int fails;
static void check(const char *what, int ok) { printf("%-72s %s\n", what, ok ? "ok" : "FAILED"); if (!ok) fails++; }

int main(void) {
	TargetScaleRule r[TARGET_SCALE_RULES]; uint8_t sx, sy;
	int n = target_scale_parse("720x408:1.3333,360x204:0,180x102:0,256x512:0,32x32:0", r);
	check("Uncharted's five rules parse (the 0 factors too)", n == 5 && r[1].f == 0.0f && r[4].w == 32);
	target_scale_of(r, n, 720, 408, 16, 16, 1, &sx, &sy);   /* quarter units: 16 = 4x */
	check("720x408 at render scale 4: 5.5x (4/3 of it, rounded to the nearest half as before)", sx == 22 && sy == 22);
	target_scale_of(r, n, 720, 408, 16, 16, 0, &sx, &sy);
	check("720x408 with full_res_world off: the render scale (4x)", sx == 16 && sy == 16);
	target_scale_of(r, n, 360, 204, 16, 16, 1, &sx, &sy);
	check("360x204 (factor 0) at render scale 4: 1x", sx == 4 && sy == 4);
	target_scale_of(r, n, 180, 102, 24, 24, 0, &sx, &sy);
	check("180x102 (factor 0) at 6x, full_res_world off: still 1x", sx == 4 && sy == 4);
	target_scale_of(r, n, 256, 512, 16, 32, 1, &sx, &sy);
	check("256x512 (factor 0) at 4x with a 2x wider aspect (8x across): 2x across, 1x down", sx == 8 && sy == 4);
	target_scale_of(r, n, 960, 544, 16, 16, 1, &sx, &sy);
	check("960x544 (no rule): the render scale", sx == 16 && sy == 16);
	check("the rule that decided: 1 for 360x204, -1 for none", target_scale_of(r, n, 360, 204, 16, 16, 1, &sx, &sy) == 1 && target_scale_of(r, n, 960, 544, 16, 16, 1, &sx, &sy) == -1);
	check("a factor above 4 or between 0 and 1 is malformed: parsing stops there", target_scale_parse("720x408:5,360x204:0", r) == 0 && target_scale_parse("360x204:0.5", r) == 0);
	check("no setting: no rules", target_scale_parse(NULL, r) == 0 && target_scale_parse("", r) == 0);
	target_scale_of(r, 0, 720, 408, 32, 32, 1, &sx, &sy);
	check("at most 8 a guest pixel", sx == 32 && sy == 32);
	target_scale_of(r, n, 960, 544, 6, 6, 1, &sx, &sy);
	check("Senran 1.5x: no rule takes 6 quarter units (960x544 -> 1440x816)", sx == 6 && sy == 6);
	target_scale_of(r, n, 360, 204, 6, 6, 1, &sx, &sy);
	check("Senran 1.5x factor 0: back to 1x (4 quarter units)", sx == 4 && sy == 4);
	target_scale_of(r, n, 960, 544, 2, 2, 1, &sx, &sy);
	check("main 0.5x: no rule takes 2 quarter units (480x272)", sx == 2 && sy == 2);
	target_scale_of(r, n, 960, 544, 3, 3, 1, &sx, &sy);
	check("main 0.75x: no rule takes 3 quarter units (720x408)", sx == 3 && sy == 3);
	target_scale_of(r, n, 360, 204, 2, 2, 1, &sx, &sy);
	check("main 0.5x factor 0: guest 1x kept (4 quarter units)", sx == 4 && sy == 4);
	n = target_scale_parse("720x408:1.3333,360x204:0", r);
	target_scale_of(r, n, 720, 408, 24, 24, 1, &sx, &sy);
	check("boost rule at main 6x: capped at the 8x target ceiling (32), never 24x", sx == 32 && sy == 32);
	target_scale_of(r, n, 360, 204, 0, 0, 1, &sx, &sy);
	check("rs/rx 0 (corrupt): no divide-by-zero, factor-0 stays guest 1x", sx == 4 && sy == 4);
	target_scale_of(r, 0, 960, 544, -4, 999, 1, &sx, &sy);
	check("rs/rx out of range: clamped inside 1..32 quarter units", sx == 32 && sy == 4);
	printf("%s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
