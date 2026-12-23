/* Serial guest/render gap instrumentation (one variable, counters only;
 * no early flush, no async threads, no banking, no ring dedup).
 *
 * The G85 log (2026-12-20) showed frame 85.6 ms with render CPU 30.3 ms
 * and GPU scene 26.9 ms: a large serial gap neither number explains.
 * gfx_gpu.c can only see its own side of that gap, so this measures
 * exactly the spans it owns, per presented frame:
 *   guest_gap  previous present -> first scene begin of this frame
 *              (guest logic + everything before the first draw batch;
 *              includes vsync/mailbox wait the present loop absorbed,
 *              so read it beside the frame time, not alone)
 *   record_gap first scene begin -> first command-buffer submit
 *              (draw recording/issue before the GPU gets any work:
 *              the true serial record span)
 *   submits/draws/passes per frame (pass/issue shape; t_pass in the
 *              existing log is the issue CPU inside those submits)
 * Averages + maxima over the log window. Kill switch
 * RECOMP_SERIAL_GAP=0 in gfx_gpu.c (counters and clocks both off).
 * Pure logic: runtime/tests/serial_gap_test.c. */
#ifndef SERIAL_GAP_H
#define SERIAL_GAP_H
#include <stdint.h>
#include <stdio.h>

typedef struct {
	uint64_t present_us;      /* last present (frame boundary) */
	uint64_t scene_us;        /* first scene begin since that present */
	int submitted;            /* a submit already happened this frame */
	/* window accumulators */
	uint64_t frames, guest_sum, guest_max, record_sum, record_max;
	uint64_t submits, draws, passes;
} SerialGap;

static inline void sg_present(SerialGap *g, uint64_t now_us) {
	if (g->present_us && g->scene_us) g->frames++;
	g->present_us = now_us; g->scene_us = 0; g->submitted = 0;
}
static inline void sg_scene_begin(SerialGap *g, uint64_t now_us) {
	if (!g->present_us || g->scene_us) return;   /* first scene only */
	g->scene_us = now_us;
	uint64_t d = now_us > g->present_us ? now_us - g->present_us : 0;
	g->guest_sum += d; if (d > g->guest_max) g->guest_max = d;
}
/* one command-buffer submit holding `draws` draws in `passes` passes */
static inline void sg_submit(SerialGap *g, uint64_t now_us, uint32_t draws, uint32_t passes) {
	g->submits++; g->draws += draws; g->passes += passes;
	if (g->submitted || !g->scene_us) return;    /* first submit only */
	g->submitted = 1;
	uint64_t d = now_us > g->scene_us ? now_us - g->scene_us : 0;
	g->record_sum += d; if (d > g->record_max) g->record_max = d;
}
/* format the window line and reset the accumulators (frame state kept).
 * Returns 0 when no complete frame was seen. */
static inline int sg_format(SerialGap *g, char *out, size_t n) {
	if (!g->frames) return 0;
	double f = (double)g->frames;
	snprintf(out, n,
	         "serial gap: guest %.2f ms avg %.2f max (present->first scene), "
	         "record %.2f avg %.2f max (first scene->first submit), "
	         "%.1f submits/frame, %.0f draws/frame, %.1f passes/frame",
	         g->guest_sum / f / 1e3, g->guest_max / 1e3,
	         g->record_sum / f / 1e3, g->record_max / 1e3,
	         g->submits / f, g->draws / f, g->passes / f);
	g->frames = g->guest_sum = g->guest_max = g->record_sum = g->record_max = 0;
	g->submits = g->draws = g->passes = 0;
	return 1;
}
#endif
