/*
 * The frame-rate rules, one copy for the display (runtime/gfx/display.c), the in-game menu (overlay.cpp) and the
 * launcher (launcher/hub.cpp). Header-only C, no state.
 *
 * - The rates a game allows: its pack's RUN_ENV `RECOMP_FRAME_RATES` (e.g. "30,45,60,120"; commas or spaces). Absent or
 *   empty: 30 and 60, what every game offered before the list existed. 30 -- the Vita's own -- is always allowed.
 *   45 (Senran v90, Native 45): no vblank grid has a 22.222 ms edge, so the guest swap interval opens like 60's
 *   (pack hook) and display.c paces SetFrameBuf on an absolute 22.222 ms host grid instead; the vblank grid stays
 *   60 Hz, delta60 (elapsed-time) reads ~1.333, and frame_dt hands the hooks a fixed 1/45 s (the 1-or-2-edge
 *   alternation would jitter dt between 1/60 and 1/30).
 *   90 (Senran vc217, Native 90 experimental) is the same shape one step up: swap interval opens, display.c paces
 *   SetFrameBuf on an absolute 11.111 ms host grid, delta60 reads ~0.667 and frame_dt is a fixed 1/90 s. The
 *   vblank grid itself runs at 90 Hz (2026-12-23, log T820 vc242: with the grid left at 60 Hz the guest stayed
 *   locked at exactly 60.0 unique fps -- edges 1.00/frame, delta60 mean 1.00 -- while 120, whose grid follows
 *   the rate, reached guest_unique 110.9; the setbuf/vblank-multi waits were already non-blocking at 90 and the
 *   pace numerator already read 90f, so the remaining 60 Hz edge waits -- controller/touch Read sampling and
 *   WaitVblankStart single/CB -- were the cap). 120 (vc217 experimental for Senran) uses the 120 Hz vblank grid
 *   below, delta60 ~0.5, dt from
 *   grid edges (1/120..1/30). A panel below the rate still caps the unique frames actually displayed (mailbox keeps
 *   the newest submitted); the guest/input sampling really runs at 90/120, the screen cannot show more than its Hz.
 * - The rate a game runs at: the highest allowed rate at or below the `frame_rate` setting (a shared 120 in a game
 *   that allows 30 and 60 runs at 60; a 60 in a game that allows only 30 runs at 30).
 * - 60 and 120 cap the swap interval a game asks WaitSetFrameBufMulti for at one vblank; at 120 the display's vblank
 *   grid runs at 120 Hz (its period 8333 us instead of the hardware's 16667), so a game that presents every vblank
 *   presents 120 times a second. Everything that counts vblanks then counts twice as many: a game timing itself in
 *   vblanks or fixed per-frame steps runs fast unless its pack hooks those steps -- why the rate is per game.
 * - The rates at which a game runs faster than normal (its simulation steps once a presented frame): its pack's RUN_ENV
 *   `RECOMP_FRAME_RATES_FAST` (e.g. "60,120"). The menu and the launcher keep offering them, with a hint (owner
 *   2026-11-18, LittleBigPlanet). Only 60 and 120 count, and only rates the game allows; absent: none.
 * - A frame's time for those hooks (hooks.c frame_dt): the vblanks it took over the grid's rate, from one edge up to a
 *   30 fps frame (1/120 .. 1/30 s at 120, 1/60 .. 1/30 s otherwise).
 */
#ifndef FRAME_RATES_H
#define FRAME_RATES_H
#include <stdint.h>

enum { FR_30 = 1, FR_45 = 8, FR_60 = 2, FR_90 = 16, FR_120 = 4 };   /* FR_45 v90, FR_90 vc217: new bits, old values keep their meaning */

static inline int fr_bit(int rate) { return rate >= 120 ? FR_120 : rate >= 90 ? FR_90 : rate >= 60 ? FR_60 : rate >= 45 ? FR_45 : FR_30; }
static inline int fr_rate(int bit) { return bit == FR_120 ? 120 : bit == FR_90 ? 90 : bit == FR_60 ? 60 : bit == FR_45 ? 45 : 30; }

