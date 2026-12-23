/* Senran vc217 candidate: reduced-resolution layers for ordinary mobs
 * (Resolusi mob slider, 10..100% of the scene texels) and transparent
 * skill particles (fixed 0.5x), without lowering the main character,
 * bosses or playable characters.
 *
 * Mob method (replaces the old mob_low outline skip): EN00 body draws
 * and geometry-matched EN00 outline draws are deferred inside one
 * opaque segment, rendered together into a colour+depth layer at the
 * mob_res_pct share of the scene texels (100% = full/off, no layer),
 * then delta-composited over the scene with
 * a strict hardware depth test/write. The outline is kept. A mob
 * behind a wall/main/boss/playable fails the composite depth test; a
 * mob in front writes its depth, so later particles behind it stay
 * behind it. Anything doubtful falls back to the original draw order
 * for that segment (never a half-applied frame).
 *
 * Particle method (Effects = Reduced): transparent depth-tested
 * effect draws are deferred to the end of their opaque segment,
 * rendered at 0.5x over a seeded layer whose depth is a conservative
 * 2x2 downsample of the scene depth, then delta-composited. All
 * effect draws are kept. A segment/batch that cannot use the
 * layer is issued whole at scene scale: no effect draw is ever
 * dropped by sequence parity (kedip, 2026-12-23).
 *
 * Pure logic: runtime/tests/half_layer_test.c checks it without a GPU.
 */
#ifndef HALF_LAYER_H
#define HALF_LAYER_H
#include <stdint.h>

enum { HALF_NONE = 0, HALF_MOB = 1, HALF_FX = 2 };

/* why a tagged draw cannot enter the half layer (recorded at draw time) */
enum {
	HALF_B_NONE = 0,
	HALF_B_STENCIL = 1 << 0,  /* stencil test/write: layer stencil differs */
	HALF_B_FETCH = 1 << 1,    /* FRAGCOLOR copy fetch reads scene texels */
	HALF_B_VIS = 1 << 2,      /* visibility query counts must stay exact */
	HALF_B_HUD = 1 << 3,      /* HUD/2D classification doubt */
	HALF_B_POINTS = 1 << 4,   /* mob only: point size would not scale */
	HALF_B_BINDS = 1 << 5,    /* sampler bound to scene colour/depth */
	HALF_B_VP = 1 << 6,       /* viewport disabled: device-pixel positions */
	HALF_B_BLEND = 1 << 7,    /* blend the delta composite cannot reproduce */
	HALF_B_DEPTH = 1 << 8,    /* mob: no depth write / bad depth func */
	HALF_B_FP = 1 << 9        /* fragment program disabled */
};

/* segment fallback reasons, counted in the log */
enum {
	HALF_R_OK = 0, HALF_R_OFF, HALF_R_SCENE, HALF_R_LIGHT, HALF_R_BLOCK,
	HALF_R_DIR, HALF_R_CLEAR, HALF_R_CAP, HALF_R_N
};

/* depth direction: -1 = smaller is closer (LESS/LESS_EQUAL),
 * +1 = larger is closer (GREATER/GREATER_EQUAL), 0 = unusable here.
 * GXM numbering: 0 never, 1 less, 2 equal, 3 less-equal, 4 greater,
 * 5 not-equal, 6 greater-equal, 7 always. */
static inline int half_depth_dir(uint32_t depth_func) {
	if (depth_func == 1 || depth_func == 3) return -1;
	if (depth_func == 4 || depth_func == 6) return 1;
	return 0;
}

/* Resolusi mob (mob_res_pct): slider 10..100%, step 5% in both UIs;
 * the runtime accepts any integer in range (env/manual edit) and
 * clamps. 100% is full resolution = the layer is off. The legacy
 * mob_low boolean maps to 50% (on) / 100% (off) while mob_res_pct
 * has never been saved. */
static inline int mob_res_pct_clamp(int pct) {
	return pct < 10 ? 10 : pct > 100 ? 100 : pct;
}
static inline int mob_res_pct_snap(int pct) {   /* UI step: nearest 5% */
	int s = ((mob_res_pct_clamp(pct) + 2) / 5) * 5;
	return mob_res_pct_clamp(s);
}
static inline int mob_res_pct_legacy(int mob_low_on) {
	return mob_low_on ? 50 : 100;
}

/* layer texels for a scene dimension at pct% (nearest, at least 1,
 * never above the scene; 10% of 960x544 = 96x54, of 1920x1088 =
 * 192x109). The viewport scale used at issue is dim/scene per axis,
 * so the composite's full-frame uv mapping lands exactly on the
 * rendered geometry at every pct, not only at 50/75%. */
