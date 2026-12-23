/* Census khusus rute ramai (2026-12-23): counter-only classification for
 * one scene render-pass segment.  It never changes draw order, passes,
 * blending, or visual state; gfx_gpu.c only aggregates these facts and
 * prints one line per 60 presents when RECOMP_RAME_CENSUS=1.
 *
 * A draw is "colourless" only under the strict gate a future colourless
 * segment would need: a real recorded draw (not a visibility query), no
 * framebuffer fetch / FRAGCOLOR blend variant, no half/mix/sub3d routing,
 * and provably no colour write (fragment program disabled, or an explicit
 * GXM colour mask of zero).  A segment is colourless-eligible only when
 * every draw in it is colourless and the caller says the colour attachment
 * itself is not being debug-cleared.  Mixed segments also report their
 * longest colourless run, so a later split can be priced without guessing.
 */
#ifndef RAME_CENSUS_H
#define RAME_CENSUS_H
#include <stdint.h>

typedef struct {
	int present;          /* batch.presented: the displayed scene, not shadow/offscreen */
	int debug_clear;      /* colour attachment is cleared by the debug path */
	uint64_t attach_px;   /* scaled colour attachment texels (stride included) */
} RameSegmentInfo;

typedef struct {
	int query;            /* visibility-query placeholder, not a real draw */
	int fetch;            /* samples a framebuffer copy */
	int frag_blend;       /* FRAGCOLOR blend-unit variant (fzero) */
	int routed;           /* half/mix/sub3d layer routing tag present */
	int fp_disabled;      /* no colour write: fragment program disabled */
	int blend_present;
	int blend_mask;       /* GXM mask A=1 R=2 G=4 B=8 */
	int color_func, alpha_func;
	int kill;             /* fragment program contains KILL */
	int nsmp;             /* fragment sampler units */
	int depth_write;
	int depth_always;
	int hud;
	int half;             /* 0 none, 1 mob, 2 fx (caller maps its enum) */
	uint32_t indices;
	double scissor_screens; /* scissor area / attachment area: an upper bound, not fragment area */
} RameDrawInfo;

typedef struct {
	uint64_t segments, draws, presented_segments, presented_draws;
	uint64_t colorless_segments, colorless_draws;
	uint64_t colorless_presented_segments, colorless_presented_draws;
	uint64_t colorless_offscreen_segments, colorless_offscreen_draws;
	double colorless_mpx, colorless_presented_mpx, colorless_offscreen_mpx;
	uint64_t mixed_segments, mixed_colorless_runs, mixed_colorless_run_draws;
	uint64_t mixed_long_runs, mixed_long_run_draws; /* runs of >= 8 colourless draws */
	double mixed_long_run_mpx;                      /* attachment Mpx if each long run were split out */
	uint64_t blended_draws, kill_draws, kill_blended_draws, kill_smp;
	uint64_t fetch_draws, fp_disabled_draws, mask0_draws;
	uint64_t depth_write_draws, depth_always_draws, hud_draws;
	uint64_t mob_tag_draws, fx_tag_draws, indices;
	double blended_scissor_screens, kill_scissor_screens;
	uint32_t max_segment_draws;
} RameCensus;

static int rame_draw_colorless(const RameDrawInfo *d) {
	if (!d || d->query || d->fetch || d->frag_blend || d->routed) return 0;
	return d->fp_disabled || (d->blend_present && (d->blend_mask & 0xf) == 0);
}

static int rame_draw_blended(const RameDrawInfo *d) {
	return d && (d->frag_blend || (d->blend_present && (d->color_func || d->alpha_func)));
}

/* Feed one whole segment.  draws may be NULL only when n == 0. */
static void rame_census_segment(RameCensus *c, const RameSegmentInfo *seg,
                                const RameDrawInfo *draws, int n) {
	if (!c || !seg || n <= 0) return;
	c->segments++;
	c->draws += (uint64_t)n;
	if (seg->present) {
		c->presented_segments++;
		c->presented_draws += (uint64_t)n;
	}
	if ((uint32_t)n > c->max_segment_draws) c->max_segment_draws = (uint32_t)n;

	int all_colorless = !seg->debug_clear;
	int run = 0;
	for (int i = 0; i < n; i++) {
		const RameDrawInfo *d = &draws[i];
		const int colorless = rame_draw_colorless(d);
		const int blended = rame_draw_blended(d);
		if (!colorless) all_colorless = 0;
		if (colorless) run++;
		else if (run) {
			c->mixed_colorless_runs++;
			c->mixed_colorless_run_draws += (uint64_t)run;
			if (run >= 8) {
				c->mixed_long_runs++;
				c->mixed_long_run_draws += (uint64_t)run;
				c->mixed_long_run_mpx += (double)seg->attach_px / 1000000.0;
			}
			run = 0;
		}
		if (blended) {
			c->blended_draws++;
			if (d->scissor_screens > 0) c->blended_scissor_screens += d->scissor_screens;
		}
		if (d->kill) {
			c->kill_draws++;
			if (blended) c->kill_blended_draws++;
			if (d->nsmp > 0) c->kill_smp += (uint64_t)d->nsmp;
			if (d->scissor_screens > 0) c->kill_scissor_screens += d->scissor_screens;
		}
		if (d->fetch) c->fetch_draws++;
		if (d->fp_disabled) c->fp_disabled_draws++;
		if (d->blend_present && (d->blend_mask & 0xf) == 0) c->mask0_draws++;
		if (d->depth_write) c->depth_write_draws++;
		if (d->depth_always) c->depth_always_draws++;
		if (d->hud) c->hud_draws++;
		if (d->half == 1) c->mob_tag_draws++;
		else if (d->half == 2) c->fx_tag_draws++;
		c->indices += d->indices;
	}
	if (run) {
		c->mixed_colorless_runs++;
		c->mixed_colorless_run_draws += (uint64_t)run;
		if (run >= 8) {
			c->mixed_long_runs++;
			c->mixed_long_run_draws += (uint64_t)run;
			c->mixed_long_run_mpx += (double)seg->attach_px / 1000000.0;
		}
	}

	if (all_colorless) {
		const double mpx = (double)seg->attach_px / 1000000.0;
		c->colorless_segments++;
		c->colorless_draws += (uint64_t)n;
		c->colorless_mpx += mpx;
		if (seg->present) {
			c->colorless_presented_segments++;
			c->colorless_presented_draws += (uint64_t)n;
			c->colorless_presented_mpx += mpx;
		} else {
			c->colorless_offscreen_segments++;
			c->colorless_offscreen_draws += (uint64_t)n;
			c->colorless_offscreen_mpx += mpx;
		}
		/* A wholly colourless segment is not also a mixed-segment run. */
		c->mixed_colorless_runs--;
		c->mixed_colorless_run_draws -= (uint64_t)n;
		if (n >= 8) {
			c->mixed_long_runs--;
			c->mixed_long_run_draws -= (uint64_t)n;
			c->mixed_long_run_mpx -= mpx;
		}
	} else {
		c->mixed_segments++;
	}
}
#endif
