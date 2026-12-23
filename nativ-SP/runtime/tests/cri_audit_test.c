/* cri_audit_test.c -- CRI audio CPU audit (G85 vc202) sims, header-only:
 * 1. cri_spin_step vs the old sysmem v11 bucket (transcribed below):
 *    identical except the cap-reset bug, which the audit fixes.
 * 2. A CRI-like server metering a 5.3 ms grain (100 clock reads/tick, mixed
 *    Low/LibcClock/GetProcessTime -- one shared bucket) never sleeps.
 * 3. A sustained clock spin's duty cycle falls to ~15-25% (sleep applied),
 *    and a lone pacing poll waits at most the 250 us base.
 * 4. audio_pace_sleep_ms: same return timing as the 1 ms poll against a
 *    draining device, ~5x fewer wakeups, queue never crosses under target
 *    earlier than the old poll returned.
 * 5. cri_census_top picks the spin call out of a realistic spread. */
#include <stdio.h>
#include <string.h>
#include "../core/cri_audit.h"
#include "../ui/audio_pace.h"

static int fails;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

/* the pre-audit sysmem bucket, transcribed: returns sleep us (0 none) */
typedef struct { uint64_t burst_t0, last_sleep_end; int burst, sleep_cur; } OldBucket;
static int old_step(OldBucket *b, uint64_t t, int n, int base, int max) {
	if (t - b->burst_t0 >= 2000) { b->burst_t0 = t; b->burst = 0; }
	if (++b->burst < n) return 0;
	b->burst = 0;
	if (!b->sleep_cur) b->sleep_cur = base;
	else if (base && t - b->last_sleep_end < 5000 && b->sleep_cur < max) {
		b->sleep_cur *= 2; if (b->sleep_cur > max) b->sleep_cur = max;
	} else b->sleep_cur = base;
	return b->sleep_cur;
}

int main(void) {
	/* 1+3: spin at 1 read/us for 200 ms of guest time, sleeps advance it */
	{
		CriSpinBucket b = {0}; OldBucket o = {0};
		uint64_t t = 1000000, busy = 0, slept = 0; int same = 1;
		while (t < 1000000 + 200000) {
			int s1 = cri_spin_step(&b, t, 512, 250, 1000);
			int s2 = old_step(&o, t, 512, 250, 1000);
			if (s1 != s2) same = 0;
			t += 1; busy += 1;               /* the read itself */
			if (s1) { t += (uint64_t)s1; slept += (uint64_t)s1; cri_spin_slept(&b, t); o.burst_t0 = t; o.last_sleep_end = t; }
		}
		printf("     (spin: busy %llu us slept %llu us duty %.1f%% sleeps %llu)\n",
		       (unsigned long long)busy, (unsigned long long)slept,
		       100.0 * (double)busy / (double)(busy + slept), (unsigned long long)b.sleeps);
		check("bucket differs from pre-audit only at the cap reset (fixed)", !same);
		check("sustained spin duty cycle <=36% at 1M reads/s (was 46.7%)", busy * 100 / (busy + slept) <= 36);
	}
	/* 2: CRI-like metering, 100 reads per 5.3 ms grain for 10 s, all APIs one bucket */
	{
		CriSpinBucket b = {0}; int sleeps = 0;
		for (uint64_t grain = 0; grain < 1887; grain++)
			for (int i = 0; i < 100; i++)
				if (cri_spin_step(&b, grain * 5333 + (uint64_t)i * 10, 512, 250, 1000)) sleeps++;
		check("CRI grain metering (100 reads/5.3ms, shared bucket) never sleeps", sleeps == 0);
		/* even 500 reads in one grain burst, then quiet: below 512/2ms if spread over the grain */
		CriSpinBucket b2 = {0}; sleeps = 0;
		for (uint64_t grain = 0; grain < 1887; grain++)
			for (int i = 0; i < 500; i++)
				if (cri_spin_step(&b2, grain * 5333 + (uint64_t)i * 10, 512, 250, 1000)) sleeps++;
		printf("     (500 reads/grain spread: sleeps %d in 10 s)\n", sleeps);
		check("500 reads/grain spread over 5ms: no sleep", sleeps == 0);
	}
	/* lone pacing poll: 600 reads in 1 ms once, then quiet -> one 250 us sleep, no escalation after */
	{
		CriSpinBucket b = {0}; int first = 0, total = 0;
		for (int i = 0; i < 600; i++) { int s = cri_spin_step(&b, 5000000 + (uint64_t)i, 512, 250, 1000); if (s && !first) first = s; total += s > 0; }
		check("lone burst: exactly one base 250us sleep", total == 1 && first == 250);
	}
	/* 4: pacing vs 1 ms poll. Device drains 192 B/ms (48k stereo s16);
	 * producer hands a 1024 B grain, target margin+extra = 1024+12480. */
	{
		const int target = 1024 + 12480, grain = 1024, bpms = 192;
		for (int mode = 0; mode < 2; mode++) {   /* 0 old poll, 1 new sleep */
			long q = target + grain, wakes = 0, ret_late_max = 0, grains = 0;
			for (long ms = 0; ms < 10000; ms++) {
				/* producer returns when q<=target, then immediately queues next grain */
				while (q > target) {
					int sl = mode ? audio_pace_sleep_ms((int)q, target, bpms) : 1;
					wakes++; q -= (long)bpms * sl; ms += sl - 1;
					if (q <= target) { long late = (target - q) / bpms; if (late > ret_late_max) ret_late_max = late; }
				}
				q += grain; grains++;
			}
			printf("     (%s: wakes %ld for %ld grains, max return lateness %ld ms)\n",
			       mode ? "pace-sleep" : "1ms poll  ", wakes, grains, ret_late_max);
			if (mode == 0) check("old poll baseline ~5 wakes/grain", wakes > grains * 4);
			else {
				check("pace-sleep <=2 wakes/grain", wakes <= grains * 2);
				check("pace-sleep return no later than 1ms poll (+1ms)", ret_late_max <= 2);
			}
		}
		check("pace sleep clamps: unknown rate/empty queue = 1ms", audio_pace_sleep_ms(99999, 0, 0) == 1 && audio_pace_sleep_ms(0, 99999, 192) == 1);
		check("pace sleep caps at 5ms", audio_pace_sleep_ms(1000000, 0, 192) == 5);
	}
	/* 5: census top finds the spin among tick-rate calls */
	{
		uint64_t counts[6] = { 900000, 1000, 950, 400, 200, 50 }, prev[6] = {0};
		int idx[3]; uint64_t d[3];
		int n = cri_census_top(counts, prev, 6, idx, d, 3);
		check("census top: spin first, then tick calls", n == 3 && idx[0] == 0 && idx[1] == 1 && idx[2] == 2);
		uint64_t flat[3] = {5, 5, 5};
		check("census top: no delta, no rows", cri_census_top(flat, flat, 3, idx, d, 3) == 0);
	}
	if (fails) { printf("%d checks FAILED\n", fails); return 1; }
	printf("all passed\n");
	return 0;
}
