/* vc203 focused phase sim: exact frame event-flag semantics from
 * kernel.c (evf_match/evf_take) + the G85 battle chain calibrated from
 * the vc203 log (300 presents/34.59 s = 115.3 ms/frame):
 *   main sets bit1(0x2)->CpuFunc, bit2(0x4)->GpuFunc, waits AND
 *   bits 0x18 mode 0x4 (AND + clear own bits);
 *   CpuFunc blocked 97.97 ms/fr over 9.1 waits, busy 6.9%;
 *   GpuFunc blocked 77.68 ms/fr (waits main 0x4), busy 17.6%;
 *   DisplayQueue blocked 98.18 ms/fr on GpuFunc Ready;
 *   CThread x3 each <2.5% busy (absent from waits top-14) on little
 *   cores (capacity 495 vs big 1024).
 * Question: how much serial waiting can moving CThread job workers to
 * the big set remove? Their total compute is <3 x 2.88 = 8.65 ms/fr at
 * little capacity; the rest of CpuFunc's 97.97 ms/fr is non-compute
 * latency whose producer the uid-keyed census dropped (2,244 edges).
 * The sim therefore reports an UPPER bound, not a phone claim. */
#include <stdio.h>
#include <string.h>
static int checks, fails;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL %d %s\n", __LINE__, #x); } } while (0)

/* exact kernel.c semantics */
static int evf_match(unsigned pat, unsigned bits, unsigned mode) {
	return (mode & 1) ? (pat & bits) != 0 : (pat & bits) == bits;
}
static unsigned evf_take(unsigned pat, unsigned bits, unsigned mode) {
	if (mode & 2) pat = 0;
	if (mode & 4) pat &= ~bits;
	return pat;
}

typedef struct {
	double frame_ms, main_blocked, cpufunc_blocked, gpufunc_blocked;
	double producer_done_ms;   /* when CpuFunc sets its done bit */
	int order_violations, presents, releases;
	unsigned pat_end;
} Sim;

/* One frame. cap = CThread capacity (495 little / 1024 big).
 * job_cpu_total = CThread compute at little capacity (upper bound
 * 8.65 ms/fr), split over 8 serial job joins; per-job non-compute
 * latency L calibrated so little-cap blocked matches the log. */
static Sim run_frame(double cap, double job_cpu_total, double L) {
	Sim s; memset(&s, 0, sizeof s);
	unsigned pat = 0;
	double t = 0;
	/* main releases both workers, then waits AND 0x18 */
	pat |= 0x2 | 0x4; s.releases++;
	if (!evf_match(pat, 0x2, 0x4) || !evf_match(pat, 0x4, 0x4)) s.order_violations++;
	pat = evf_take(pat, 0x2, 0x4);            /* CpuFunc takes bit1 */
	pat = evf_take(pat, 0x4, 0x4);            /* GpuFunc takes bit2 */
	if (pat != 0) s.order_violations++;       /* no bit leaks into done phase */
	/* GpuFunc branch: 20.3 ms busy (17.6% of 115.3) but its done bit
	 * lands at main_wake - 77.68 (its logged wait for the next
	 * release) = 31.3 ms wall, incl. aq/renderer-lock queueing. */
	double gpu_done = 31.3;
	/* CpuFunc branch: 8 serial job joins, wake latency 0.15 ms each
	 * (log wake avg 118-212 us), compute scales with capacity. */
	double cpu_t = 0;
	for (int j = 0; j < 8; j++)
		cpu_t += L + (job_cpu_total / 8.0) * (495.0 / cap) + 0.15;
	s.cpufunc_blocked = cpu_t;
	s.producer_done_ms = cpu_t + 11.02;
	/* done bits: GpuFunc first in battle, CpuFunc last (census
	 * producer attribution), main AND-wait releases only at both. */
	/* CpuFunc done bit lands after its own busy/dispatch slices too:
	 * log main blocked 108.99 - CpuFunc blocked 97.97 = 11.02 ms. */
	double cpu_done = cpu_t + 11.02;
	double main_wake = cpu_done > gpu_done ? cpu_done : gpu_done;
	pat |= 0x10;
	if (evf_match(pat, 0x18, 0x4)) s.order_violations++;  /* AND: one bit is not enough */
	pat |= 0x8;
	if (!evf_match(pat, 0x18, 0x4)) s.order_violations++;
	pat = evf_take(pat, 0x18, 0x4);
	s.pat_end = pat;
	s.main_blocked = main_wake;
	s.gpufunc_blocked = main_wake - gpu_done;  /* waits next release */
	/* present after GpuFunc queue + main cycle; frame = main wake +
	 * main's own slice (4.0% busy = 4.6 ms) + present slice to reach
	 * the logged 115.3 ms at little capacity (calibration constant). */
	s.presents = 1;
	s.frame_ms = main_wake + 6.3;   /* main slice + present: 108.99+6.3 = 115.3 logged */
	(void)t;
	return s;
}