static inline uint32_t half_dim_pct(uint32_t scene, int pct) {
	uint32_t d = (uint32_t)(((uint64_t)scene *
	                         (uint64_t)mob_res_pct_clamp(pct) + 50u) / 100u);
	if (scene && d > scene) d = scene;
	return d ? d : 1u;
}
static inline float half_layer_scale(uint32_t scene, int pct) {
	return scene ? (float)half_dim_pct(scene, pct) / (float)scene : 1.0f;
}

/* layer texels for a scene dimension: half, rounded up (fx layer) */
static inline uint32_t half_dim(uint32_t scene) {
	return half_dim_pct(scene, 50);
}

/* UI exclusion (audit-ui-pantai-nk-pause-vc218-20261222): a HUD/2D
 * draw or a depth-ALWAYS draw (menu panel, portrait, pause panel,
 * dialogue, fade) must never be tagged mob/fx, even if a shader
 * hash or geometry key collided. The caller clears the tag before
 * recording blockers, so UI neither enters a reduced layer nor
 * poisons a mob/fx segment into fallback/thinning. Mob identity
 * (EN00 shader pair + stride 56 + geometry) and fx identity
 * (depth-tested, no depth write) already exclude UI structurally;
 * this is the explicit gate at the tag site. */
static inline int half_ui_excluded(int hud, uint32_t depth_func) {
	return hud || depth_func == 7;   /* 7 = ALWAYS: 2D/UI */
}

/* A non-tagged draw ends the opaque segment (deferred mob/fx composite
 * before it) unless it is plain opaque phase: depth-writing,
 * depth-tested, unblended, no HUD/mix/query/fetch/points. Transparent,
 * UI/HUD, fetch and query draws therefore keep their original place
 * relative to the composited mob/particles. */
static inline int half_is_barrier(int depth_write, uint32_t depth_func,
                                  int blended, int hud, int mix,
                                  int qslot, int fetch, int points) {
	if (hud || mix || qslot >= 0 || fetch || points) return 1;
	if (!depth_write || depth_func == 7) return 1;
	if (blended) return 1;
	return 0;
}

/* Mob blend the delta composite can reproduce. The layer is seeded
 * with the downsampled scene colour, so a draw rendered over the seed
 * contributes (layer - seed) and the composite adds that delta back
 * over the scene: identity blending is exact, and so is ordinary
 * alpha-over (ADD, SRC_ALPHA / ONE_MINUS_SRC_ALPHA), whose delta is
 * a*(src - seed). This matters because the EN00 outline -- half of
 * every tagged mob segment -- is alpha-over in the game (pipeline
 * recipes T612 vc217: colour ADD 4/5, alpha ADD 4/8; the EN00 body
 * is unblended). The vc217 gate accepted identity only, so every
 * segment containing a matched outline carried HALF_B_BLEND and the
 * mob layer could never engage; the census masked it as "light"
 * because the count floor was checked first. Alpha factors may read
 * dst alpha / 1-src alpha (the seed alpha is the scene's, and the
 * composite adds the alpha delta the same way); colour factors that
 * read the destination, subtract/min/max, and FRAGCOLOR (fzero,
 * checked by the caller) stay blocked.
 * GXM numbering: func 0 none, 1 add, 2 subtract, 3 reverse-subtract,
 * 4 min, 5 max; factor 0 zero, 1 one, 2 src colour, 3 1-src colour,
 * 4 src alpha, 5 1-src alpha, 6 dst colour, 7 1-dst colour,
 * 8 dst alpha, 9 1-dst alpha. */
static inline int half_mob_blend_ok(int present, uint32_t color_func,
                                    uint32_t alpha_func, uint32_t color_src,
                                    uint32_t color_dst, uint32_t alpha_src,
                                    uint32_t alpha_dst) {
	if (!present) return 1;
	int cid = color_func == 0
		|| (color_func == 1 && color_src == 1 && color_dst == 0)
		|| (color_func == 1 && color_src == 4 && color_dst == 5);
	int aid = alpha_func == 0
		|| (alpha_func == 1 && alpha_src == 1 && alpha_dst == 0)
		|| (alpha_func == 1 && (alpha_src == 4 || alpha_src == 1
		                        || alpha_src == 0)
		    && (alpha_dst == 8 || alpha_dst == 5
		        || alpha_dst == 1 || alpha_dst == 0));
	return cid && aid;
}

/* Count floor by slider pct: the seed+composite cost is fixed per
 * segment, the saving grows as pct drops, and a normal battle
 * segment holds ~3 tagged draws (T612 vc217: body 3.0/fr, matched
 * 3.0/fr, last segment 3) -- a flat floor of 8 made the 10% slider
 * a dead setting outside crowded scenes. At 10-25% two draws (one
 * mob body+outline) already engage; the census + same-route A/B on
 * the phone judge whether the pass overhead pays. */
static inline int half_mob_floor(int pct) {
	return pct <= 25 ? 2 : pct <= 50 ? 4 : 8;
}

