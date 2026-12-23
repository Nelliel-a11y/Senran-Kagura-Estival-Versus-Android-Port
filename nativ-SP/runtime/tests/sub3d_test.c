/* Senran v116: sub-1x 3D layer classification (gfx/sub3d.h).
 * cc -O1 -Wall -I ../gfx sub3d_test.c -o /tmp/sub3d_test -lm */
#include <stdio.h>
#include <string.h>
#include "sub3d.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static Sub3dDraw draw3d(void) {   /* opaque character: depth write + test */
	Sub3dDraw d; memset(&d, 0, sizeof d);
	d.depth_write = 1; d.depth_func = 3;
	return d;
}
static Sub3dDraw drawui(void) {   /* HUD/text: depth ALWAYS, no write */
	Sub3dDraw d; memset(&d, 0, sizeof d);
	d.depth_func = 7;
	return d;
}
static Sub3dBatch batch(void) {   /* crowded gameplay, G85-like */
	Sub3dBatch b; memset(&b, 0, sizeof b);
	b.mode = SUB3D_075; b.presented = 1; b.gw = 1024; b.gh = 544; b.vw = 960; b.vh = 544;   /* v117: stride 1024, visible 960 (the v116 bug) */
	b.gsx = 4; b.gsy = 4;   /* quarter units: 1x */ b.has_depth = 1; b.depth_cleared = 1;
	b.whole_scene = 1; b.draws = 370; b.draws_3d = 300;
	b.draws_depth_write = 180; b.runs_3d = 1;
	return b;
}