/* the allowed rates as a mask of FR_*: the numbers 30, 45, 60, 90 and 120 in the list; anything else is ignored */
static inline int fr_allowed(const char *list) {
	if (!list) return FR_30 | FR_60;
	int m = 0, any = 0;
	for (const char *p = list; *p; ) {
		while (*p == ',' || *p == ' ' || *p == '\t') p++;
		if (!*p) break;
		long v = 0; int digits = 0;
		while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; digits++; }
		if (digits) { any = 1; if (v == 30) m |= FR_30; else if (v == 45) m |= FR_45; else if (v == 60) m |= FR_60; else if (v == 90) m |= FR_90; else if (v == 120) m |= FR_120; }
		while (*p && *p != ',' && *p != ' ' && *p != '\t') p++;
	}
	if (!any) return FR_30 | FR_60;
	return m | FR_30;
}
/* the rate a game runs at for a `frame_rate` setting */
static inline int fr_effective(int setting, int allowed) {   /* the highest allowed rate at or below the setting */
	if (setting >= 120 && (allowed & FR_120)) return 120;
	if (setting >= 90 && (allowed & FR_90)) return 90;
	if (setting >= 60 && (allowed & FR_60)) return 60;
	if (setting >= 45 && (allowed & FR_45)) return 45;
	return 30;
}
/* the rates (a mask of FR_60 / FR_120) at which a game that allows `allowed` runs faster than normal: the numbers 60 and
 * 120 in `list` (RECOMP_FRAME_RATES_FAST); 30, other numbers and rates it doesn't allow are ignored; no list: none */
static inline int fr_fast(const char *list, int allowed) {
	if (!list) return 0;
	int m = 0;
	for (const char *p = list; *p; ) {
		while (*p == ',' || *p == ' ' || *p == '	') p++;
		if (!*p) break;
		long v = 0; int digits = 0;
		while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; digits++; }
		if (digits) { if (v == 60) m |= FR_60; else if (v == 120) m |= FR_120; }
		while (*p && *p != ',' && *p != ' ' && *p != '	') p++;
	}
	return m & allowed;
}
/* the frame_rate setting a game uses: in a game with fast rates only its own choice counts (a value from the shared
 * settings -- the recommended 60, another game's 120 -- would make it run fast unasked), so a shared value there gives 30;
 * `own`: the value is from the game's own settings file */
static inline int fr_setting_for(int value, int own, int fast) { return fast && !own ? 30 : value; }
/* does the game run faster than normal at `rate`? */
static inline int fr_is_fast(int rate, int fast) { return rate > 30 && (fast & fr_bit(rate)) != 0; }
/* the fast rates as words for a hint, into out (at least 12 bytes): "60", "120" or "60 and 120" (`and_word` between
 * two: the UI language's "and"); returns how many rates (0: out is "") */
static inline int fr_fast_words(int fast, const char *and_word, char *out, int cap) {
	const char *a = (fast & FR_60) ? "60" : 0, *b = (fast & FR_120) ? "120" : 0;
	int n = 0, k = 0; out[0] = 0;
	const char *parts[3]; if (a) parts[n++] = a; if (b) parts[n++] = b;
	for (int i = 0; i < n; i++) {
		const char *w = i ? and_word : "";
		if (i) { for (const char *q = " "; *q && k < cap - 1; q++) out[k++] = *q; for (const char *q = w; *q && k < cap - 1; q++) out[k++] = *q; if (k < cap - 1) out[k++] = ' '; }
		for (const char *q = parts[i]; *q && k < cap - 1; q++) out[k++] = *q;
	}
	out[k] = 0;
	return n;
}
/* the allowed rates, lowest first, into out[0..4]; returns how many (1..5) */
static inline int fr_list(int allowed, int out[5]) {
	int n = 0; out[n++] = 30;
	if (allowed & FR_45) out[n++] = 45;
	if (allowed & FR_60) out[n++] = 60;
	if (allowed & FR_90) out[n++] = 90;
	if (allowed & FR_120) out[n++] = 120;
	return n;
}
/* the vblank grid at a rate: its edges a second and their period in microseconds. 90 and 120 follow the rate
 * (above); 45 stays on the 60 Hz grid -- its frame is longer than an edge, so no edge wait caps it, and the
 * host grid paces the flip (proven at 45, unchanged). */
