/*
 * Senran v91: present pacing on an absolute slot grid (window.c).
 *
 * v84-v90 pacing held a new-frame submit until period+margin after the
 * PREVIOUS submit (relative). Every submit's own jitter (CAS record,
 * swapchain acquire, scheduler) therefore shifted the next due time by
 * the same amount: the submit phase wandered against scanout until a
 * submit landed just after a vblank, that frame held two refreshes and
 * the next one -- submitted a relative period later, again just after
 * a vblank -- repeated it, while guest frames between window presents
 * were superseded (dropped). At 2x Pintar Native 60 (v90 evidence:
 * guest 49.9/s, window 45.2/s, dropped 7.7%, submit intervals >20 ms
 * 40.8%) the average rate is guest/CPU-bound, but the hold pattern is
 * phase, and relative pacing cannot hold a phase.
 *
 * The grid anchors due slots at anchor + k*period (margin included in
 * the anchor): submit jitter does not move later slots. A frame ready
 * before its slot waits for it (same mailbox-replace protection as
 * v84: submits are never closer than the slot spacing allows); a frame
 * ready after its slot submits at once and the grid advances past it
 * (no catch-up burst, no debt). Resync -- re-anchor at last_submit +
 * period + margin, i.e. exactly the v90 relative due -- when the
 * period changes (framegen output rate, panel), after a stall more
 * than a period past the slot, or when the slot is more than a period
 * in the future (overlay/pause left it stale). RECOMP_PRESENT_GRID=0
 * in window.c restores the v90 relative due exactly.
 *
 * All times are microseconds on the caller's monotonic clock; margin
 * is signed (default -1000: slot 1 ms before the period boundary).
 */
#ifndef PRESENT_GRID_H
#define PRESENT_GRID_H
#include <stdint.h>

typedef struct {
	int64_t next_due;            /* next slot's submit time; 0 = unanchored */
	uint64_t period;             /* slot spacing the anchor was made with */
	uint64_t resyncs;
} PresentGrid;

/* v93: named-argument struct -- the v91 black screen was a positional
 * argument swap at the call site (all integers, compiler silent).
 * Callers use designated initializers, so field order cannot matter
 * and a wrong field name is a compile error. */
typedef struct {
	int64_t last_submit;   /* previous submit (any present), us */
	uint64_t period;       /* slot spacing, us */
	int64_t margin;        /* signed, default -1000 */
	int64_t now;           /* current time, us */
} PresentGridDueArgs;

/* The due time for the next paced submit. */
static inline int64_t present_grid_due(PresentGrid *g, PresentGridDueArgs a) {
	const int64_t last_submit = a.last_submit, margin = a.margin, now = a.now;
	const uint64_t period = a.period;
	/* v92 failsafe: a nonsensical period/margin (e.g. swapped call args,
	 * the v91 black-screen bug) must never park the window thread: submit
	 * now instead of sleeping toward a due time far in the future. */
	if (!period || period > 1000000 || margin < -(int64_t)period || margin > (int64_t)period)
		return now;
	if (last_submit > now + (int64_t)period) return now;
	if (!g->next_due || g->period != period ||
	    now > g->next_due + (int64_t)period || g->next_due > now + (int64_t)period) {
		g->next_due = last_submit + (int64_t)period + margin;
		g->period = period;
		g->resyncs++;
	}
	return g->next_due;
}

/* Senran v91 full-rect snap (window.c present_rect_ex FIT): the Hor+
 * fit rect is ww x wh in exact arithmetic, but float rounding leaves
 * dw/dh a fraction of a pixel short (1.5x: dw 2399.99.. of 2400), so
 * post.c's exact full-cover test failed and CAS paid a CLEAR of the
 * whole swapchain every present (v90 1.5x log: cas-dontcare 34 of
 * 7799 CAS passes, vs 85.7% at 2x where the arithmetic lands exact),
 * with a sub-pixel black edge whose width could wobble with the
 * frame's k tag. Snap a rect that is within a pixel of full-cover on
 * every side to exactly full: the picture stretches by <1 px, the
 * CAS viewport then provably writes every pixel (DONT_CARE safe),
 * and letterbox/pillar rects (dx/dy far from 0) never snap.
 * Returns 1 when snapped. */
static inline int present_rect_snap_full(float ww, float wh, float *dx, float *dy, float *dw, float *dh) {
	if (ww <= 0 || wh <= 0) return 0;
	if (*dx > -1.0f && *dx < 1.0f && *dy > -1.0f && *dy < 1.0f &&
	    *dw > ww - 1.0f && *dw < ww + 1.0f && *dh > wh - 1.0f && *dh < wh + 1.0f) {
		*dx = 0; *dy = 0; *dw = ww; *dh = wh;
		return 1;
	}
	return 0;
}

/* A submit happened at submit_us: advance the grid to the first slot
 * strictly after submit_us + margin (the slot just used, or slots a
 * late frame skipped, are gone -- never owed). */
static inline void present_grid_submitted(PresentGrid *g, int64_t submit_us, int64_t margin) {
	if (!g->next_due || !g->period) return;
	const int64_t floor_us = submit_us + margin;
	if (g->next_due <= floor_us) {
		const uint64_t steps = (uint64_t)(floor_us - g->next_due) / g->period + 1;
		g->next_due += (int64_t)(steps * g->period);
	}
	if (g->next_due <= submit_us) g->next_due += (int64_t)g->period;   /* the slot just used is consumed, even when margin puts it after submit+margin */
}

#endif
