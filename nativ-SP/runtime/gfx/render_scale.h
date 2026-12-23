/* Main resolution encoding: QUARTER units (1x = 4, 1.5x = 6, 2x = 8,
 * 2.5x = 10, 3x = 12, 4x = 16, 5x = 20, 6x = 24; boosted target 8x = 32).
 * Main resolution below 1x was removed; Render 3D sub-1x is separate.
 * Replaces the old half units (1x = 2), which could not name 0.75x.
 * Every consumer audited 2026-12-20: gfx_gpu.c (rscale/rscale_x/scene_sx/sy,
 * Target/Tex/DepthEntry sx/sy, batch gsx/gsy, snap word 3, bias, vis div,
 * px accounting, FSR, depth preload), target_scale.h, sub3d.h,
 * shadow_ident.h, usse_spirv.c (snap_fetch + LDST target), view shaders
 * (GLSL + MSL twin), overlay.cpp/window.c (>= 2x gates, labels, steps).
 * Re-audited 2026-12-21 for 1x..6x: allocation-failure step-down
 * (rscale_step_down below, gfx_gpu.c rscale_alloc_failed), Hor+ caps,
 * present/post frame-sized textures, framegen blend texture.
 * Pure functions: runtime/tests/render_scale_test.c.
 * Old scales are bit-identical: scaled_dim(v, 2*s2) here equals the old
 * (v*s2 + 1) / 2, and scaled_coord likewise (numerator and denominator
 * both double). */
#ifndef RENDER_SCALE_H
#define RENDER_SCALE_H
#include <stdint.h>

enum { RSCALE_Q_05 = 2, RSCALE_Q_075 = 3, RSCALE_Q_1 = 4, RSCALE_Q_2 = 8,
       RSCALE_Q_MAX = 24, RSCALE_Q_TARGET_MAX = 32 };   /* 6x main, 8x boosted target */

static inline float rscale_f(int q) { return q * 0.25f; }
/* round(v * q/4); v = 0 -> 0. 960x544 -> 480x272 at q=2, 720x408 at q=3.
 * 64-bit product: at 6x (q=24) and the 8x Hor+/boost cap (q=32) a
 * 960x544 frame is 5760x3264 / 7680x3264, and even a 4096-wide guest
 * target cannot overflow before the GPU rejects the dimension. */
static inline uint32_t rscale_dim(uint32_t v, int q) {
	return (uint32_t)(((uint64_t)v * (uint32_t)(q > 0 ? q : 0) + 2) / 4);
}
/* a guest coordinate's texel, same rounding (scissor/fetch endpoints tile) */
static inline int rscale_coord(int v, int q) {
	return (int)(((int64_t)v * q + (v >= 0 ? 2 : -2)) / 4);
}
/* A written scale to quarter units, clamped 1x..6x. Saved/env 0.5x or
 * 0.75x migrates safely to 1x; only the separate Render 3D layer is sub-1x.
 * NaN / negative / zero read as 1x and +inf / huge as 6x: the clamp runs
 * BEFORE the float->int cast, so a corrupt saved value is never UB. */
static inline int rscale_quantize(float f) {
	if (!(f >= 1.0f)) return RSCALE_Q_1;          /* <1x, 0, negative, NaN */
	if (f >= 6.0f) return RSCALE_Q_MAX;           /* 6x and up, +inf */
	int n = (int)(f * 4.0f + 0.5f);
	return n < RSCALE_Q_1 ? RSCALE_Q_1 : n > RSCALE_Q_MAX ? RSCALE_Q_MAX : n;
}
/* the picks, in order: 1, 1.5, 2, 2.5, 3, 4, 5, 6 */
static inline const int *rscale_steps(int *n) {
	static const int steps[] = { 4, 6, 8, 10, 12, 16, 20, 24 };
	if (n) *n = (int)(sizeof steps / sizeof steps[0]);
	return steps;
}
/* F2 cycle: next pick above cur, wrapping to 1x */
static inline int rscale_next(int cur) {
	int n; const int *s = rscale_steps(&n);
	for (int i = 0; i < n; i++) if (s[i] > cur) return s[i];
	return s[0];
}
/* Allocation-failure fallback for a manual >2x pick: the next pick DOWN
 * (6 -> 5 -> 4 -> 3 -> 2.5 -> 2), never below 2x (Maksimal's proven
 * ceiling; at/below 2x a failure is not a resolution problem and the
 * existing software/no-depth guards own it). A non-pick env value steps
 * to the largest pick under it, still floored at 2x. */
static inline int rscale_step_down(int cur) {
	if (cur <= RSCALE_Q_2) return cur;
	int n; const int *s = rscale_steps(&n);
	int down = RSCALE_Q_2;
	for (int i = 0; i < n; i++) if (s[i] < cur && s[i] > down) down = s[i];
	return down;
}
/* horizontal scale for a widened aspect (Hor+): stock rounds rscale*k up
 * to the quarter (within 3% kept), the anamorphic cap (xcap, default)
 * never raises the width past the chosen scale -- at 0.5x/0.75x Hor+ the
 * target stays 480x272 / 720x408, the same pixels as Asli, no crop and
 * no squash (present widens the rect, the camera widens the view).
 * A narrower-than-native ratio keeps the x >= n floor (16:10/3:2).
 * Without the cap the width is still bounded by the 8x target cap
 * (7680 texels for a 960-wide frame at 6x), whatever k says; a NaN or
 * non-positive k is native aspect, never a wild cast. */
static inline int rscale_want_x(int n, float k, int xcap) {
	if (n < 1) n = RSCALE_Q_1;
	if (!(k > 0.0f)) k = 1.0f;                    /* 0, negative, NaN */
	if (k > 4.0f) k = 4.0f;                       /* window.c clamps k to 2.5 already */
	float xf = rscale_f(n) * k;
	int x = (int)(xf * 4.0f);
	if (rscale_f(x) < xf * 0.97f) x++;
	if (xcap && x > n) x = n;
	return x < n ? n : x > RSCALE_Q_TARGET_MAX ? (RSCALE_Q_TARGET_MAX > n ? RSCALE_Q_TARGET_MAX : n) : x;
}
#endif
