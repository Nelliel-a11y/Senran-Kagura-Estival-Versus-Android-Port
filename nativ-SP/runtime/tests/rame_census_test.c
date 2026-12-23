/* Census rame (rame_census.h): strict colourless gate + crowded classes.
 * cc -O1 -g -Wall -Wextra -I ../gfx rame_census_test.c -o rame_census_test && ./rame_census_test */
#include <stdio.h>
#include <string.h>
#include "rame_census.h"

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main(void) {
	RameCensus c; memset(&c, 0, sizeof c);

	/* Offscreen shadow-caster-like segment: every draw fp_disabled. */
	RameDrawInfo caster[3] = {
		{ .fp_disabled = 1, .depth_write = 1, .indices = 300 },
		{ .fp_disabled = 1, .depth_write = 1, .indices = 600 },
		{ .blend_present = 1, .blend_mask = 0, .depth_write = 1, .indices = 90 },
	};
	RameSegmentInfo off = { .present = 0, .debug_clear = 0, .attach_px = 1024u * 1024u };
	rame_census_segment(&c, &off, caster, 3);
	CHECK(c.colorless_segments == 1 && c.colorless_offscreen_segments == 1);
	CHECK(c.colorless_draws == 3 && c.mixed_segments == 0);
	CHECK(c.colorless_mpx > 1.04 && c.colorless_mpx < 1.05);
	CHECK(c.mixed_colorless_runs == 0 && c.mixed_long_runs == 0);

	/* Presented crowded segment: 8 colourless, then KILL/blended effects.
	 * The long run is priced separately; the segment itself is mixed. */
	RameDrawInfo crowd[12]; memset(crowd, 0, sizeof crowd);
	for (int i = 0; i < 8; i++) { crowd[i].fp_disabled = 1; crowd[i].indices = 100; }
	for (int i = 8; i < 12; i++) {
		crowd[i].blend_present = 1; crowd[i].blend_mask = 0xf;
		crowd[i].color_func = 1; crowd[i].alpha_func = 1;
		crowd[i].kill = 1; crowd[i].nsmp = 2; crowd[i].indices = 6;
		crowd[i].scissor_screens = 0.5;
	}
	crowd[11].half = 2;
	RameSegmentInfo on = { .present = 1, .debug_clear = 0, .attach_px = 2048u * 1088u };
	rame_census_segment(&c, &on, crowd, 12);
	CHECK(c.segments == 2 && c.draws == 15 && c.presented_draws == 12);
	CHECK(c.mixed_segments == 1 && c.mixed_colorless_runs == 1);
	CHECK(c.mixed_long_runs == 1 && c.mixed_long_run_draws == 8);
	CHECK(c.mixed_long_run_mpx > 2.22 && c.mixed_long_run_mpx < 2.23);
	CHECK(c.blended_draws == 4 && c.kill_draws == 4 && c.kill_blended_draws == 4);
	CHECK(c.kill_smp == 8 && c.fx_tag_draws == 1);
	CHECK(c.blended_scissor_screens == 2.0 && c.kill_scissor_screens == 2.0);
	CHECK(c.max_segment_draws == 12);

	/* Strict gate: fetch, FRAGCOLOR blend, routing, query, and debug-clear
	 * each disqualify an otherwise colourless segment. */
	RameDrawInfo one = { .fp_disabled = 1 };
	RameDrawInfo bad = one; bad.fetch = 1;       CHECK(!rame_draw_colorless(&bad));
	bad = one; bad.frag_blend = 1;              CHECK(!rame_draw_colorless(&bad));
	bad = one; bad.routed = 1;                  CHECK(!rame_draw_colorless(&bad));
	bad = one; bad.query = 1;                   CHECK(!rame_draw_colorless(&bad));
	bad = one; bad.fp_disabled = 0;             CHECK(!rame_draw_colorless(&bad));
	RameCensus c2; memset(&c2, 0, sizeof c2);
	RameSegmentInfo dbg = { .present = 1, .debug_clear = 1, .attach_px = 1000000 };
	rame_census_segment(&c2, &dbg, &one, 1);
	CHECK(c2.colorless_segments == 0 && c2.mixed_segments == 1);

	/* Empty segments count nothing. */
	rame_census_segment(&c2, &dbg, 0, 0);
	CHECK(c2.segments == 1 && c2.draws == 1);

	printf("rame_census_test: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
