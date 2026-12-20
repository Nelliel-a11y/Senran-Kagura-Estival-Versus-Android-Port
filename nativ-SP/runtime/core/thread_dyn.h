/* Senran v109/v112 dynamic thread placement decision (pure, testable).
 * The monitor in thread_place.c samples movable-thread CPU load every 2 s.
 * Hysteresis: an action is allowed only after the pressure stays above the
 * threshold for 3 consecutive samples AND at least 10 s passed since the
 * last action, so placement cannot flap with scene changes.
 *
 * v112 (Nelliel: Dynamic full like J-Stars, including exactly 2 big cores):
 *  - the busiest movable thread is promoted/kept on a big core (never the
 *    aq/render core; the window core is also avoided when >=3 big cores
 *    leave another choice);
 *  - light movable threads sitting on big cores are evicted to the little
 *    set when the big cores are contended, freeing the non-aq big core on
 *    2-big devices for the busiest thread + CRI audio + window/single-core
 *    guest threads;
 *  - aq/window/single-core critical threads and audio threads are never
 *    movable/evictable;
 *  - audio priority: nice -16 best-effort in Dynamic (CRI guest threads
 *    and the identifiable Cubeb/AAudio callback), -5 in the unchanged
 *    Normal+audio-stabil fallback, untouched in Normal/2-big modes.
 * Modes 0/1/2 never consult this header's plan.
 * v115 (G85 v114 log): Dynamic initial placement stops piling onto the
 * non-aq big core -- 2-big: aq cpu6, window cpu7, CRI not-aq nice -16,
 * GpuFunc/CpuFunc limited-movable on the big set, light movable threads
 * start on the little set; >=4 big: aq/window/GpuFunc/CpuFunc separate
 * cores, busiest movable promoted to a remaining big core, audio
 * outside aq/window. Normal and Normal+audio-stabil are unchanged. */
#ifndef RECOMP_THREAD_DYN_H
#define RECOMP_THREAD_DYN_H
#include <stdlib.h>
#include <string.h>
typedef struct { int hot_streak; long last_move_s; } ThreadDynState;
static inline int thread_dyn_should_move(ThreadDynState *st, int imbalance_pct, long now_s) {
	if (imbalance_pct > 25) st->hot_streak++; else st->hot_streak = 0;
	if (st->hot_streak < 3) return 0;
	if (st->last_move_s && now_s - st->last_move_s < 10) return 0;
	st->hot_streak = 0; st->last_move_s = now_s;
	return 1;
}
/* index of the least-loaded of n cores (loads in percent of one core) */
static inline int thread_dyn_coolest(const int *load_pct, int n) {
	int best = 0;
	for (int i = 1; i < n; i++) if (load_pct[i] < load_pct[best]) best = i;
	return best;
}

/* v112 plan inputs: one row per registered thread. kind: 0 movable,
 * 1 audio (protected), 2 critical aq/window/single-core (protected),
 * 3 limited (v115: GpuFunc/CpuFunc -- movable ONLY between big cores,
 * never to the little set; on >=4 big cores they keep their own core).
 * pinned_cpu: the single cpu the thread's affinity allows, -1 when the
 * affinity is a set (big set / little set / unpinned). */
enum { TDYN_MOVABLE = 0, TDYN_AUDIO = 1, TDYN_CRITICAL = 2, TDYN_LIMITED = 3 };
typedef struct { int load_pct; int cpu; int on_big; int kind; int pinned_cpu; } ThreadDynThread;
typedef struct {
	int promote;      /* thread index to move onto target_cpu, -1 none */
	int target_cpu;   /* big cpu for promote (never aq; window avoided >=3 big) */
	int evict[64];    /* thread indices to move to the little set */
	int nevict;
	int rebalance;    /* v115: limited thread index to pin to rebalance_cpu, -1 none */
	int rebalance_cpu;/* cooler big cpu for rebalance (2-big only) */
	int pressure_pct; /* the pressure figure fed to hysteresis */
} ThreadDynPlan;

