/* Senran v116/v117: sub-1x 3D layer ("Render 3D 0,75x/0,5x", Lowest prototype).
 *
 * The presented scene stays 960x544 at render scale 1x, so UI/HUD/text,
 * present/post, touch mapping and Hor+ geometry are exactly v115. Only
 * contiguous runs of depth-dependent draws (the 3D world, characters and
 * depth-tested transparent effects) are diverted into a 0.75x (720x408)
 * or 0.5x (480x272) colour+depth layer seeded from the scene, then
 * delta-composited back (the proven mix_group machinery). Depth and
 * stencil live in the layer for the whole batch; the scene depth is only
 * cleared, never tested by a diverted draw.
 *
 * Classification is deliberately strict; anything doubtful makes the
 * WHOLE batch fall back to the normal scene pass (v115 behaviour), never
 * a half-diverted frame:
 *  - 3D draw: depth-writing, or depth-tested (depth_func != ALWAYS).
 *    Opaque world/characters, alpha-tested geometry, depth-only passes
 *    and transparent depth-tested effects. Stencil tests against the
 *    cleared value are allowed here; stencil writes block (the depth
 *    composites back to the scene, the stencil cannot).
 *  - UI draw: depth ALWAYS and no depth write (2D/UI/dialogue/HUD/fade/
 *    movie quad). Always drawn in the 1x scene, never diverted. A UI
 *    draw with stencil ops or a visibility query blocks the batch: it
 *    would read the scene stencil/depth, which the layer owns.
 *  - Blockers anywhere: visibility query (counts would scale), point
 *    sprites in the 3D layer (their pixel size would not scale),
 *    viewport-disabled 3D (device-pixel positions), a FRAGCOLOR copy
 *    fetch in a 3D draw (it would read the pre-composite scene), a
 *    sampler bound to the scene colour/depth in a 3D draw, blend
 *    functions the delta composite cannot reproduce (subtract/min/max),
 *    a view pass reading the scene depth, or a depth surface that is
 *    force-loaded instead of cleared (the layer cannot inherit it).
 *  - Batch gates: presented scene only, visible guest 960x544 (the
 *    stride may pad it to 1024: v117), scene scale 1x/1.5x/2x
 *    (Maksimal forces mode 0 before this), not a
 *    movie frame, the whole scene in one batch (flush at scene end, so
 *    depth never has to cross a batch boundary), enough 3D work to pay
 *    for seed+composite, and at most a few 3D runs (each run pays a
 *    full-frame seed + composite).
 *
 * Pure logic: runtime/tests/sub3d_test.c checks it without a GPU.
 */
#ifndef SUB3D_H
#define SUB3D_H
#include <stdint.h>
#include <math.h>

enum { SUB3D_OFF = 0, SUB3D_075 = 1, SUB3D_05 = 2 };
static inline int sub3d_clamp(int v) { return v < 0 ? 0 : v > 2 ? 2 : v; }
static inline float sub3d_factor(int mode) {
	switch (sub3d_clamp(mode)) {
	case SUB3D_075: return 0.75f;
	case SUB3D_05: return 0.5f;
	default: return 1.0f;
	}
}
/* layer texels for a guest dimension: 960x544 -> 720x408 / 480x272 exact */
static inline uint32_t sub3d_dim(uint32_t v, int mode) {
	uint32_t d = (uint32_t)ceilf((float)v * sub3d_factor(mode));
	return d ? d : 1;
}

typedef struct {
	int depth_write;
	uint32_t depth_func;   /* 7 = ALWAYS */
	int stencil_ops;       /* any stencil test/write that is not a no-op */
	int stencil_writes;    /* stencil ops that can write (scene stencil cannot be composited back) */
	int vis_query;
	int points;
	int viewport_disabled;
	int fetch_copy;        /* FRAGCOLOR copy event before this draw */
	int binds_scene;       /* a sampler bound to the scene colour or depth */
	int blend_bad;         /* blend func the delta composite cannot do */
	int hud;               /* hud_classify said HUD/2D */
} Sub3dDraw;

enum { SUB3D_UI = 0, SUB3D_3D = 1, SUB3D_BLOCK = 2 };
/* v117: why a draw blocks, counted in the log so the next gate after
 * the stride fix is visible instead of another silent no-op */
enum { SUB3D_B_NONE = 0, SUB3D_B_VIS, SUB3D_B_STENCIL_UI, SUB3D_B_HUD,
       SUB3D_B_STENCIL_W, SUB3D_B_POINTS, SUB3D_B_VP, SUB3D_B_FETCH,
       SUB3D_B_BINDS, SUB3D_B_BLEND, SUB3D_B_QSLOT, SUB3D_B_VIEW, SUB3D_B_N };
static inline int sub3d_block_reason(const Sub3dDraw *d) {
	const int depth_dep = d->depth_write || d->depth_func != 7;
	if (d->vis_query) return SUB3D_B_VIS;          /* counts must stay 1x */
	if (!depth_dep)                                /* UI/2D/HUD/movie */
		return d->stencil_ops ? SUB3D_B_STENCIL_UI : SUB3D_B_NONE;
	if (d->hud) return SUB3D_B_HUD;                /* classified 2D but depth-dependent: doubt */
	if (d->stencil_writes) return SUB3D_B_STENCIL_W; /* depth composites back, stencil cannot */
	if (d->points) return SUB3D_B_POINTS;
	if (d->viewport_disabled) return SUB3D_B_VP;
	if (d->fetch_copy) return SUB3D_B_FETCH;
	if (d->binds_scene) return SUB3D_B_BINDS;
	if (d->blend_bad) return SUB3D_B_BLEND;
	return SUB3D_B_NONE;
}
static inline int sub3d_classify(const Sub3dDraw *d) {
	if (sub3d_block_reason(d) != SUB3D_B_NONE) return SUB3D_BLOCK;
	return (d->depth_write || d->depth_func != 7) ? SUB3D_3D : SUB3D_UI;
}