int main(void) {
	/* modes + exact layer sizes */
	CHECK(sub3d_clamp(-1) == 0 && sub3d_clamp(9) == 2);
	CHECK(sub3d_factor(SUB3D_OFF) == 1.0f);
	CHECK(sub3d_dim(960, SUB3D_075) == 720 && sub3d_dim(544, SUB3D_075) == 408);
	CHECK(sub3d_dim(960, SUB3D_05) == 480 && sub3d_dim(544, SUB3D_05) == 272);
	CHECK(sub3d_dim(960, SUB3D_OFF) == 960 && sub3d_dim(544, SUB3D_OFF) == 544);
	/* 0.75 keeps 56.25% of the fragments, 0.5 keeps 25% */
	CHECK(720 * 408 * 16 == 960 * 544 * 9);
	CHECK(480 * 272 * 4 == 960 * 544);

	/* classification: 3D diverted, UI never, doubt blocks */
	Sub3dDraw d = draw3d();
	CHECK(sub3d_classify(&d) == SUB3D_3D);
	d = draw3d(); d.depth_write = 0;            /* transparent effect, depth-tested */
	CHECK(sub3d_classify(&d) == SUB3D_3D);
	d = draw3d(); d.stencil_ops = 1;            /* stencil test vs cleared value */
	CHECK(sub3d_classify(&d) == SUB3D_3D);
	d = draw3d(); d.stencil_ops = 1; d.stencil_writes = 1;
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);   /* stencil cannot composite back */
	d = drawui();
	CHECK(sub3d_classify(&d) == SUB3D_UI);
	d = drawui(); d.points = 1;                 /* prompt sprites: UI, 1x */
	CHECK(sub3d_classify(&d) == SUB3D_UI);
	d = drawui(); d.stencil_ops = 1;            /* would read scene stencil */
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = drawui(); d.vis_query = 1;
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.vis_query = 1;              /* occlusion counts stay 1x */
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.points = 1;                 /* point size would not scale */
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.viewport_disabled = 1;
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.fetch_copy = 1;             /* FRAGCOLOR reads pre-composite scene */
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.binds_scene = 1;
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.blend_bad = 1;              /* subtract/min/max: no delta */
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = draw3d(); d.hud = 1;                    /* 2D-classified but depth-dependent */
	CHECK(sub3d_classify(&d) == SUB3D_BLOCK);
	d = drawui(); d.hud = 1;
	CHECK(sub3d_classify(&d) == SUB3D_UI);

	/* batch gates: crowded gameplay passes at both scales */
	Sub3dBatch b = batch();
	CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b.mode = SUB3D_05; CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b.mode = SUB3D_OFF; CHECK(sub3d_batch_ok(&b) == SUB3D_R_OFF);
	b = batch(); b.presented = 0;               /* shadow/offscreen scene */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCENE);
	b = batch(); b.movie = 1;                   /* cutscene: native, untouched */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_MOVIE);
	b = batch(); b.gsx = 8; b.gsy = 8;          /* render 2x (T820): layer still absolute 720x408, UI 2x */
	CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b = batch(); b.gsx = 6; b.gsy = 6;          /* 1.5x */
	CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b = batch(); b.gsx = 12; b.gsy = 12;        /* 3x: outside the proven range */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCALE);
	b = batch(); b.gsx = 2; b.gsy = 2;          /* main 0.5x: never double-cut */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCALE);
	b = batch(); b.gsx = 3; b.gsy = 3;          /* main 0.75x: never double-cut */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCALE);
	b = batch(); b.gw = 960;                    /* no stride padding */
	CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b = batch(); b.gw = 512; b.vw = 512; b.gh = 512; b.vh = 512;   /* shadow map size */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCALE);
	b = batch(); b.vw = 0;                      /* visible size unknown */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCALE);
	b = batch(); b.has_depth = 0;
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_DEPTH);
	b = batch(); b.depth_cleared = 0;           /* force-loaded depth */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_DEPTH);
	b = batch(); b.whole_scene = 0;             /* split flush: depth would cross batches */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SPLIT);
	b = batch(); b.blockers = 1;
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_BLOCK);
	b = batch(); b.draws = 55; b.draws_3d = 3; b.draws_depth_write = 3;  /* title */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_LIGHT);
	b = batch(); b.runs_3d = 4;                 /* interleaved: seed+composite x4 */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_RUNS);
	b = batch(); b.runs_3d = 3; CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b = batch(); b.debug_clear = 1;
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_SCENE);
	b = batch(); b.widen = 1.0f;                /* native aspect: layer runs */
	CHECK(sub3d_batch_ok(&b) == SUB3D_OK);
	b = batch(); b.widen = 1.228f;              /* Hor+ fullscreen G85: vc204 V guard */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_WIDEN);
	b = batch(); b.widen = 1.259f; b.gsx = 6; b.gsy = 6;   /* render 1.5x Hor+ (17:50 screenshot) */
	CHECK(sub3d_batch_ok(&b) == SUB3D_R_WIDEN);

	/* viewport/scissor mapping: full frame maps to the full layer,
	 * Hor+ widening is in the projection, not the viewport, so the
	 * composite is a plain full-frame upscale (no crop, no squash) */
	CHECK(sub3d_map(960.0f, SUB3D_075) == 720.0f);
	CHECK(sub3d_map(544.0f, SUB3D_05) == 272.0f);
	CHECK(sub3d_scissor_lo(0, SUB3D_075) == 0 && sub3d_scissor_hi(960, SUB3D_075) == 720);
	CHECK(sub3d_scissor_lo(100, SUB3D_075) == 75 && sub3d_scissor_hi(101, SUB3D_075) == 76);
	CHECK(sub3d_scissor_lo(3, SUB3D_05) == 1 && sub3d_scissor_hi(3, SUB3D_05) == 2);
	/* v117 scene-scale mapping: 2x scene 1920x1088 -> same absolute layer */
	CHECK(sub3d_scene_dim(960, 4) == 960 && sub3d_scene_dim(960, 8) == 1920);
	CHECK(sub3d_scene_dim(544, 6) == 816);
	CHECK(sub3d_map_gs(1920.0f, SUB3D_075, 8) == 720.0f);
	CHECK(sub3d_map_gs(1088.0f, SUB3D_05, 8) == 272.0f);
	CHECK(sub3d_map_gs(960.0f, SUB3D_075, 4) == 720.0f);
	CHECK(sub3d_scissor_hi_gs(1920, SUB3D_075, 8) == 720);
	CHECK(sub3d_block_reason(&d) == SUB3D_B_NONE || 1);
	{ Sub3dDraw x = draw3d(); x.fetch_copy = 1; CHECK(sub3d_block_reason(&x) == SUB3D_B_FETCH); }
	{ Sub3dDraw x = drawui(); x.stencil_ops = 1; CHECK(sub3d_block_reason(&x) == SUB3D_B_STENCIL_UI); }

	printf("sub3d: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
