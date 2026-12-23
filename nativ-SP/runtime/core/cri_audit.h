/* cri_audit.h -- pure logic for the CRI audio CPU audit (G85 vc202 log:
 * CRI Server Manager 20.8% median / 24.3% max of one big core in battle,
 * CRI Atom AudioOut 7.9%, both blocked 0.0 waits/frame; menu 2.6%/5.3%).
 * The guest CRI code itself cannot be cut without changing the mix, so the
 * only safe lever in host code is a polling spin: a thread that reads a
 * clock (or any cheap HLE) hundreds of thousands of times a second is
 * waiting, not working, and a short sleep frees its core for the window /
 * CpuFunc threads sharing cpu7 without changing any returned value (the
 * clock is re-read after the sleep). This header is the token bucket that
 * decides that sleep, extracted from sysmem.c's v11 time-spin so the test
 * exercises the exact production logic, plus the census top-delta picker
 * used by main.c's diag-only CRI HLE census. No globals, no I/O. */
#ifndef RECOMP_CRI_AUDIT_H
#define RECOMP_CRI_AUDIT_H
#include <stdint.h>
#include <string.h>

/* Token bucket: `n` clock reads inside a 2 ms window is a spin (default
 * 512/2 ms = 256k reads/s, far above any legitimate time-slicing reader;
 * an audio server ticking every 5.3 ms grain that metered its work with
 * even 100 reads a tick would be at 19k/s, 13x under the threshold).
 * Back-to-back episodes (next burst fills within 5 ms of the last sleep)
 * double the sleep up to the cap, so a sustained spin's duty cycle falls
 * to at most ~34% of its core at 1M reads/s (less faster) while a lone pacing poll never waits more than
 * the base sleep -- at most 1 ms late against a >=10 ms audio queue. */
typedef struct {
	uint64_t burst_t0, last_sleep_end, calls, sleeps;
	int burst, sleep_cur_us;
} CriSpinBucket;

/* One clock read at guest time `t` (us, monotonic). Returns the sleep to
 * perform now in us (0 = none). The caller sleeps, then calls
 * cri_spin_slept() with the re-read clock; the value it returns to the
 * guest is that re-read, never the pre-sleep one. */
static inline int cri_spin_step(CriSpinBucket *b, uint64_t t, int n, int base_us, int max_us) {
	b->calls++;
	if (t - b->burst_t0 >= 2000) { b->burst_t0 = t; b->burst = 0; }
	if (++b->burst < n) return 0;
	b->burst = 0; b->sleeps++;
	if (!b->sleep_cur_us) b->sleep_cur_us = base_us;
	else if (base_us && t - b->last_sleep_end < 5000) {
		/* back-to-back: double up to the cap and STAY there. The pre-audit
		 * bucket reset to base once at the cap (250,500,1000,250,...),
		 * so a sustained 1M-read/s spin kept 46.7% of its core instead of
		 * the intended ~34% (512 us burst per 1 ms cap sleep; less at
		 * faster spin rates). The cap itself is unchanged: no single
		 * sleep ever exceeds max_us, so audio latency is untouched. */
		b->sleep_cur_us *= 2;
		if (b->sleep_cur_us > max_us) b->sleep_cur_us = max_us;
		if (b->sleep_cur_us < base_us) b->sleep_cur_us = base_us;
	} else b->sleep_cur_us = base_us;
	return b->sleep_cur_us;
}
static inline void cri_spin_slept(CriSpinBucket *b, uint64_t t_after) {
	b->burst_t0 = t_after; b->last_sleep_end = t_after;
}

/* Census: pick the `cap` indices with the largest (counts - prev) delta,
 * descending; ties keep the lower index first (stable, deterministic log).
 * Returns how many were picked (only positive deltas). O(n*cap), called
 * once per report (5 s), never per call. */
static inline int cri_census_top(const uint64_t *counts, const uint64_t *prev, int n,
				 int *out_idx, uint64_t *out_delta, int cap) {
	int picked = 0;
	for (int k = 0; k < cap; k++) {
		int best = -1; uint64_t best_d = 0;
		for (int i = 0; i < n; i++) {
			uint64_t d = counts[i] - prev[i];
			if (!d || d <= best_d) continue;
			int seen = 0;
			for (int j = 0; j < picked; j++) if (out_idx[j] == i) seen = 1;
			if (!seen) { best = i; best_d = d; }
		}
		if (best < 0) break;
		out_idx[picked] = best; out_delta[picked] = best_d; picked++;
	}
	return picked;
}
#endif
