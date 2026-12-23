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

/* vc202 G85: guest main is the frame-chain producer but Dynamic started it
 * on little cores (capacity 495 vs big 1024); it reached 16-19% yet the
 * load-gated promote never fired through hysteresis. Main is therefore
 * critical from birth in Dynamic, never movable/evictable. CPU set:
 * 2 big -> whole big set (same latency treatment as GpuFunc/CpuFunc;
 * pinning only non-aq would pile it onto window+CRI); >=3 big -> big
 * excluding aq, and excluding window when another core remains.
 * Returns count written to out[]. */
static inline int thread_dyn_main_cpus(const int *big,int nbig,int aq_cpu,int window_cpu,int *out){
    if(!big||!out||nbig<2) return 0;
    if(nbig==2){ out[0]=big[0]; out[1]=big[1]; return 2; }
    int n=0;
    for(int pass=0;pass<2&&!n;pass++)
        for(int i=0;i<nbig;i++){
            if(big[i]==aq_cpu) continue;
            if(pass==0&&nbig>=4&&big[i]==window_cpu) continue;
            out[n++]=big[i];
        }
    return n;
}
/* vc203 G85 queue census: the frame chain is main -(bit1)-> CpuFunc
 * -(per-job event flags)-> the 3 "CThread" job workers, and main waits
 * AND bits 0x18 for CpuFunc+GpuFunc. In battle CpuFunc was blocked
 * 97.97 ms/frame over 9.1 waits at only 6.9% busy and main 108.99
 * ms/frame on CpuFunc's done bit, while GpuFunc finished early (77.78
 * ms/frame waiting for main's next release) and the big cores sat at
 * ~41-43% registered load. The CThreads start on the little set
 * (capacity 495 vs big 1024) and the load-gated promote (>=15%) can
 * never fire for them: latency-bound job workers each stay under ~2.5%
 * busy precisely because the chain serialises them -- the same failure
 * the vc202 main fix addressed for the producer. On exactly 2 big
 * cores they are therefore producer-critical from birth on the whole
 * big set (thread_dyn_main_cpus), never evicted. >=3 big cores keep
 * the proven movable-little + promote path untouched (T820 invariant);
 * Normal/audio-stabil modes never consult this. Kill switch
 * RECOMP_CTHREAD_BIG=0 in thread_place.c. */
static inline int thread_dyn_job_critical(const char *name, int nbig) {
	return name && nbig == 2 && !strcmp(name, "CThread");
}
/* vc203 battle waits: DeployThread x2 + LoadThread x3 + ADV_CAST_THREAD
 * were 17.1% busy in aggregate (19.7 ms/frame of compute at the 115.3
 * ms/frame census window), but they are fibers, not guest threads: no
 * thread_place_guest call ever placed their host strands, so strands
 * created by a little-set owner inherited little affinity and parked
 * strands were never moved. On exactly 2 big cores these named job
 * fibers therefore get the whole big set (never a single-core pin, so
 * they cannot permanently squat on aq's core; the scheduler still
 * balances them against aq/CRI). >=3 big cores (T820) are untouched:
 * their owners already start on big cores. Kill switch
 * RECOMP_FIBER_BIG=0 in thread_place.c. */
static inline int thread_dyn_fiber_job_critical(const char *name, int nbig) {
	return name && nbig == 2
	    && (!strcmp(name, "DeployThread") || !strcmp(name, "LoadThread")
	        || !strcmp(name, "ADV_CAST_THREAD"));
}
/* Host nice for the frame chain on exactly 2 big cores. Guest priorities
 * are DisplayQueue 64, CpuFunc/GpuFunc 96, CRI Atom 128, CRI Server 132,
 * main/CThread 160, yet the host gave CRI nice -16 and everything else
 * -4: the audio server could preempt the very chain it is guest-below.
 * CRI keeps -16 (audio safety is proven; lowering it is the risky
 * direction) and the chain is raised instead: aq/window/DisplayQueue/
 * CpuFunc/GpuFunc -10, producers main/CThread/job fibers -6. Dynamic
 * exactly-2-big only; >=3 big cores and other modes return 0 (untouched).
 * Kill switch RECOMP_FRAME_NICE=0 in thread_place.c. */
