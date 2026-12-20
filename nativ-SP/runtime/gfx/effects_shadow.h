/* Senran v112: Effects (Penuh/Dikurangi/Mati) + Shadow (Asli/Setengah/Mati)
 * classification, pure logic so runtime/tests/effects_shadow_test.c checks
 * it without a GPU.
 *
 * An "effect draw" is deliberately narrow, so Off can never take gameplay,
 * characters' opaque parts, world, UI/2D, dialogue or HUD with it:
 *  - only in the presented scene (offscreen/post scenes are never touched:
 *    skipping a draw there could blacken a composite the game reads back);
 *  - blended (GXM blend funcs) or a FRAGCOLOR programmable-blend program,
 *    or point sprites (particles) -- opaque draws are never effects;
 *  - no depth write (opaque/alpha-tested geometry writes depth; particles
 *    and transparent effect meshes do not);
 *  - depth TESTED (depth_func != ALWAYS): 2D/UI/dialogue/HUD/fade draws
 *    run depth-ALWAYS and are always kept, whatever they blend;
 *  - no stencil writes (a later draw may test what this one wrote);
 *  - no visibility query (the game reads the counter) and the fragment
 *    program is not disabled (depth/stencil-only passes are kept).
 * What remains is the transparent, depth-tested layer: burn/skill
 * particles and transparent effect meshes. Transparent character/world
 * parts that blend without writing depth are in this class too -- that is
 * the documented cost of Off, and why Reduced (not Off) is the Lowest
 * preset choice.
 *
 * Reduced: the large transparent/2D candidate layer renders at 0.5x
 * (the proven Lowest effect layer) and every second effect draw is
 * thinned by a per-frame sequence number, so the same half is dropped
 * each frame while draw order is stable (v114: large effect meshes
 * included -- they are the overdraw that matters on G85-class GPUs).
 * Off: every effect draw is skipped; the 2D candidate layer stays at 1x
 * so UI/dialogue lettering is untouched.
 * Full: nothing skipped, layer 1x (Pintar still routes candidates to the
 * 1x layer under a scaled scene, as before).
 *
 * Shadow: Native = the game's shadow pass + 1-tap compare as before.
 * Off = receiver draws bind a white (far-depth = fully lit) texture on
 * the shadow-map unit, and the learned shadow-caster scene is skipped.
 * Half = the caster scene runs every second presented frame (the view
 * pass is then reused too); resolution is unchanged because halving the
 * depth attachment's scale would mismatch its colour attachment in this
 * architecture. The caster scene is learned from receiver binds (the
 * shadow-map texture's address/size) and only skipped when the scene's
 * depth surface, size and non-presented state all match. */
#ifndef EFFECTS_SHADOW_H
#define EFFECTS_SHADOW_H
#include <stdint.h>

enum { FX_FULL = 0, FX_REDUCED = 1, FX_OFF = 2 };
enum { SHADOW_NATIVE = 0, SHADOW_HALF = 1, SHADOW_OFF = 2 };

static inline int fx_mode_clamp(int v) { return v < 0 ? 0 : v > 2 ? 2 : v; }
static inline float fx_layer_scale(int mode) { return fx_mode_clamp(mode) == FX_REDUCED ? 0.5f : 1.0f; }

typedef struct {
	int presented;    /* scene target has been presented (the main scene) */
	int blended;      /* GXM blend present with a colour/alpha func */
	int frag_blend;   /* FRAGCOLOR programmable blending (no GXM blend) */
	int points;       /* point sprites */
	int depth_write;
	uint32_t depth_func;  /* 7 = ALWAYS */
	int stencil_writes;   /* any stencil op that can write */
	int vis_query;
	int fp_disabled;
	uint32_t count;       /* indices/vertices in the draw */
} FxDrawInfo;

/* v114: why a draw is NOT an effect, for the diagnostic counter line --
 * G85's zero counters in menu/movie seconds were misread as "effects
 * mode does nothing"; in gameplay it skipped 30-98 draws/frame. The
 * reject split proves which class the remaining draws are. */
enum { FX_REJ_NONE = 0, FX_REJ_OFFSCREEN, FX_REJ_OPAQUE, FX_REJ_DEPTH_WRITE,
       FX_REJ_DEPTH_ALWAYS, FX_REJ_STENCIL_VIS_FP, FX_REJ_N };
static inline int fx_reject(const FxDrawInfo *d) {
	if (!d->presented) return FX_REJ_OFFSCREEN;
	if (!d->blended && !d->frag_blend && !d->points) return FX_REJ_OPAQUE;
	if (d->depth_write) return FX_REJ_DEPTH_WRITE;
	if (d->depth_func == 7) return FX_REJ_DEPTH_ALWAYS;   /* 2D/UI/dialogue/HUD/fade: keep */
	if (d->stencil_writes || d->vis_query || d->fp_disabled) return FX_REJ_STENCIL_VIS_FP;
	return FX_REJ_NONE;
}
static inline int fx_is_effect(const FxDrawInfo *d) { return fx_reject(d) == FX_REJ_NONE; }

/* 1 = skip this draw. seq: per-frame effect-draw sequence (stable order). */
static inline int fx_skip(int mode, const FxDrawInfo *d, uint32_t seq) {
	if (!fx_is_effect(d)) return 0;
	mode = fx_mode_clamp(mode);
	if (mode == FX_OFF) return 1;
	if (mode == FX_REDUCED && (seq & 1u)) return 1;   /* v114: halve ALL effect draws, large meshes too (was <=96 only) */
	return 0;
}

/* The learned shadow-caster scene: ds surface + size from a receiver bind. */
typedef struct { uint32_t addr, w, h; } ShadowSurface;

static inline int shadow_scene_match(const ShadowSurface *learned, int nlearned,
                                     uint32_t ds_data, uint32_t w, uint32_t h,
                                     int presented) {
	if (presented || !ds_data) return 0;
	for (int i = 0; i < nlearned; i++)
		if (learned[i].addr == ds_data && learned[i].w == w && learned[i].h == h) return 1;
	return 0;
}

/* 1 = skip the caster scene this frame. frame: presented-frame counter. */
static inline int shadow_pass_skip(int mode, int scene_matches, uint64_t frame) {
	if (!scene_matches) return 0;
	mode = fx_mode_clamp(mode);
	if (mode == SHADOW_OFF) return 1;
	if (mode == SHADOW_HALF) return (frame & 1u) != 0;
	return 0;
}
#endif
