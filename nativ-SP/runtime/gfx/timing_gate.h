/* timing_gate.h -- which diagnostics may turn on gfx_gpu.c's per-draw CPU timers.
 *
 * RECOMP_GPU_FENCE_STATS is deliberately NOT an input here. Fence marks need
 * their own submit/done/report timestamps (recomp_fence_now_us below), but
 * they must not make every draw pay ~20 clock reads for t_* accumulators
 * nobody is reading. The Android launch sets RECOMP_GPU_FENCE_STATS=1 for the
 * HUD GPU row / fence log; before this gate existed, timing_on() treated the
 * mere presence of that env as a reason to run all per-draw timers, and
 * RECOMP_GPU_FENCE_STATS=0 did not turn them off either.
 *
 * Preserved semantics:
 * - RECOMP_GPU_TIMERS=1 forces timers on; =0 forces them off, including the
 *   metrics overlay's dynamic request.
 * - Without RECOMP_GPU_TIMERS, RECOMP_GPU_STATS (presence, as before),
 *   RECOMP_HITCH_LOG>0, diag_hitch, or record-stats (explicit
 *   RECOMP_RECORD_STATS, Diagnostik, or the rame census that enables it)
 *   turn timers on. Record-stats is included because its record/issue split
 *   is measured with the same us_now() clock; dropping it would silently
 *   zero the census/diagnostic record line.
 * - metrics_timers_wanted() (the full overlay, level 2, only) may turn
 *   timers on dynamically unless RECOMP_GPU_TIMERS=0 forced them off. The
 *   perflog CSV is deliberately NOT an input either: Kirim log needs the CSV,
 *   and a CSV session must not pay ~20 clock reads a draw for step columns
 *   nobody asked to collect (they read -1, not collected, instead). The cheap
 *   accounting the CSV does need -- sampler, lock/window/acquire waits,
 *   build/upload/skip counts -- stays behind metrics_costs_wanted().
 */
#ifndef RECOMP_TIMING_GATE_H
#define RECOMP_TIMING_GATE_H

#include <stdint.h>
#include <stdlib.h>

static inline int recomp_timing_base_on(const char *timers_env,
                                        const char *stats_env,
                                        const char *hitch_env,
                                        int diag_hitch,
                                        int record_stats,
                                        int *forced_off)
{
    if (forced_off)
        *forced_off = timers_env && *timers_env && atoi(timers_env) == 0;
    if (timers_env && *timers_env)
        return atoi(timers_env) != 0;
    return stats_env != 0 ||
           (hitch_env && *hitch_env && atoi(hitch_env) > 0) ||
           diag_hitch != 0 ||
           record_stats != 0;
}

/* overlay_timers_wanted is metrics_timers_wanted(): full overlay level 2
 * only. Perflog-on and fence-stats-on are not passed here at all. */
static inline int recomp_timing_on(int base_on, int forced_off,
                                   int overlay_timers_wanted)
{
    return base_on || (!forced_off && overlay_timers_wanted);
}

/* Fence marks themselves: =0 (or empty/absent) kills marks outright; any
 * other value enables them subject to the HUD GPU row wanting them. This is
 * separate from the per-draw timer gate above. */
static inline int recomp_fence_stats_env_on(const char *fence_env)
{
    return fence_env && *fence_env && *fence_env != '0';
}

/* Fence submit/done/report stamps always read the real monotonic clock,
 * even when per-draw timers are off. Passing plat_now_us keeps this header
 * free of platform includes and lets the unit test stub the clock. */
static inline uint64_t recomp_fence_now_us(uint64_t (*now_us)(void))
{
    return now_us();
}

#endif