int main(void) {
	/* calibrate L: little-cap CpuFunc blocked = 97.97 (log) with
	 * job compute at its upper bound 8.65 ms/fr. */
	double L = (97.97 - 8.65 - 8 * 0.15) / 8.0;
	Sim little = run_frame(495, 8.65, L);
	Sim big = run_frame(1024, 8.65, L);
	CHECK(little.order_violations == 0 && big.order_violations == 0);
	CHECK(little.pat_end == 0 && big.pat_end == 0);        /* bits cleared exactly */
	CHECK(little.presents == 1 && big.presents == 1);      /* present count/order kept */
	CHECK(little.cpufunc_blocked > 97.9 && little.cpufunc_blocked < 98.0);
	/* producer earlier by exactly the compute slice that capacity
	 * scaling can remove: 8.65 x (1 - 495/1024) = 4.47 ms/fr upper
	 * bound (all job compute serial on the critical path). */
	double saved = little.producer_done_ms - big.producer_done_ms;
	CHECK(saved > 4.4 && saved < 4.5);
	CHECK(big.frame_ms < little.frame_ms);
	/* parallel-jobs lower bound: only one worker's slice (2.88 ms)
	 * on the critical path saves 1.49 ms/fr. */
	Sim big_par = run_frame(1024, 2.88, (97.97 - 2.88 - 8 * 0.15) / 8.0);
	Sim little_par = run_frame(495, 2.88, (97.97 - 2.88 - 8 * 0.15) / 8.0);
	double saved_par = little_par.producer_done_ms - big_par.producer_done_ms;
	CHECK(saved_par > 1.4 && saved_par < 1.6);
	/* zero-compute limit: if jobs only wait, placement saves 0 --
	 * the sim must not invent a gain. */
	Sim z_l = run_frame(495, 0.0, (97.97 - 8 * 0.15) / 8.0);
	Sim z_b = run_frame(1024, 0.0, (97.97 - 8 * 0.15) / 8.0);
	CHECK(z_l.producer_done_ms == z_b.producer_done_ms);
	printf("evf_phase_sim: %d checks, %d failed\n", checks, fails);
	printf("  before (CThread little 495): frame %.1f ms (%.2f fps) main blocked %.1f CpuFunc blocked %.1f GpuFunc blocked %.1f\n",
	       little.frame_ms, 1000.0 / little.frame_ms, little.main_blocked, little.cpufunc_blocked, little.gpufunc_blocked);
	printf("  after  (CThread big 1024):   frame %.1f ms (%.2f fps) main blocked %.1f CpuFunc blocked %.1f GpuFunc blocked %.1f\n",
	       big.frame_ms, 1000.0 / big.frame_ms, big.main_blocked, big.cpufunc_blocked, big.gpufunc_blocked);
	printf("  producer earlier: %.2f ms/fr upper bound (serial compute), %.2f ms/fr parallel bound, 0 if jobs only wait\n",
	       saved, saved_par);
	printf("  non-compute latency per job join L=%.2f ms (blocker: producer unattributed in vc203 census, 2244 dropped edges)\n", L);
	return fails != 0;
}