static inline int thread_dyn_frame_nice(const char *name, int thread_mode, int nbig) {
	if (!name || thread_mode != 3 || nbig != 2) return 0;
	if (!strcmp(name, "aq_worker") || !strcmp(name, "window/present")
	    || strstr(name, "GpuFunc") || strstr(name, "CpuFunc")
	    || strstr(name, "DisplayQueue")) return -10;
	if (!strcmp(name, "main") || !strcmp(name, "CThread")
	    || thread_dyn_fiber_job_critical(name, nbig)) return -6;
	return 0;
}
static inline int thread_dyn_audio_nice(int thread_mode) {
	return thread_mode == 3 ? -16 : thread_mode == 2 ? -5 : 0;
}
/* vc215 G85/T612: SceGxmDisplayQueue was pinned to the non-aq big core
 * with window+CRI (cpu7), yet it holds the renderer lock 8.21 ms/frame
 * (queued 5.31) at only 2.6% busy -- while it holds that lock the aq
 * core is blocked on it and idle, and while CRI (nice -16) runs on cpu7
 * the flip waits behind audio. On Dynamic exactly-2-big it therefore
 * gets the whole big set like GpuFunc/CpuFunc: the scheduler can run
 * the flip on whichever big core is free. Other modes/topologies keep
 * the proven single-core placement (T612 v104 mode 2, T820 normal).
 * Kill switch RECOMP_DQ_BIGSET=0 in thread_place.c. */
static inline int thread_dyn_display_bigset(const char *name, int thread_mode, int nbig) {
	return name && thread_mode == 3 && nbig == 2
	    && !strcmp(name, "SceGxmDisplayQueue");
}
/* vc215: the limited-thread rebalance pin ping-ponged GpuFunc between
 * the two big cores (G85 5 pins, T612 2, in ~200 s sessions) based on
 * registered load only (~110 of ~192 points of process CPU on G85, so
 * the "cooler" core was often not cooler). GpuFunc/CpuFunc start on the
 * whole big set and the scheduler already splits them at ms scale
 * (G85: GpuFunc cpu6 80% of battle samples, CpuFunc cpu7 80%; T612 the
 * mirror), so on Dynamic exactly-2-big the monitor no longer pins a
 * limited thread to one core; it logs the suppressed rebalance instead.
 * RECOMP_DYN_REBALANCE=1 restores the v115 pin for A/B. */
static inline int thread_dyn_limited_pin_allowed(int thread_mode, int nbig, int restore_env) {
	if (thread_mode == 3 && nbig == 2 && !restore_env) return 0;
	return 1;
}
/* vc215: host helper threads created by a pinned thread inherit its
 * affinity -- the visibility poller (250 us poll loop) and the 4
 * fetch-bounds workers were created by aq_worker and inherited the aq
 * core cpu6; the metrics sampler and this monitor inherit the window
 * core cpu7. None is frame-critical, so on Dynamic exactly-2-big they
 * move to the little set (6 idle cores) instead of competing with the
 * chain. Other modes/topologies are untouched (T820 behaviour same).
 * Kill switch RECOMP_HELPER_LITTLE_2BIG=0 in thread_place.c. */
static inline int thread_dyn_helper_little_2big(int thread_mode, int nbig) {
	return thread_mode == 3 && nbig == 2;
}
/* vc216 (Claude patch, Nelliel test T612 1x: Normal + Mode performa
 * Mati FPS tengah 28->29, waktu <27 FPS 43%->24%, render CPU
 * 20->16 ms; dua setting diubah sekaligus): Dynamic on exactly 2 big
 * cores is forced to Normal so aq/GpuFunc/CpuFunc keep the whole big
 * set instead of piling on one core. Narrowed from the patch as sent
 * (which forced every mode): mode 1 (g80-2big) and mode 2 (T612 v104
 * Normal+audio-stabil, proven placement) stay selectable.
 * RECOMP_2BIG_DYNAMIC=1 restores Dynamic for A/B. */
static inline int thread_dyn_effective_mode(int thread_mode, int nbig, int keep_dynamic) {
	if (thread_mode == 3 && nbig == 2 && !keep_dynamic) return 0;
	return thread_mode;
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
       TDYN_TARGET_MAX_PCT = 85, TDYN_COOLER_BY = 15,
       /* vc203: limited GpuFunc/CpuFunc rebalanced repeatedly on 20-21
        * point big-load swings (cpu6<->cpu7); each migration cold-starts
        * caches on the render path. Limited rebalance now needs >25
        * points; movable promote keeps the 15-point gate. */
       TDYN_REBALANCE_BY = 25 };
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
		if (big_load[hot_all] - big_load[cool_all] > TDYN_REBALANCE_BY)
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
