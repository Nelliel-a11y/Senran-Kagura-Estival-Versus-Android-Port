/* timing_gate.h: fence stats and the perflog CSV must not enable per-draw timers.
 * cc -O1 -g -Wall -Wextra -I ../gfx timing_gate_test.c -o timing_gate_test */
#include <stdio.h>
#include "timing_gate.h"

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static uint64_t stub_now_us(void)
{
    static uint64_t t = 1000000;
    return t += 1234;
}

int main(void)
{
    int off = -1;

    /* The bug: RECOMP_GPU_FENCE_STATS=1 in the launch env (and even =0)
     * used to turn on every per-draw timer through timing_on(). The gate
     * takes no fence input at all; with nothing else asking, timers stay
     * off while fence marks themselves remain enabled by their own env. */
    CHECK(recomp_fence_stats_env_on("1") == 1);
    CHECK(recomp_timing_base_on(0, 0, 0, 0, 0, &off) == 0 && off == 0);
    CHECK(recomp_timing_on(0, off, 0) == 0);
    CHECK(recomp_fence_stats_env_on("0") == 0);
    CHECK(recomp_fence_stats_env_on("") == 0);
    CHECK(recomp_fence_stats_env_on(0) == 0);
    CHECK(recomp_fence_stats_env_on("2") == 1);

    /* Fence timestamps are real (non-zero, advancing) even with timers off,
     * so the HUD GPU row and fence log keep working. */
    uint64_t a = recomp_fence_now_us(stub_now_us);
    uint64_t b = recomp_fence_now_us(stub_now_us);
    CHECK(a != 0 && b > a);

    /* Explicit timer forcing still works both ways. */
    CHECK(recomp_timing_base_on("1", 0, 0, 0, 0, &off) == 1 && off == 0);
    CHECK(recomp_timing_base_on("0", "1", "16", 1, 1, &off) == 0 && off == 1);
    CHECK(recomp_timing_on(0, off, 1) == 0); /* =0 also beats the overlay */

    /* Each diagnostic that reads the timers still turns them on. */
    CHECK(recomp_timing_base_on(0, "1", 0, 0, 0, &off) == 1 && off == 0);
    CHECK(recomp_timing_base_on(0, 0, "16", 0, 0, &off) == 1);
    CHECK(recomp_timing_base_on(0, 0, "0", 0, 0, &off) == 0);
    CHECK(recomp_timing_base_on(0, 0, 0, 1, 0, &off) == 1); /* diag_hitch */
    CHECK(recomp_timing_base_on(0, 0, 0, 0, 1, &off) == 1); /* record-stats/census */

    /* Perflog alone: metrics_timers_wanted() is 0 (only overlay level 2 asks),
     * so a Kirim-log CSV session keeps timers off and its build/wait/step
     * columns read -1. The gate never receives a perflog input at all. */
    CHECK(recomp_timing_on(0, 0, 0) == 0);
    /* Full overlay level 2: dynamic on, unless forced off above. */
    CHECK(recomp_timing_on(0, 0, 1) == 1);
    CHECK(recomp_timing_on(1, 0, 0) == 1);
    /* RECOMP_GPU_TIMERS=1 base-on beats overlay-off; =0 beats overlay-on. */
    CHECK(recomp_timing_base_on("1", 0, 0, 0, 0, &off) == 1 && recomp_timing_on(1, off, 0) == 1);
    CHECK(recomp_timing_base_on("0", 0, 0, 0, 0, &off) == 0 && recomp_timing_on(0, off, 1) == 0);

    printf("timing_gate_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
