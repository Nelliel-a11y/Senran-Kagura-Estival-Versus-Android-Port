/* Senran vc215 2-big Mode performa duty decision (pure, testable).
 * Evidence (vc215 G85/T612 logs): duty median 5% on both big cores while
 * big_freq_ratio median was 1.00 (>=0.99 in 57% G85 / 71% T612 perf42
 * samples) -- the old <4-big table never goes below 50 permille, so the
 * busy threads kept spinning on the two cores the frame chain saturates
 * even when the real load already held the clock at maximum. On exactly
 * 2 big cores the duty now stops after the ratio stays >=0.98 for 3
 * consecutive 1 Hz supervisor ticks, and the old table resumes the first
 * tick the ratio falls below 0.95 (or becomes unreadable), so a sagging
 * clock re-arms the duty within a second. Between 0.95 and 0.98 the
 * current state holds (no flap). >=4 big cores (T820 perf46 table) and
 * the heat/pause guards never consult this. Kill switch
 * RECOMP_PERF_DUTY0_2BIG=0 in waitstats.c restores the old table. */
#ifndef PERF_DUTY_H
#define PERF_DUTY_H
typedef struct { int hi_streak; int duty0; long duty0_ticks; } PerfDuty2Big;
/* ratio_x1000: big_freq_ratio * 1000, -1 unreadable. Returns the duty
 * permille to apply this tick. */
static inline int perf_duty_2big_step(PerfDuty2Big *st, int ratio_x1000,
                                      int table_permille, int enabled) {
	if (!enabled) { st->hi_streak = 0; st->duty0 = 0; return table_permille; }
	if (ratio_x1000 >= 980) {
		if (++st->hi_streak >= 3) st->duty0 = 1;
	} else if (ratio_x1000 < 950) {   /* includes unreadable (-1) */
		st->hi_streak = 0; st->duty0 = 0;
	} else {
		st->hi_streak = 0;   /* 0.95..0.98: hold state, no flap */
	}
	if (st->duty0) { st->duty0_ticks++; return 0; }
	return table_permille;
}
/* vc216 (Claude patch): no perf busy thread below 4 big cores -- on
 * 2-big phones the duty spin sits on the same cores as the frame
 * chain (Nelliel T612 test: Mode performa Mati more stable). Unknown
 * topology falls back to perf_busy_n=2 in waitstats.c, so it is off
 * there too (safe direction). >=4 big (T820 perf46) unchanged.
 * RECOMP_PERF_BUSY_2BIG=1 restores the busy threads for A/B. */
static inline int perf_busy_allowed(int freq_test, int nbig, int restore_env) {
	if (!freq_test) return 0;
	return nbig >= 4 || restore_env;
}
#endif