static inline int thread_dyn_audio_nice(int thread_mode) {
	return thread_mode == 3 ? -16 : thread_mode == 2 ? -5 : 0;
}

/* Pick the big core a promoted thread may use: coolest big core excluding
 * aq always, excluding window when another big core remains. -1: none. */
static inline int thread_dyn_target_cpu(const int *big, const int *big_load, int nbig,
                                        int aq_cpu, int window_cpu) {
	int best = -1;
	for (int pass = 0; pass < 2 && best < 0; pass++)
		for (int b = 0; b < nbig; b++) {
			if (big[b] == aq_cpu) continue;
			if (pass == 0 && nbig >= 3 && big[b] == window_cpu) continue;
			if (best < 0 || big_load[b] < big_load[best]) best = b;
		}
	return best < 0 ? -1 : big[best];
}

/* v114 thresholds. G85 evidence (v112, crowded ~6 FPS): every movable
 * USER_ALL thread sat on the single non-aq big core cpu7 with window,
 * CpuFunc/GpuFunc, CRI audio; monitor logged on, zero promote/evict.
 * Root cause: at 6 FPS threads mostly BLOCK (present/GPU/locks), so the
 * registered load on cpu7 sums far below the old hot>70 eviction gate
 * and plan.pressure was forced 0, so hysteresis never even built.
 * Contention here is latency/queueing on one core, not saturation.
 * New gates: evict light (<12%) movable threads when the eligible big
 * core carries >45% registered load; promote a stranded busiest at
 * >=15% when the target has room (<85%); move busiest off the hottest
 * core only when the target is >15 points cooler (no flap). */
enum { TDYN_HOT_PCT = 45, TDYN_LIGHT_PCT = 12, TDYN_PROMOTE_PCT = 15,
       TDYN_TARGET_MAX_PCT = 85, TDYN_COOLER_BY = 15 };
