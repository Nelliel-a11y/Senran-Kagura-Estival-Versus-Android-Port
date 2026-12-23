/*
 * frame_rates_test.c -- runtime/ui/frame_rates.h, the frame-rate rules the display, the in-game menu and the launcher
 * share: the pack's allowed rates (RECOMP_FRAME_RATES), the rate a setting gives, the vblank grid at 120, the swap
 * interval and a frame's time for the frame-time hooks.
 *
 * -DFRAME_RATES_LEGACY builds the same checks against the rules display.c had before the header (transcribed: a 30/60
 * switch, `frame_rate >= 60`; a fixed 16667 us grid; no allowed list) -- the fail-before.
 *
 *   cc -O1 -Wall -I ../ui frame_rates_test.c -o /tmp/frame_rates_test && /tmp/frame_rates_test
 *   cc -O1 -Wall -I ../ui -DFRAME_RATES_LEGACY frame_rates_test.c -o /tmp/frame_rates_legacy && /tmp/frame_rates_legacy
 */
#include <stdio.h>
#include <math.h>
#include <stdint.h>

#ifndef FRAME_RATES_LEGACY
#include "frame_rates.h"
#else
enum { FR_30 = 1, FR_60 = 2, FR_120 = 4 };
static int fr_allowed(const char *list) { (void)list; return FR_30 | FR_60; }
static int fr_effective(int setting, int allowed) { (void)allowed; return setting >= 60 ? 60 : 30; }
static int fr_list(int allowed, int out[3]) { (void)allowed; out[0] = 30; out[1] = 60; return 2; }
static int fr_grid_hz(int rate) { (void)rate; return 60; }
static uint64_t fr_grid_period_us(int rate) { (void)rate; return 16667; }
static uint32_t fr_swap_interval(uint32_t n, int rate) { if (!n) n = 1; if (n > 8) n = 8; return n > 1 && rate >= 60 ? 1 : n; }
static float fr_frame_dt(uint64_t e, int rate) { (void)rate; return (float)(e < 1 ? 1 : e > 2 ? 2 : e) / 60.0f; }
static uint32_t fr_vblank_multi(uint32_t n, int rate, int swap) { (void)rate; (void)swap; return n ? (n > 8 ? 8 : n) : 1; }   /* display.c: Multi(n) always n edges */
#endif

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static int near(float a, float b) { return fabsf(a - b) < 1e-6f; }

