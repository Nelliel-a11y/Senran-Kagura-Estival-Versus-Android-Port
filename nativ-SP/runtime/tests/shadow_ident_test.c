/*
 * shadow_ident_test.c -- Senran v90: the identity depth-view gate
 * (runtime/gfx/shadow_ident.h) and a brute-force proof that srcpix()
 * (view_common.glsl, transcribed below) is the identity for every
 * parameter set the gate accepts: linear-linear and tiled-tiled pairs,
 * any quarter-unit scale (0.5x/0.75x/1x/1.5x/2x, anamorphic), padded strides.
 *
 *   cc -O1 -Wall -I ../gfx shadow_ident_test.c -o /tmp/shadow_ident_test && /tmp/shadow_ident_test
 */
#include <stdio.h>
#include <stdint.h>
#include "shadow_ident.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* view_common.glsl srcpix(), transcribed */
static void srcpix(uint32_t Px, uint32_t Py, uint32_t off, uint32_t tex_stride, uint32_t tgt_stride,
                   uint32_t tex_bpp, uint32_t tgt_bpp, uint32_t tgt_w, uint32_t tgt_h,
                   uint32_t scx, uint32_t scy, uint32_t msx, uint32_t msy, uint32_t *ox, uint32_t *oy) {
	uint32_t px = Px * 4 / scx, py = Py * 4 / scy;
	uint32_t fx = Px - (px * scx + 2) / 4, fy = Py - (py * scy + 2) / 4;
	uint32_t b = off + (py * tex_stride + px) * tex_bpp;
	uint32_t pix = b / tgt_bpp;
	uint32_t qx = pix % tgt_stride, qy = pix / tgt_stride;
	qx /= msx > 1 ? msx : 1; qy /= msy > 1 ? msy : 1;
	if (qx > tgt_w - 1) qx = tgt_w - 1;
	if (qy > tgt_h - 1) qy = tgt_h - 1;
	uint32_t sx = (qx * scx + 2) / 4 + fx, sy = (qy * scy + 2) / 4 + fy;
	uint32_t mx = (tgt_w * scx + 2) / 4 - 1, my = (tgt_h * scy + 2) / 4 - 1;
	*ox = sx < mx ? sx : mx; *oy = sy < my ? sy : my;
}
static uint32_t scaled_dim(uint32_t v, uint32_t q) { return (v * q + 2) / 4; }

static ShadowIdentIn base_in(void) {
	ShadowIdentIn in = { 1, 1, {0,0,0,5}, 0, 512, 512, 4, 4, 1, 1, 2, 1, 512, 512, 512, 512, 512, 512, 4, 4, 0 };
	return in;   /* tiled-tiled 512 shadowMap at 1x: the pair v89 rejected */
}

int main(void) {
	ShadowIdentIn in = base_in();
	CHECK(shadow_ident_reject_mask(&in) == 0);                    /* tiled-tiled accepts (v90) */
	in.tex_layout = 0; in.surf_type = 0;
	CHECK(shadow_ident_reject_mask(&in) == 0);                    /* linear-linear accepts */
	in.tex_layout = 0; in.surf_type = 1;
	CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_LAYOUT);   /* mixed pairs do not */
	in.tex_layout = 1; in.surf_type = 2;
	CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_LAYOUT);   /* Morton does not */
	in = base_in(); in.sx = 6; in.sy = 6;
	CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_SCALE);   /* v91: 1.5x gated off by default (bisect) */
	in.odd_scale_ok = 1;
	CHECK(shadow_ident_reject_mask(&in) == 0);                    /* RECOMP_SHADOW_IDENT_ODD=1 restores v90 */
	in.sx = 6; in.sy = 4;
	CHECK(shadow_ident_reject_mask(&in) == 0);                    /* anamorphic odd, allowed when opted in */
	in.odd_scale_ok = 0;
	CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_SCALE);
	in = base_in(); in.sx = 8; in.sy = 8;
	CHECK(shadow_ident_reject_mask(&in) == 0);                    /* 2x ident kept (v91) */
	in = base_in(); in.sx = 2; in.sy = 2;
	CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_SCALE);   /* 0.5x non-integer: gated like 1.5x */
	in.sx = 3; in.sy = 3;
	CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_SCALE);   /* 0.75x likewise */
	in = base_in(); in.tex_w = in.surf_w = in.tgt_w = 480;        /* padded stride 512 > width 480 */
	CHECK(shadow_ident_reject_mask(&in) == 0);
	/* non-exclusive reasons: several failures set several bits */
	in = base_in(); in.enabled = 0; in.vfmt_r32 = 0; in.off_bytes = 16; in.msx = 2; in.tex_layout = 1;
	uint32_t m = shadow_ident_reject_mask(&in);
	CHECK((m & SHADOW_IDENT_REJ_OFF) && (m & SHADOW_IDENT_REJ_VFMT) && (m & SHADOW_IDENT_REJ_OFFSET)
	      && (m & SHADOW_IDENT_REJ_MSAA) && (m & SHADOW_IDENT_REJ_LAYOUT));
	in = base_in(); in.swz[1] = 4; CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_SWZ);
	in = base_in(); in.tex_stride = 256; CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_STRIDE);
	in = base_in(); in.tex_bpp = 2; CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_BPP);
	in = base_in(); in.tex_h = 256; CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_DIMS);
	in = base_in(); in.sx = 0; CHECK(shadow_ident_reject_mask(&in) == SHADOW_IDENT_REJ_SCALE);

	/* brute force: for accepted shapes, srcpix(P) == P for every destination texel */
	static const uint32_t sizes[][3] = {   /* w, h, stride */
		{512,512,512}, {256,256,256}, {480,480,512}, {1024,544,1024}, {960,544,1024}, {255,255,256}, {1,1,32}, {33,17,64} };
	static const uint32_t scales[][2] = { {4,4}, {6,6}, {8,8}, {6,4}, {4,6}, {12,12}, {2,2}, {3,3}, {2,3}, {3,2} };
	for (unsigned si = 0; si < sizeof sizes / sizeof *sizes; si++)
		for (unsigned ci = 0; ci < sizeof scales / sizeof *scales; ci++) {
			uint32_t w = sizes[si][0], h = sizes[si][1], stride = sizes[si][2];
			uint32_t scx = scales[ci][0], scy = scales[ci][1];
			uint32_t dw = scaled_dim(w, scx), dh = scaled_dim(h, scy);
			int bad = 0;
			for (uint32_t y = 0; y < dh && !bad; y++)
				for (uint32_t x = 0; x < dw; x++) {
					uint32_t ox, oy;
					srcpix(x, y, 0, stride, stride, 4, 4, w, h, scx, scy, 1, 1, &ox, &oy);
					if (ox != x || oy != y) { bad = 1; printf("srcpix not identity: %ux%u stride %u scale %u,%u P %u,%u -> %u,%u\n", w, h, stride, scx, scy, x, y, ox, oy); break; }
				}
			CHECK(!bad);
		}
	printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