static inline ThreadDynPlan thread_dyn_plan(const ThreadDynThread *th, int nth,
                                            const int *big, const int *big_load, int nbig,
                                            int aq_cpu, int window_cpu, int nlittle) {
	ThreadDynPlan p; p.promote = -1; p.target_cpu = -1; p.nevict = 0; p.rebalance = -1; p.rebalance_cpu = -1; p.pressure_pct = 0;
	if (nbig < 2 || nth <= 0) return p;
	int hot = 0, hot_cpu = -1;
	for (int b = 0; b < nbig; b++) {
		if (big[b] == aq_cpu) continue;
		if (big_load[b] > hot) { hot = big_load[b]; hot_cpu = big[b]; }
	}
	int busiest = -1;
	for (int i = 0; i < nth; i++) {
		if (th[i].kind != TDYN_MOVABLE) continue;
		if (busiest < 0 || th[i].load_pct > th[busiest].load_pct) busiest = i;
	}
	int stranded = busiest >= 0 && !th[busiest].on_big ? th[busiest].load_pct : 0;
	int target = thread_dyn_target_cpu(big, big_load, nbig, aq_cpu, window_cpu);
	int target_load = 0;
	for (int b = 0; b < nbig; b++) if (big[b] == target) target_load = big_load[b];
	/* v115: a light movable thread leaves the big core even when it is
	 * the busiest movable one -- otherwise a promoted thread that went
	 * light (<12%) squats on the big core forever (promote needs >=15%,
	 * so the 12/15 gap + hysteresis/cooldown cannot flap). Audio,
	 * critical and limited threads are never evicted. */
	if (nlittle > 0 && hot > TDYN_HOT_PCT)
		for (int i = 0; i < nth && p.nevict < 64; i++)
			if (th[i].kind == TDYN_MOVABLE && th[i].on_big && th[i].load_pct < TDYN_LIGHT_PCT)
				p.evict[p.nevict++] = i;
	if (busiest >= 0 && th[busiest].load_pct >= TDYN_PROMOTE_PCT && target >= 0
	    && th[busiest].cpu != target
	    && ((!th[busiest].on_big && (target_load < TDYN_TARGET_MAX_PCT || p.nevict > 0 || th[busiest].load_pct >= 25))
	        || (th[busiest].on_big && th[busiest].cpu == hot_cpu
	            && hot - target_load > TDYN_COOLER_BY))) {
		p.promote = busiest; p.target_cpu = target;
	}
	/* v115 limited rebalance, exactly 2 big cores (G85 evidence v114:
	 * aq alone on cpu6 at 5-26%, window+GpuFunc+CpuFunc+display+CRI+
	 * movable piled on cpu7; monitor only ever evicted light movable
	 * threads, promote stayed -1, and Normal ran better precisely
	 * because GpuFunc/CpuFunc there get the whole big set cpu6+cpu7).
	 * Dynamic now starts GpuFunc/CpuFunc on the big set too, and the
	 * monitor may pin the busiest limited thread running on the hotter
	 * big core to the cooler one when the cores differ by >15 points.
	 * One thread per gated action; a thread already pinned to the
	 * cooler core is never a candidate, and the reverse move needs the
	 * opposite >15-point imbalance sustained through hysteresis +
	 * cooldown, so placement cannot flap sample to sample. On >=4 big
	 * cores GpuFunc/CpuFunc keep separate cores and never rebalance. */
	int rebalance_pressure = 0;
	if (nbig == 2) {
		int hot_all = big_load[0] > big_load[1] ? 0 : 1, cool_all = 1 - hot_all;
		if (big_load[hot_all] - big_load[cool_all] > TDYN_COOLER_BY)
			for (int i = 0; i < nth; i++) {
				if (th[i].kind != TDYN_LIMITED || th[i].load_pct < 8) continue;
				if (th[i].cpu != big[hot_all] && th[i].pinned_cpu != big[hot_all]) continue;
				if (th[i].pinned_cpu == big[cool_all]) continue;
				if (p.rebalance < 0 || th[i].load_pct > th[p.rebalance].load_pct) {
					p.rebalance = i; p.rebalance_cpu = big[cool_all];
					rebalance_pressure = big_load[hot_all];
				}
			}
	}
	if (p.promote >= 0 || p.nevict > 0 || p.rebalance >= 0) {
		p.pressure_pct = hot > stranded ? hot : stranded;
		if (rebalance_pressure > p.pressure_pct) p.pressure_pct = rebalance_pressure;
		if (p.pressure_pct <= 25) p.pressure_pct = 26;   /* hysteresis gate is >25 */
	}
	return p;
}
/* Parse one /proc/self/task/<tid>/stat line: returns utime+stime ticks,
 * *cpu_out = processor field (39). comm may contain spaces/parens, so
 * fields are counted from the LAST ')'. 0 on malformed input. */
static inline unsigned long long thread_dyn_parse_stat(const char *buf, int *cpu_out) {
	if (!buf) return 0;
	const char *rp = strrchr(buf, ')');
	if (!rp || rp[1] != ' ') return 0;
	unsigned long long ut = 0, st = 0; int proc = -1, field = 3;
	const char *t = rp + 2;
	while (*t) {
		char *end = 0;
		if (field == 14) ut = strtoull(t, &end, 10);
		else if (field == 15) st = strtoull(t, &end, 10);
		else if (field == 39) { proc = (int)strtol(t, &end, 10); break; }
		else { const char *tok = t; while (*t && *t != ' ') t++; if (t == tok) return 0; end = (char *)t; }
		t = end;
		while (*t == ' ') t++;
		field++;
	}
	if (proc < 0) return 0;
	if (cpu_out) *cpu_out = proc;
	return ut + st;
}
#endif