int main(void) {
	/* the allowed list */
	CHECK(fr_allowed(NULL) == (FR_30 | FR_60));                  /* no list: what every game had */
	CHECK(fr_allowed("") == (FR_30 | FR_60));
	CHECK(fr_allowed("30,60,120") == (FR_30 | FR_60 | FR_120));
	CHECK(fr_allowed("30 120") == (FR_30 | FR_120));             /* spaces, and 60 left out */
	CHECK(fr_allowed("30") == FR_30);                            /* a game that stays at its own rate */
	CHECK(fr_allowed("60") == (FR_30 | FR_60));                  /* 30 is always allowed */
	CHECK(fr_allowed("30,144") == FR_30);                        /* unknown rates ignored (90 is known since vc217) */
	/* the rate a setting gives */
	const int all = FR_30 | FR_60 | FR_120, def = FR_30 | FR_60;
	CHECK(fr_effective(30, all) == 30);
	CHECK(fr_effective(60, all) == 60);
	CHECK(fr_effective(120, all) == 120);
	CHECK(fr_effective(120, def) == 60);                         /* the shared 120 in a game without it */
	CHECK(fr_effective(60, FR_30) == 30);
	CHECK(fr_effective(120, FR_30 | FR_120) == 120);
	CHECK(fr_effective(60, FR_30 | FR_120) == 30);               /* never above the setting */
	/* what the menus list */
	{ int l[5] = {0}; CHECK(fr_list(all, l) == 3 && l[0] == 30 && l[1] == 60 && l[2] == 120); }
	{ int l[5] = {0}; CHECK(fr_list(FR_30, l) == 1 && l[0] == 30); }
	{ int l[5] = {0}; CHECK(fr_list(def, l) == 2 && l[1] == 60); }
	/* the vblank grid */
	CHECK(fr_grid_period_us(30) == 16667 && fr_grid_period_us(60) == 16667);
	CHECK(fr_grid_period_us(120) == 8333);
	CHECK(fr_grid_hz(120) == 120 && fr_grid_hz(60) == 60);
	/* the swap interval */
	CHECK(fr_swap_interval(2, 30) == 2 && fr_swap_interval(0, 30) == 1 && fr_swap_interval(12, 30) == 8);
	CHECK(fr_swap_interval(2, 60) == 1 && fr_swap_interval(2, 120) == 1 && fr_swap_interval(1, 120) == 1);
	/* WaitVblankStartMulti(n): n edges, or with the pack's RECOMP_VBLANK_MULTI_SWAP=1 a swap interval (KZ-120) */
	CHECK(fr_vblank_multi(2, 120, 0) == 2 && fr_vblank_multi(0, 120, 0) == 1 && fr_vblank_multi(12, 60, 0) == 8);
	CHECK(fr_vblank_multi(2, 120, 1) == 1 && fr_vblank_multi(2, 60, 1) == 1 && fr_vblank_multi(3, 120, 1) == 1);
	CHECK(fr_vblank_multi(2, 30, 1) == 2 && fr_vblank_multi(0, 30, 1) == 1);   /* at 30 the game's own interval */
	CHECK((int)(1000000 / (fr_grid_period_us(120) * fr_vblank_multi(2, 120, 1))) == 120);   /* Killzone's Multi(2) tick at 120 */
	/* a frame's time */
	CHECK(near(fr_frame_dt(1, 60), 1.0f / 60) && near(fr_frame_dt(2, 60), 1.0f / 30) && near(fr_frame_dt(5, 60), 1.0f / 30));
	CHECK(near(fr_frame_dt(1, 120), 1.0f / 120));
	CHECK(near(fr_frame_dt(2, 120), 1.0f / 60));
	CHECK(near(fr_frame_dt(4, 120), 1.0f / 30) && near(fr_frame_dt(9, 120), 1.0f / 30) && near(fr_frame_dt(0, 120), 1.0f / 120));
	/* presents a second for a game that asks one vblank a frame and makes every edge: the grid's rate */
	CHECK((int)(1000000 / (fr_grid_period_us(fr_effective(120, all)) * fr_swap_interval(1, 120))) == 120);
	CHECK((int)(1000000 / (fr_grid_period_us(fr_effective(60, all)) * fr_swap_interval(2, 60))) == 59);   /* 16667 us: 59.9988 */
#ifndef FRAME_RATES_LEGACY
	/* Senran v90 Native 45 */
	CHECK(fr_allowed("30,45,60") == (FR_30 | FR_45 | FR_60));
	CHECK(fr_effective(45, FR_30 | FR_45 | FR_60) == 45);
	CHECK(fr_effective(45, def) == 30);                          /* 45 not allowed: never above the setting */
	CHECK(fr_effective(60, FR_30 | FR_45) == 45);                /* highest allowed at or below */
	CHECK(fr_effective(50, FR_30 | FR_45 | FR_60) == 45);
	CHECK(fr_bit(45) == FR_45 && fr_rate(FR_45) == 45);
	{ int l[5] = {0}; CHECK(fr_list(FR_30 | FR_45 | FR_60, l) == 3 && l[0] == 30 && l[1] == 45 && l[2] == 60); }
	CHECK(fr_grid_hz(45) == 60 && fr_grid_period_us(45) == 16667);   /* the grid stays 60 Hz; pacing is the host grid */
	CHECK(fr_swap_interval(2, 45) == 1 && fr_vblank_multi(2, 45, 1) == 1);
	CHECK(near(fr_frame_dt(1, 45), 1.0f / 45) && near(fr_frame_dt(2, 45), 1.0f / 45));   /* dt45 fixed, no 1/2-edge jitter */
	/* Senran v90 framegen matrix + migration */
	CHECK(fg_valid(30, 150) && fg_valid(30, 200) && fg_valid(45, 200) && fg_valid(60, 200));   /* 45->90, 60->120 restored */
	CHECK(!fg_valid(45, 150) && !fg_valid(60, 150) && !fg_valid(90, 200) && !fg_valid(120, 200) && !fg_valid(30, 0) && !fg_valid(30, 100));
	CHECK(fg_target(30, 150) == 45 && fg_target(30, 200) == 60 && fg_target(45, 200) == 90 && fg_target(60, 200) == 120);
	CHECK(fg_target(45, 150) == 0 && fg_target(60, 150) == 0 && fg_target(90, 200) == 0 && fg_target(120, 200) == 0);
	CHECK(fg_mult(1, 30) == 200);                                /* legacy boolean at base 30: was 30->60 */
	CHECK(fg_mult(1, 45) == 0 && fg_mult(1, 60) == 0);           /* legacy at Native 45/60 was blocked: stays off */
	CHECK(fg_mult(150, 30) == 150 && fg_mult(200, 60) == 200 && fg_mult(0, 30) == 0 && fg_mult(2, 30) == 0 && fg_mult(-1, 30) == 0);
	CHECK(fg_out_period_us(30, 150) == 22222 && fg_out_period_us(30, 200) == 16666);
	CHECK(fg_out_period_us(45, 200) == 11111 && fg_out_period_us(60, 200) == 8333);   /* 90/120 output periods */
	CHECK(fg_gate(33333, 30) && fg_gate(25000, 30) && fg_gate(40000, 30) && !fg_gate(24999, 30) && !fg_gate(40001, 30));
	CHECK(fg_gate(22222, 45) && !fg_gate(16000, 45) && !fg_gate(29000, 45));
	CHECK(fg_gate(16667, 60) && !fg_gate(12000, 60) && !fg_gate(22000, 60));
	/* Senran Native 90/120 experimental restored 2026-12-22: pack list
	 * 30,45,60,90,120 (guest pace numerator hook lifts the ~60 guest cap;
	 * label ids distinct per rate in overlay.cpp). */
	{ const int senran = fr_allowed("30,45,60,90,120");
	  CHECK(senran == (FR_30 | FR_45 | FR_60 | FR_90 | FR_120));
	  CHECK(fr_effective(30, senran) == 30 && fr_effective(45, senran) == 45 && fr_effective(60, senran) == 60);
	  CHECK(fr_effective(90, senran) == 90 && fr_effective(120, senran) == 120);
	  int l[5] = {0}; CHECK(fr_list(senran, l) == 5 && l[0] == 30 && l[1] == 45 && l[2] == 60 && l[3] == 90 && l[4] == 120); }
	CHECK(fr_bit(90) == FR_90 && fr_rate(FR_90) == 90 && fr_bit(120) == FR_120);
	CHECK(fr_grid_hz(90) == 90 && fr_grid_period_us(90) == 11111);   /* 90: grid follows the rate (2026-12-23: a 60 Hz grid locked the guest at 60.0 unique fps, vc242 T820 log; read/single-vblank waits pace on edges) */
	CHECK((int)(1000000 / (fr_grid_period_us(90) * fr_swap_interval(1, 90))) == 90);   /* one edge a frame at 90: 90 presents/s, not 60 */
	CHECK((int)(1000000 / (fr_grid_period_us(90) * fr_vblank_multi(2, 90, 1))) == 90);   /* Multi(2) swap tick at 90 */
	CHECK(fr_grid_hz(120) == 120 && fr_grid_period_us(120) == 8333);
	CHECK(fr_swap_interval(2, 90) == 1 && fr_vblank_multi(2, 90, 1) == 1 && fr_swap_interval(2, 120) == 1);
	CHECK(near(fr_frame_dt(1, 90), 1.0f / 90) && near(fr_frame_dt(2, 90), 1.0f / 90));   /* dt90 fixed */
	CHECK(1000000 / 90 == 11111 && 1000000 / 120 == 8333);           /* host pace / present pace periods */
	CHECK(fg_valid(45, 200) && fg_valid(60, 200) && !fg_valid(90, 200) && !fg_valid(120, 200)); /* framegen 45->90/60->120, bukan di atas 60 */
#endif
	printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
