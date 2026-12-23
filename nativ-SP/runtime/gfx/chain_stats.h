/* Frame-chain instrumentation (vc215-fix2, counters only, no behaviour
 * change): split the waits the vc215 G85/T612 log could not tell apart.
 *
 * acquire_ms in the perf CSV is one bucket holding four different waits
 * (window.c): the frames-in-flight fence wait (GPU still busy with the
 * submit two presents back = GPU-bound evidence), the gfx_lock wait
 * before gpu_sweep and the relock wait after the swapchain acquire
 * (aq_worker holding the renderer lock in a long batch = CPU-starved
 * evidence), gpu_sweep itself, and the swapchain acquire (compositor /
 * mailbox pacing). present_ms likewise includes the relock wait.
 * gfx_present also drains the whole aq queue first (gfx_dispatch.c), so
 * the display thread's drain wait + queue depth at drain entry say how
 * far behind the producer the draw worker was; the aq batch hold says
 * how long the window thread can be locked out at a stretch.
 *
 * Reading a log: fence >> lock/relock + shallow aq queue = GPU-bound;
 * lock/relock + drain-wait/depth high + fence ~0 = CPU chain-bound;
 * swap high alone = compositor pacing. Pure logic, host-tested in
 * runtime/tests/chain_stats_test.c. Callers gate collection on
 * metrics_on() and serialise with their own mutex. */
#ifndef CHAIN_STATS_H
#define CHAIN_STATS_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
	uint64_t drains, waited, wait_us, depth_sum, depth_max;
	uint64_t batches, batch_ops, batch_hold_us, batch_hold_max_us;
} ChainStats;

static inline void chain_drain(ChainStats *s, uint64_t depth, int waited, uint64_t wait_us) {
	s->drains++;
	s->depth_sum += depth;
	if (depth > s->depth_max) s->depth_max = depth;
	if (waited) { s->waited++; s->wait_us += wait_us; }
}
static inline void chain_batch(ChainStats *s, uint64_t ops, uint64_t hold_us) {
	s->batches++;
	s->batch_ops += ops;
	s->batch_hold_us += hold_us;
	if (hold_us > s->batch_hold_max_us) s->batch_hold_max_us = hold_us;
}
/* one line per report window; frames = presented frames in the window */
static inline int chain_format(const ChainStats *s, uint64_t frames, char *out, size_t n) {
	if (!frames || (!s->drains && !s->batches)) return 0;
	double f = (double)frames;
	snprintf(out, n,
	         "chain: drains %.1f/fr waited %.1f/fr drain-wait %.2f ms/fr depth avg %.1f max %llu | "
	         "aq batch %.1f/fr ops %.0f/fr hold %.2f ms/fr max %.2f ms",
	         s->drains / f, s->waited / f, s->wait_us / 1e3 / f,
	         s->drains ? (double)s->depth_sum / (double)s->drains : 0.0,
	         (unsigned long long)s->depth_max,
	         s->batches / f, s->batch_ops / f, s->batch_hold_us / 1e3 / f,
	         s->batch_hold_max_us / 1e3);
	return 1;
}

typedef struct { uint64_t n, fence_us, lock_us, sweep_us, swap_us, relock_us; } AcqSplit;
static inline void acq_split_add(AcqSplit *a, uint64_t fence_us, uint64_t lock_us,
                                 uint64_t sweep_us, uint64_t swap_us, uint64_t relock_us) {
	a->n++;
	a->fence_us += fence_us; a->lock_us += lock_us; a->sweep_us += sweep_us;
	a->swap_us += swap_us; a->relock_us += relock_us;
}
/* averages in ms per window present; zeros when nothing was sampled */
static inline void acq_split_avg_ms(const AcqSplit *a, double out[5]) {
	double n = a->n ? (double)a->n : 1.0;
	out[0] = a->fence_us / 1e3 / n; out[1] = a->lock_us / 1e3 / n;
	out[2] = a->sweep_us / 1e3 / n; out[3] = a->swap_us / 1e3 / n;
	out[4] = a->relock_us / 1e3 / n;
}
#endif
