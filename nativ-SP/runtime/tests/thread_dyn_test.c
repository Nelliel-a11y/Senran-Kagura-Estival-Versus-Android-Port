/* thread_dyn_test.c: v109 dynamic placement hysteresis (pure logic). */
#include <stdio.h>
#include "../core/thread_dyn.h"
#include "../debug/perf_duty.h"
static int checks, fails;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
int main(void) {
	ThreadDynState d = {0, 0};
	for (int i = 0; i < 10; i++) CHECK(!thread_dyn_should_move(&d, 10, i * 2));
	CHECK(!thread_dyn_should_move(&d, 55, 100));
	CHECK(!thread_dyn_should_move(&d, 55, 102));
	CHECK(thread_dyn_should_move(&d, 55, 104));
	/* cooldown 10 s: streak rebuilds but move blocked until 114 */
	CHECK(!thread_dyn_should_move(&d, 55, 106));
	CHECK(!thread_dyn_should_move(&d, 55, 108));
	CHECK(!thread_dyn_should_move(&d, 55, 110));   /* streak 3 but cooldown */
	CHECK(!thread_dyn_should_move(&d, 55, 112));
	CHECK(thread_dyn_should_move(&d, 55, 114));
	/* balanced sample resets streak */
	ThreadDynState e = {0, 0};
	CHECK(!thread_dyn_should_move(&e, 60, 0));
	CHECK(!thread_dyn_should_move(&e, 60, 2));
	CHECK(!thread_dyn_should_move(&e, 5, 4));
	CHECK(!thread_dyn_should_move(&e, 60, 6));
	CHECK(!thread_dyn_should_move(&e, 60, 8));
	CHECK(thread_dyn_should_move(&e, 60, 10));
	/* exactly 25 does not move */
	ThreadDynState f = {0, 0};
	for (int i = 0; i < 5; i++) CHECK(!thread_dyn_should_move(&f, 25, i * 2));
	int loads[8] = {10, 99, 80, 30, 99, 55, 90, 42};
	CHECK(thread_dyn_coolest(loads, 8) == 0);
	int loads2[4] = {70, 20, 65, 20};
	CHECK(thread_dyn_coolest(loads2, 4) == 1);
	/* v112 audio priority decision: Dynamic -16, audio-stabil -5, others untouched */
	CHECK(thread_dyn_audio_nice(3) == -16);
	CHECK(thread_dyn_audio_nice(2) == -5);
	CHECK(thread_dyn_audio_nice(0) == 0 && thread_dyn_audio_nice(1) == 0);
	/* vc203 job fibers: named Deploy/Load/ADV only, exactly 2 big only */
	CHECK(thread_dyn_fiber_job_critical("DeployThread", 2));
	CHECK(thread_dyn_fiber_job_critical("LoadThread", 2));
	CHECK(thread_dyn_fiber_job_critical("ADV_CAST_THREAD", 2));
	CHECK(!thread_dyn_fiber_job_critical("DeployThread", 4));
	CHECK(!thread_dyn_fiber_job_critical("CThread", 2));
	CHECK(!thread_dyn_fiber_job_critical("Cast_Thread", 2));
	CHECK(!thread_dyn_fiber_job_critical(0, 2));
	CHECK(thread_dyn_job_critical("CThread", 2) && !thread_dyn_job_critical("CThread", 4));
	/* vc203 frame-chain nice: Dynamic 2-big only, CRI untouched (not listed) */
	CHECK(thread_dyn_frame_nice("aq_worker", 3, 2) == -10);
	CHECK(thread_dyn_frame_nice("window/present", 3, 2) == -10);
	CHECK(thread_dyn_frame_nice("GpuFunc", 3, 2) == -10);
	CHECK(thread_dyn_frame_nice("CpuFunc", 3, 2) == -10);
	CHECK(thread_dyn_frame_nice("SceGxmDisplayQueue", 3, 2) == -10);
	CHECK(thread_dyn_frame_nice("main", 3, 2) == -6);
	CHECK(thread_dyn_frame_nice("CThread", 3, 2) == -6);
	CHECK(thread_dyn_frame_nice("DeployThread", 3, 2) == -6);
	CHECK(thread_dyn_frame_nice("CRI Server Manager", 3, 2) == 0);
	CHECK(thread_dyn_frame_nice("CRI Atom AudioOut", 3, 2) == 0);
	CHECK(thread_dyn_frame_nice("GpuFunc", 3, 4) == 0);   /* T820 untouched */
	CHECK(thread_dyn_frame_nice("GpuFunc", 0, 2) == 0);   /* Normal untouched */
	CHECK(thread_dyn_frame_nice("GpuFunc", 2, 2) == 0);   /* audio-stabil untouched */

	/* v112 exactly 2 big cores (aq cpu7, other cpu6, window shares cpu6):
	 * busiest movable stranded on little cpu2, light threads on cpu6,
	 * CRI audio + critical protected on cpu6. Plan promotes busiest to
	 * cpu6 (never aq cpu7) and evicts only the light movable threads. */
	{
		int big[2] = {7, 6}, big_load[2] = {90, 95};
		ThreadDynThread th[6] = {
			{60, 2, 0, TDYN_MOVABLE, -1},   /* busiest, stranded on little */
			{5, 6, 1, TDYN_MOVABLE, -1},    /* light on big: evict */
			{8, 6, 1, TDYN_MOVABLE, -1},    /* light on big: evict */
			{3, 6, 1, TDYN_AUDIO, -1},      /* CRI: never evict */
			{4, 6, 1, TDYN_CRITICAL, -1},   /* window/single-core: never evict */
			{30, 6, 1, TDYN_MOVABLE, -1},   /* busy enough: stays */
		};
		ThreadDynPlan p = thread_dyn_plan(th, 6, big, big_load, 2, 7, 6, 6);
		CHECK(p.promote == 0 && p.target_cpu == 6);
		CHECK(p.nevict == 2 && p.evict[0] == 1 && p.evict[1] == 2);
		CHECK(p.pressure_pct == 95);
		/* hysteresis gates the whole 2-big plan: 3 samples + cooldown */
		ThreadDynState g = {0, 0};
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 0));
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 2));
		CHECK(thread_dyn_should_move(&g, p.pressure_pct, 4));
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 6));
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 8));
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 10));  /* cooldown */
		CHECK(thread_dyn_should_move(&g, p.pressure_pct, 14));
		/* no little cores: eviction impossible, promotion still planned */
		p = thread_dyn_plan(th, 6, big, big_load, 2, 7, 6, 0);
		CHECK(p.nevict == 0 && p.promote == 0);
		/* calm 2-big: empty plan, no pressure */
		int calm[2] = {40, 40};   /* v114: 50 is contention now (hot>45) */
		th[0].on_big = 1; th[0].cpu = 6; th[0].load_pct = 40;
		p = thread_dyn_plan(th, 6, big, calm, 2, 7, 6, 6);
		CHECK(p.promote < 0 && p.nevict == 0 && p.pressure_pct == 0);
	}
	/* v112 >=3 big: busiest on hottest eligible core moves to coolest
	 * eligible (aq cpu7 and window cpu6 both avoided when cpu5 exists) */
	{
		int big[4] = {7, 6, 5, 4}, big_load[4] = {99, 20, 85, 30};
		CHECK(thread_dyn_target_cpu(big, big_load, 4, 7, 6) == 4);
		ThreadDynThread th[3] = {
			{70, 5, 1, TDYN_MOVABLE, -1},
			{2, 5, 1, TDYN_MOVABLE, -1},
			{1, 4, 1, TDYN_AUDIO, -1},
		};
		ThreadDynPlan p = thread_dyn_plan(th, 3, big, big_load, 4, 7, 6, 4);
		CHECK(p.promote == 0 && p.target_cpu == 4);
		CHECK(p.nevict == 1 && p.evict[0] == 1);
		/* 3 big with window on the only cool core: window avoided, next used */
		int big3[3] = {7, 6, 5}, load3[3] = {99, 10, 85};
		CHECK(thread_dyn_target_cpu(big3, load3, 3, 7, 6) == 5);
		/* aq is never a target even when coolest */
		int load4[4] = {0, 90, 85, 80};
		CHECK(thread_dyn_target_cpu(big, load4, 4, 7, 6) == 4);
	}
	/* stranded busiest with room on big: promote without eviction pressure */
	{
		int big[2] = {7, 6}, big_load[2] = {80, 30};
		ThreadDynThread th[2] = { {45, 1, 0, TDYN_MOVABLE, -1}, {5, 6, 1, TDYN_MOVABLE, -1} };
		ThreadDynPlan p = thread_dyn_plan(th, 2, big, big_load, 2, 7, 6, 6);
		CHECK(p.promote == 0 && p.target_cpu == 6 && p.nevict == 0 && p.pressure_pct == 45);
		/* light stranded thread is not promoted */
		th[0].load_pct = 10;
		p = thread_dyn_plan(th, 2, big, big_load, 2, 7, 6, 6);
		CHECK(p.promote < 0 && p.pressure_pct == 0);
	}

	/* v114 G85 evidence: crowded 6 FPS, threads block waiting (not spin),
	 * so registered load on the non-aq big core sums ~55%, never >70.
	 * Old plan: pressure 0, no evict, no promote, forever. New plan must
	 * evict light movable threads off cpu7 at this contention level. */
	{
		int big[2] = {6, 7}, big_load[2] = {60, 55};   /* aq cpu6 */
		ThreadDynThread th[8] = {
			{28, 7, 1, TDYN_MOVABLE, -1},   /* busiest movable, already on target: stays */
			{3, 7, 1, TDYN_MOVABLE, -1}, {5, 7, 1, TDYN_MOVABLE, -1}, {8, 7, 1, TDYN_MOVABLE, -1},
			{2, 7, 1, TDYN_AUDIO, -1}, {12, 7, 1, TDYN_CRITICAL, -1}, {10, 7, 1, TDYN_CRITICAL, -1},
			{20, 7, 1, TDYN_MOVABLE, -1},   /* second busiest: stays (lowered below for stranded case) */
		};
		ThreadDynPlan p = thread_dyn_plan(th, 8, big, big_load, 2, 6, 7, 6);
		CHECK(p.nevict == 3 && p.evict[0] == 1 && p.evict[1] == 2 && p.evict[2] == 3);
		CHECK(p.pressure_pct > 25);
		CHECK(p.promote < 0);   /* busiest already on the only eligible core */
		/* stranded busiest at 18% (blocking-heavy) still promotes */
		th[0].on_big = 0; th[0].cpu = 2; th[0].load_pct = 18; th[7].load_pct = 10;
		int room[2] = {60, 40};
		p = thread_dyn_plan(th, 8, big, room, 2, 6, 7, 6);
		CHECK(p.promote == 0 && p.target_cpu == 7 && p.pressure_pct > 25);
		/* calm: hot 30, nobody stranded -> empty */
		int calm[2] = {30, 30}; th[0].on_big = 1; th[0].cpu = 7;
		p = thread_dyn_plan(th, 8, big, calm, 2, 6, 7, 6);
		CHECK(p.promote < 0 && p.nevict == 0 && p.pressure_pct == 0);
	}

	/* v115 G85 simulation (v114 log 19:25, Dynamic Lowest): aq cpu6
	 * alone ~8%, window 9 + GpuFunc 28 + CpuFunc 11 + display 3 + CRI
	 * audio 6 + movable piled on cpu7 (~64% registered), promote -1
	 * evict 0 for the whole session. New initial placement: GpuFunc/
	 * CpuFunc limited on the big set, movable start little, CRI on
	 * cpu7. Plan must rebalance the busiest limited thread (GpuFunc)
	 * to the cooler aq core cpu6 -- a critical move v114 could never
	 * make -- and never evict audio/critical/limited. */
	{
		int big[2] = {6, 7}, big_load[2] = {8, 64};   /* aq cpu6, window cpu7 */
		ThreadDynThread th[9] = {
			{8, 6, 1, TDYN_CRITICAL, 6},     /* aq_worker */
			{9, 7, 1, TDYN_CRITICAL, 7},     /* window/present */
			{28, 7, 1, TDYN_LIMITED, -1},    /* GpuFunc, big set, last ran cpu7 */
			{11, 7, 1, TDYN_LIMITED, -1},    /* CpuFunc, big set */
			{3, 7, 1, TDYN_CRITICAL, 7},     /* SceGxmDisplayQueue */
			{4, 7, 1, TDYN_AUDIO, 7},        /* CRI Atom AudioOut: never evict, never aq */
			{2, 7, 1, TDYN_AUDIO, 7},        /* CRI Server Manager */
			{7, 1, 0, TDYN_MOVABLE, -1},     /* CriManaDecodeThread, starts little */
			{5, 3, 0, TDYN_MOVABLE, -1},     /* main, starts little */
		};
		ThreadDynPlan p = thread_dyn_plan(th, 9, big, big_load, 2, 6, 7, 6);
		CHECK(p.rebalance == 2 && p.rebalance_cpu == 6);   /* GpuFunc -> cpu6 */
		CHECK(p.promote < 0);        /* busiest movable 7% < 15: stays little */
		CHECK(p.nevict == 0);        /* nobody movable on big; audio/critical/limited protected */
		CHECK(p.pressure_pct > 25);
		/* hysteresis: rebalance only after 3 sustained samples */
		ThreadDynState g = {0, 0};
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 0));
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 2));
		CHECK(thread_dyn_should_move(&g, p.pressure_pct, 4));
		/* after the move GpuFunc is pinned cpu6 and loads balance:
		 * no further rebalance, no flap back */
		th[2].cpu = 6; th[2].pinned_cpu = 6;
		int balanced[2] = {36, 36};
		p = thread_dyn_plan(th, 9, big, balanced, 2, 6, 7, 6);
		CHECK(p.rebalance < 0 && p.promote < 0 && p.nevict == 0 && p.pressure_pct == 0);
		/* small imbalance (<=15) never moves a limited thread */
		int slight[2] = {30, 45};
		th[2].cpu = 7; th[2].pinned_cpu = -1;
		p = thread_dyn_plan(th, 9, big, slight, 2, 6, 7, 6);
		CHECK(p.rebalance < 0);
		/* vc203 flap: 20-21 point swings moved GpuFunc cpu6<->cpu7 in
		 * the log; limited rebalance now needs >25 points */
		int flap[2] = {43, 64};
		p = thread_dyn_plan(th, 9, big, flap, 2, 6, 7, 6);
		CHECK(p.rebalance < 0);
		int flap25[2] = {39, 64};   /* exactly 25: still no move */
		p = thread_dyn_plan(th, 9, big, flap25, 2, 6, 7, 6);
		CHECK(p.rebalance < 0);
		int real[2] = {38, 64};     /* 26 points: moves */
		p = thread_dyn_plan(th, 9, big, real, 2, 6, 7, 6);
		CHECK(p.rebalance == 2 && p.rebalance_cpu == 6);
		/* already pinned to the cooler core: not a candidate */
		th[2].pinned_cpu = 6; th[3].load_pct = 5;   /* CpuFunc too light to move */
		p = thread_dyn_plan(th, 9, big, big_load, 2, 6, 7, 6);
		CHECK(p.rebalance < 0);
		/* reverse imbalance: aq core hot, GpuFunc pinned there, moves
		 * back to cpu7 -- but only through hysteresis + cooldown */
		th[2].cpu = 6; th[2].pinned_cpu = 6; th[3].load_pct = 11;
		int reverse[2] = {70, 30};
		p = thread_dyn_plan(th, 9, big, reverse, 2, 6, 7, 6);
		CHECK(p.rebalance == 2 && p.rebalance_cpu == 7);
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 6));   /* cooldown from t=4 */
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 8));
		CHECK(!thread_dyn_should_move(&g, p.pressure_pct, 10));
		CHECK(thread_dyn_should_move(&g, p.pressure_pct, 14));   /* 10 s cooldown served */
		/* busiest movable stranded >=15 promotes to non-aq cpu7 exactly,
		 * audio still never evicted even under contention */
		th[7].load_pct = 18;
		p = thread_dyn_plan(th, 9, big, big_load, 2, 6, 7, 6);
		CHECK(p.promote == 7 && p.target_cpu == 7);
		CHECK(p.nevict == 0);
		/* promoted movable that went light returns to little even as
		 * busiest movable (12/15 gap prevents promote/evict flap) */
		th[7].load_pct = 8; th[7].cpu = 7; th[7].on_big = 1; th[7].pinned_cpu = 7;
		th[8].load_pct = 3;
		p = thread_dyn_plan(th, 9, big, big_load, 2, 6, 7, 6);
		CHECK(p.nevict == 1 && p.evict[0] == 7 && p.promote < 0);
	}
	/* v115 >=4 big (T820: aq cpu7, window cpu4, GpuFunc cpu5, CpuFunc
	 * cpu6 reserved separate): busiest movable promotes to a remaining
	 * big core (never aq/window), limited threads never rebalance or
	 * evict, audio target guard holds. */
	{
		int big[4] = {7, 4, 5, 6}, big_load[4] = {60, 30, 45, 20};
		ThreadDynThread th[7] = {
			{60, 7, 1, TDYN_CRITICAL, 7},    /* aq */
			{30, 4, 1, TDYN_CRITICAL, 4},    /* window */
			{45, 5, 1, TDYN_LIMITED, 5},     /* GpuFunc own core */
			{20, 6, 1, TDYN_LIMITED, 6},     /* CpuFunc own core */
			{6, 5, 1, TDYN_AUDIO, -1},       /* CRI outside aq/window */
			{25, 2, 0, TDYN_MOVABLE, -1},    /* busiest movable, little */
			{4, 1, 0, TDYN_MOVABLE, -1},
		};
		ThreadDynPlan p = thread_dyn_plan(th, 7, big, big_load, 4, 7, 4, 4);
		CHECK(p.promote == 5 && p.target_cpu == 6);   /* coolest remaining big */
		CHECK(p.target_cpu != 7 && p.target_cpu != 4); /* audio/promote guard: not aq/window */
		CHECK(p.rebalance < 0);                        /* >=4: limited keep separate cores */
		CHECK(p.nevict == 0);                          /* audio/limited/critical protected */
		CHECK(thread_dyn_audio_nice(3) == -16);        /* CRI nice -16 in Dynamic */
		/* contention on remaining cores: only movable evicts */
		th[5].cpu = 6; th[5].on_big = 1; th[5].load_pct = 8; th[5].pinned_cpu = 6;
		int hot[4] = {60, 30, 80, 70};
		p = thread_dyn_plan(th, 7, big, hot, 4, 7, 4, 4);
		CHECK(p.nevict == 1 && p.evict[0] == 5);
		CHECK(p.rebalance < 0);
	}

	/* vc215 2-big fixes: all gated Dynamic exactly-2-big; T820 normal
	 * (mode 0, 4 big) and T612 v104 audio-stabil (mode 2) untouched */
	CHECK(thread_dyn_display_bigset("SceGxmDisplayQueue", 3, 2));
	CHECK(!thread_dyn_display_bigset("SceGxmDisplayQueue", 3, 4));
	CHECK(!thread_dyn_display_bigset("SceGxmDisplayQueue", 2, 2));   /* v104 preserved */
	CHECK(!thread_dyn_display_bigset("SceGxmDisplayQueue", 0, 2));
	CHECK(!thread_dyn_display_bigset("OS_Thread [GpuFunc]", 3, 2));
	CHECK(!thread_dyn_display_bigset(0, 3, 2));
	CHECK(!thread_dyn_limited_pin_allowed(3, 2, 0));   /* pin suppressed, big set kept */
	CHECK(thread_dyn_limited_pin_allowed(3, 2, 1));    /* RECOMP_DYN_REBALANCE=1 restores */
	CHECK(thread_dyn_limited_pin_allowed(3, 4, 0));
	CHECK(thread_dyn_limited_pin_allowed(0, 2, 0));
	CHECK(thread_dyn_helper_little_2big(3, 2));
	CHECK(!thread_dyn_helper_little_2big(3, 4));
	CHECK(!thread_dyn_helper_little_2big(2, 2));
	CHECK(!thread_dyn_helper_little_2big(0, 4));
	/* vc215 duty: ratio maxed 3 ticks -> duty 0; sag <0.95 -> table back
	 * the same tick; 0.95..0.98 holds state; unreadable -> table */
	{
		PerfDuty2Big s = {0, 0, 0};
		CHECK(perf_duty_2big_step(&s, 1000, 50, 1) == 50);
		CHECK(perf_duty_2big_step(&s, 990, 50, 1) == 50);
		CHECK(perf_duty_2big_step(&s, 980, 50, 1) == 0);   /* 3rd hi tick */
		CHECK(s.duty0 && s.duty0_ticks == 1);
		CHECK(perf_duty_2big_step(&s, 1000, 50, 1) == 0);
		CHECK(perf_duty_2big_step(&s, 960, 50, 1) == 0);   /* hold band */
		CHECK(perf_duty_2big_step(&s, 949, 100, 1) == 100); /* sag: table back */
		CHECK(!s.duty0);
		CHECK(perf_duty_2big_step(&s, 1000, 50, 1) == 50); /* streak rebuilds */
		CHECK(perf_duty_2big_step(&s, 970, 50, 1) == 50);  /* hold band resets streak */
		CHECK(perf_duty_2big_step(&s, 1000, 50, 1) == 50);
		CHECK(perf_duty_2big_step(&s, -1, 50, 1) == 50);   /* unreadable: old table */
		CHECK(perf_duty_2big_step(&s, 1000, 50, 0) == 50); /* kill switch */
		CHECK(perf_duty_2big_step(&s, 800, 200, 1) == 200);/* low ratio: full table */
	}
	/* v114 /proc stat parse: comm with spaces and parens */
	{
		int cpu = -1;
		const char *line = "1234 (OS_Thread [CpuFunc]) R 1 1 1 1 1 1 1 1 1 1 150 50 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 7 0 0";
		CHECK(thread_dyn_parse_stat(line, &cpu) == 200 && cpu == 7);
		CHECK(thread_dyn_parse_stat("garbage", &cpu) == 0);
	}
	/* vc216 Claude patch: Dynamic 2-big -> Normal; mode1/mode2 (v104)
	 * preserved; >=4 big and A/B env keep Dynamic */
	CHECK(thread_dyn_effective_mode(3, 2, 0) == 0);
	CHECK(thread_dyn_effective_mode(3, 2, 1) == 3);
	CHECK(thread_dyn_effective_mode(3, 4, 0) == 3);
	CHECK(thread_dyn_effective_mode(3, 3, 0) == 3);
	CHECK(thread_dyn_effective_mode(2, 2, 0) == 2);   /* T612 v104 preserved */
	CHECK(thread_dyn_effective_mode(1, 2, 0) == 1);   /* g80-2big preserved */
	CHECK(thread_dyn_effective_mode(0, 2, 0) == 0);
	/* vc216: perf busy off below 4 big, on >=4, A/B env restores */
	CHECK(!perf_busy_allowed(1, 2, 0));
	CHECK(!perf_busy_allowed(1, 3, 0));
	CHECK(perf_busy_allowed(1, 4, 0));
	CHECK(perf_busy_allowed(1, 2, 1));
	CHECK(!perf_busy_allowed(0, 4, 0));
	CHECK(!perf_busy_allowed(0, 2, 1));
	printf("thread_dyn: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