static inline int fr_grid_hz(int rate) { return rate >= 120 ? 120 : rate >= 90 ? 90 : 60; }
static inline uint64_t fr_grid_period_us(int rate) { return rate >= 120 ? 8333 : rate >= 90 ? 11111 : 16667; }
/* WaitSetFrameBufMulti(n)'s interval at a rate: 1..8 as asked at 30, one edge above (45 too: its 22.222 ms pacing is
 * display.c's host grid, and a 2-edge wait would hold the flip callback past it) */
static inline uint32_t fr_swap_interval(uint32_t n, int rate) { if (!n) n = 1; if (n > 8) n = 8; return n > 1 && rate >= 45 ? 1 : n; }
/* sceDisplayWaitVblankStartMulti(n): n edges -- unless the pack says the game ticks its frame with it (RECOMP_VBLANK_MULTI_SWAP=1,
 * `swap`): then it is a swap interval too, 1 edge above 30. Killzone Mercenary's missions wait Multi(2) a frame (its 30 Hz on the
 * Vita's 60 Hz display): on the 120 Hz grid that held them at 2-3 edges, 40-45 fps (KZ-120). Off by default: a game that waits
 * Multi(n) for a delay of n vblanks keeps it. */
static inline uint32_t fr_vblank_multi(uint32_t n, int rate, int swap) { if (!n) n = 1; if (n > 8) n = 8; return swap ? fr_swap_interval(n, rate) : n; }
/* a frame's time in seconds from the grid edges it took */
static inline float fr_frame_dt(uint64_t edges, int rate) {
	if (rate == 45 || rate == 90) return 1.0f / (float)rate;   /* v90/vc217: fixed dt at the host-paced rates (edges alternate on the 60 Hz grid) */
	const uint64_t hz = (uint64_t)fr_grid_hz(rate), most = hz / 30;
	return (float)(edges < 1 ? 1 : edges > most ? most : edges) / (float)hz;
}
/* ---- frame generation (Senran v90): the "framegen" setting is a multiplier x100 -- 0 off, 150 = 1.5x, 200 = 2x --
 * so the output follows the base rate: 30->45, 30->60, 45->90, 60->120 are the only valid pairs (45->67.5 and
 * 60->90 are not offered: the scheduler's alpha patterns are the 3:2 and 2:1 ones). 45->90 / 60->120 restored
 * 2026-12-22 with Native 90/120 (guest pace numerator hook; panel Hz caps unique frames displayed). The legacy
 * value 1 (v13-v89's boolean 30->60) migrates to 200 only at base 30, where it always meant that; at base 45/60
 * it was blocked by Native 60, so it stays inactive until the player explicitly picks 2x (which writes 200). */
static inline int fg_mult(int raw, int base) {   /* the stored/env value -> 0 | 150 | 200 (anything else: off) */
	if (raw == 150 || raw == 200) return raw;
	if (raw == 1) return base == 30 ? 200 : 0;
	return 0;
}
static inline int fg_valid(int base, int mult) {
	return (base == 30 && (mult == 150 || mult == 200)) || ((base == 45 || base == 60) && mult == 200);
}
static inline int fg_target(int base, int mult) { return fg_valid(base, mult) ? base * mult / 100 : 0; }   /* output fps, 0 invalid/off */
static inline uint64_t fg_base_period_us(int base) { return base > 0 ? 1000000ull / (uint64_t)base : 33333; }
static inline uint64_t fg_out_period_us(int base, int mult) { int t = fg_target(base, mult); return t ? 1000000ull / (uint64_t)t : 0; }
/* the base-interval gate: a new base frame blends only if it arrived 0.75..1.25 base periods after the previous
 * (30 fps keeps v13's exact 25..40 ms; loading, scene cuts and rate switches fall out and present plainly) */
static inline int fg_gate(uint64_t interval_us, int base) {
	if (base == 30) return interval_us >= 25000 && interval_us <= 40000;
	uint64_t p = fg_base_period_us(base);
	return interval_us >= p * 3 / 4 && interval_us <= p * 5 / 4;
}
#endif
