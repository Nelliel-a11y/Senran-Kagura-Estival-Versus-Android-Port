/*
 * Senran v89/v90: when is the F32 depth view's srcpix() (view_common.glsl)
 * provably the identity, so view_depth_ident.frag's bare texelFetch(P)
 * writes exactly what the general view_depth.frag would?
 *
 * srcpix(P): p = P*4/sc per axis, f = P - (p*sc+2)/4, then the byte index
 * b = off + (p.y*tex_stride + p.x)*tex_bpp, pix = b/tgt_bpp,
 * q = min((pix%tgt_stride, pix/tgt_stride)/ms, (tgt_w-1, tgt_h-1)),
 * sp = min((q*sc+2)/4 + f, (tgt*sc+2)/4 - 1).
 * With off=0, tex_bpp=tgt_bpp=4, tex_stride=tgt_stride>=tex_w, ms=1 and
 * tgt_w=tex_w, tgt_h=tex_h: pix = p.y*stride + p.x with p.x<tex_w<=stride
 * gives q=(p.x,p.y) (the clamp cannot bite: P<=scaled_dim(w,sc)-1 implies
 * p=P*4/sc<w), and sp=(p*sc+2)/4 + P - (p*sc+2)/4 = P on each axis, for
 * ANY quarter-unit scale sc>=2 (0.5x, 0.75x, 1x, 1.5x, 2x, sx!=sy) --
 * v89's integer-scale condition was stricter than the algebra needs.
 * The final clamp is scaled_dim(tgt,sc)-1, the view's own last texel.
 *
 * Layout: only same-layout pairs -- linear texture over linear surface
 * (layout 0, type 0) or 32x32-tiled over tiled (layout 2, type 1, the
 * pair v89's gate rejected: Senran's shadowMap in Pintar, 201653 rejected
 * binds, 0 accepted). view_mapping already proves the guest-memory
 * addressing of those pairs is the identity; the GPU textures on both
 * sides are logical 2D either way, so texelFetch(P) reads the same texel
 * the general shader's addressing computes. Morton (1/2) and mixed pairs
 * stay on the general view.
 *
 * Returns a mask of SHADOW_IDENT_REJ_* reasons (0 = accept). Reasons are
 * non-exclusive: every failed condition sets its bit, so the counters say
 * how many binds each condition blocks, not just the first.
 */
#ifndef SHADOW_IDENT_H
#define SHADOW_IDENT_H
#include <stdint.h>

enum {
	SHADOW_IDENT_REJ_OFF = 1 << 0,      /* RECOMP_SHADOW_IDENT_VIEW=0 */
	SHADOW_IDENT_REJ_VFMT = 1 << 1,     /* view texture is not R32_FLOAT */
	SHADOW_IDENT_REJ_SWZ = 1 << 2,      /* swizzle is not RRR1 */
	SHADOW_IDENT_REJ_OFFSET = 1 << 3,   /* texture does not start at the surface */
	SHADOW_IDENT_REJ_STRIDE = 1 << 4,   /* tex_stride != tgt_stride, or tex wider than the stride */
	SHADOW_IDENT_REJ_BPP = 1 << 5,      /* tex/tgt bytes per texel not both 4 */
	SHADOW_IDENT_REJ_MSAA = 1 << 6,     /* MSAA surface (samples in guest memory) */
	SHADOW_IDENT_REJ_LAYOUT = 1 << 7,   /* not linear-linear or tiled-tiled */
	SHADOW_IDENT_REJ_DIMS = 1 << 8,     /* texture dims != surface dims (or tgt_w/h) */
	SHADOW_IDENT_REJ_SCALE = 1 << 9,    /* a scale axis below 0.5x or non-integer (gated) */
	SHADOW_IDENT_REJ_N = 10
};

typedef struct {
	int enabled;                 /* RECOMP_SHADOW_IDENT_VIEW */
	int vfmt_r32;                /* view_format picked R32_FLOAT */
	uint32_t swz[4];
	uint32_t off_bytes;
	uint32_t tex_stride, tgt_stride, tex_bpp, tgt_bpp;
	uint32_t msx, msy;
	int tex_layout;              /* (u_mode>>4)&3: 0 linear, 1 Morton, 2 tiled */
	int surf_type;               /* DepthEntry.type: 0 linear, 1 tiled, 2 Morton */
	uint32_t tex_w, tex_h, surf_w, surf_h, tgt_w, tgt_h;
	int sx, sy;                  /* quarter units */
	int odd_scale_ok;            /* v91: RECOMP_SHADOW_IDENT_ODD=1 re-allows non-integer scales (1.5x, 0.5x, 0.75x) */
} ShadowIdentIn;

static inline uint32_t shadow_ident_reject_mask(const ShadowIdentIn *in) {
	uint32_t m = 0;
	if (!in->enabled) m |= SHADOW_IDENT_REJ_OFF;
	if (!in->vfmt_r32) m |= SHADOW_IDENT_REJ_VFMT;
	if (!(in->swz[0] == 0 && in->swz[1] == 0 && in->swz[2] == 0 && in->swz[3] == 5)) m |= SHADOW_IDENT_REJ_SWZ;
	if (in->off_bytes) m |= SHADOW_IDENT_REJ_OFFSET;
	if (in->tex_stride != in->tgt_stride || in->tex_w > in->tgt_stride) m |= SHADOW_IDENT_REJ_STRIDE;
	if (in->tex_bpp != 4 || in->tgt_bpp != 4) m |= SHADOW_IDENT_REJ_BPP;
	if (in->msx > 1 || in->msy > 1) m |= SHADOW_IDENT_REJ_MSAA;
	if (!((in->tex_layout == 0 && in->surf_type == 0) || (in->tex_layout == 2 && in->surf_type == 1))) m |= SHADOW_IDENT_REJ_LAYOUT;
	if (in->tex_w != in->surf_w || in->tex_h != in->surf_h || in->tgt_w != in->tex_w || in->tgt_h != in->tex_h) m |= SHADOW_IDENT_REJ_DIMS;
	/* v91: non-integer scale (1.5x; quarter units sx%4 != 0, so 0.5x and
	 * 0.75x too) gated off by default. The
	 * srcpix identity algebra holds at any scale (v90 proof + brute
	 * force), but v90's 1.5x session is the first with ident active
	 * there (3931 passes, scale 3x3; v89 rejected all) and texture
	 * flicker persists at 1.5x while 2x (4x4, ident kept) improved.
	 * The general view writes identical texels, so gating odd scales
	 * is a clean bisect: flicker gone = ident at 3x3 was it despite
	 * the proof; flicker stays = ident exonerated, RECOMP_SHADOW_
	 * IDENT_ODD=1 restores v90. Integer scales (1x/2x) unchanged. */
	if (in->sx < 2 || in->sy < 2 || (!in->odd_scale_ok && ((in->sx & 3) || (in->sy & 3)))) m |= SHADOW_IDENT_REJ_SCALE;
	return m;
}
#endif