typedef struct {
	int mode;
	int presented;         /* scene target has been presented */
	int movie;             /* movie/cutscene frame: native ratio, untouched */
	uint32_t gw, gh;       /* guest stride size (batch.gw: TargetEntry.width = t->stride, 1024 for the 960-wide frame) */
	uint32_t vw, vh;       /* v117: visible guest size (scene_target.width/height, 960x544) */
	int gsx, gsy;          /* scene scale, quarter units (4 = 1x, 6 = 1.5x, 8 = 2x) */
	int has_depth;
	float widen;           /* Hor+ camera widening k (1 = native aspect) */
	int depth_cleared;     /* batch clears depth (not force-loaded) */
	int whole_scene;       /* flush at scene end: one batch holds the scene */
	int debug_clear;
	int draws, draws_3d, draws_depth_write, runs_3d, blockers;
} Sub3dBatch;

/* fallback reasons, counted in the log so a no-op prototype is visible */
enum { SUB3D_OK = 0, SUB3D_R_OFF, SUB3D_R_SCENE, SUB3D_R_MOVIE, SUB3D_R_SCALE,
       SUB3D_R_DEPTH, SUB3D_R_SPLIT, SUB3D_R_LIGHT, SUB3D_R_RUNS, SUB3D_R_BLOCK,
       SUB3D_R_WIDEN, SUB3D_R_N };
static inline int sub3d_batch_ok(const Sub3dBatch *b) {
	if (sub3d_clamp(b->mode) == SUB3D_OFF) return SUB3D_R_OFF;
	if (!b->presented || b->debug_clear) return SUB3D_R_SCENE;
	if (b->movie) return SUB3D_R_MOVIE;
	/* vc204 G85 (2026-12-21): the first phone sessions where this layer
	 * actually engaged (render raised 0.75x -> 1x/1.5x, Hor+ fullscreen,
	 * Render 3D 0.5x) showed a screen-fixed V: normal above, washed/
	 * exploded below, HUD normal. At render 0.75x the layer never ran
	 * (scale fallback) and no V was reported. Until the composite path
	 * is proven under a widened camera, fall back whole-batch under
	 * Hor+ (the CPU queue gains are untouched; only the sub-1x GPU
	 * saving is given up). RECOMP_SUB3D_HORPLUS=1 re-enables for A/B. */
	if (b->widen > 1.01f) return SUB3D_R_WIDEN;
	/* v117 root-cause fix: v116 compared the STRIDE (1024) with the
	 * visible width (960), so every presented batch fell back "scale"
	 * on G85 and T820 and the layer never ran. Gate on the visible
	 * size; the stride may pad it. Scene scale 1x/1.5x/2x all work:
	 * the layer is an absolute guest factor (720x408 / 480x272) and
	 * UI/HUD stays at the scene scale (1x on Lowest/G85, 2x on T820
	 * when the player picked Render 2x + Render 3D 0.5x). Maksimal
	 * still forces mode 0 in NativActivity, so it never reaches here. */
	if (b->vw != 960 || b->vh != 544 || b->gw < b->vw || b->gh < b->vh
	    || b->gsx < 4 || b->gsx > 8 || b->gsy < 4 || b->gsy > 8) return SUB3D_R_SCALE;   /* quarter units: scene 1x..2x only; a sub-1x MAIN scale (0.5x/0.75x) never double-cuts through this layer */
	if (!b->has_depth || !b->depth_cleared) return SUB3D_R_DEPTH;
	if (!b->whole_scene) return SUB3D_R_SPLIT;
	if (b->blockers > 0) return SUB3D_R_BLOCK;
	/* gameplay-like only: title/menu/dialogue/movie-light scenes stay
	 * exactly v115, and the seed+composite must be paid for */
	if (b->draws < 120 || b->draws_3d < 60 || b->draws_depth_write < 20) return SUB3D_R_LIGHT;
	if (b->runs_3d < 1 || b->runs_3d > 3) return SUB3D_R_RUNS;
	return SUB3D_OK;
}

/* scene texels -> layer texels for viewport/scissor. The layer is an
 * absolute guest factor, so at scene scale gs (quarter units) the ratio
 * is factor / (gs/4): 0.75 at 1x, 0.375 at 2x for the 0.75x layer. */
static inline float sub3d_ratio(int mode, int gs) {
	return sub3d_factor(mode) / (gs > 0 ? gs * 0.25f : 1.0f);
}
static inline float sub3d_map(float v, int mode) { return v * sub3d_factor(mode); }
static inline float sub3d_map_gs(float v, int mode, int gs) { return v * sub3d_ratio(mode, gs); }
static inline int sub3d_scissor_lo(int v, int mode) { return (int)floorf((float)v * sub3d_factor(mode)); }
static inline int sub3d_scissor_hi(int v, int mode) { return (int)ceilf((float)v * sub3d_factor(mode)); }
static inline int sub3d_scissor_lo_gs(int v, int mode, int gs) { return (int)floorf((float)v * sub3d_ratio(mode, gs)); }
static inline int sub3d_scissor_hi_gs(int v, int mode, int gs) { return (int)ceilf((float)v * sub3d_ratio(mode, gs)); }
/* visible guest dimension -> scene texels at quarter-unit scale gs */
static inline uint32_t sub3d_scene_dim(uint32_t v, int gs) {
	return (uint32_t)(((uint64_t)v * (uint32_t)(gs > 0 ? gs : 4) + 2) / 4);
}
#endif