/* Mob segment gate. count: tagged mob draws in the segment;
 * block_any: OR of HALF_B_* over them; dir: their common depth
 * direction (0 = mixed/unusable); clear_z: scene depth clear value
 * (must be the far extreme for the direction, so empty layer texels
 * fail the strict composite test); used: mob composites already done
 * this batch; pct: the segment's recorded mob_res_pct (floor).
 * Blockers are named before the count floor: a blocked segment can
 * never engage at any count, and the census must say so instead of
 * hiding it behind "light" (the vc217 outline-blend root). */
static inline int half_mob_segment_ok(int count, int block_any, int dir,
                                      float clear_z, int used, int pct) {
	if (block_any) return HALF_R_BLOCK;
	if (count < half_mob_floor(pct)) return HALF_R_LIGHT;
	if (!dir) return HALF_R_DIR;
	if (dir < 0 && clear_z < 0.999f) return HALF_R_CLEAR;
	if (dir > 0 && clear_z > 0.001f) return HALF_R_CLEAR;
	if (used >= 3) return HALF_R_CAP;
	return HALF_R_OK;
}

/* Particle segment gate: same shape, higher floor (a skill burst is
 * dozens of draws; a few sparks stay in the scene, thinned as before
 * under Effects=Reduced). */
#define HALF_FX_FLOOR 16
static inline int half_fx_segment_ok(int count, int block_any, int dir,
                                     int used) {
	if (block_any) return HALF_R_BLOCK;   /* named before light, as mob */
	if (count < HALF_FX_FLOOR) return HALF_R_LIGHT;
	if (!dir) return HALF_R_DIR;
	if (used >= 3) return HALF_R_CAP;
	return HALF_R_OK;
}

/* Vc231 flicker (log kedip 2026-12-23, Miyabi vs Ryofu stock,
 * Effects=Reduced): fx layer engaged only 0.12 groups/fr while
 * thinning fallback dropped 24.5 draws/fr; every blocked window
 * carried blockbits 0x80 (HALF_B_BLEND). One blend-blocked draw
 * poisoned its whole segment, so every draw in it fell back to
 * per-frame sequence-parity thinning: a skill mesh whose parity
 * flips as other effect draws come and go visibly flickers, and
 * a lone depth-tested cutin/lettering draw in a light segment
 * flickers the same way. Two rules, both fail toward exact
 * visuals:
 * - a blocked fx draw is not tagged at all: it renders in place
 *   at scene scale, never thinned, and cannot poison its
 *   segment (the eligible remainder can still use the layer);
 * - a light segment (< floor) is issued whole, never thinned:
 *   the saving was a handful of draws, the cost was flicker.
 * Vc232 residual: large segments the layer cannot take for
 * structural reasons (mixed depth dir, group cap, stencil mask)
 * and ineligible batches (scene gate, Render 3D, kill-switch,
 * partial flush) still parity-thinned, so a skill mesh could
 * still flicker in Reduced whenever the layer missed. That
 * residual is removed too (2026-12-23): every fallback issues
 * the segment/batch whole at scene scale, visual-exact. The
 * only Reduced saving left is the 0.5x layer itself; when it
 * cannot engage, Reduced costs the same GPU as Full for those
 * draws (the census fx-whole-fallback counter prices it).
 * half_fx_thin_fallback stays as the named rule so call sites
 * and tests assert it: it never thins, any reason, any count. */
static inline int half_fx_tag_ok(int block_any) {
	return block_any == 0;
}
static inline int half_fx_thin_fallback(int reason, int count) {
	(void)reason; (void)count;
	return 0;
}
/* 1 = this segment/batch fell back whole at scene scale (the
 * census counts its fx draws under this reason; HALF_R_OK took
 * the layer, so it is not a fallback). */
static inline int half_fx_whole_fallback(int reason, int count) {
	return reason != HALF_R_OK && count > 0;
}

/* Conservative 2x2 scene-depth downsample for the particle layer:
 * the closest occluder of the four scene texels wins, so a particle
 * behind any part of a main/boss/wall edge stays hidden (edges erode
 * by at most one half texel instead of leaking through). */
static inline float half_depth_conservative(float a, float b, float c,
                                            float d, int dir) {
	if (dir < 0) {
		float m = a < b ? a : b;
		m = m < c ? m : c;
		return m < d ? m : d;
	}
	float m = a > b ? a : b;
	m = m > c ? m : c;
	return m > d ? m : d;
}

/* Mob composite depth rule (mirrors the shader + strict pipeline
 * compare): empty layer texels (mob depth == clear) never composite;
 * a mob texel composites only strictly in front of the scene depth,
 * so coplanar main/boss/playable texels keep their colour. */
static inline int half_mob_composite_pass(float mob_z, float scene_z,
                                          float clear_z, int dir) {
	if (mob_z == clear_z) return 0;
	return dir < 0 ? mob_z < scene_z : mob_z > scene_z;
}

#endif
