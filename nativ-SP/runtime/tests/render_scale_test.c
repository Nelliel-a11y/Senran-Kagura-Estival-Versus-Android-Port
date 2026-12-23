/* render_scale_test.c -- main resolution 1x..6x (gfx/render_scale.h):
 * exact sizes, saved sub-1x migrates to 1x, Hor+ cap keeps pixels,
 * corrupt values clamp safely, allocation failure steps down to 2x.
 * cc -O1 -Wall -I ../gfx render_scale_test.c -o /tmp/render_scale_test */
#include <stdio.h>
#include "render_scale.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
	/* exact sizes */
	CHECK(rscale_dim(960, 2) == 480 && rscale_dim(544, 2) == 272);   /* 0.5x */
	CHECK(rscale_dim(960, 3) == 720 && rscale_dim(544, 3) == 408);   /* 0.75x */
	CHECK(rscale_dim(960, 4) == 960 && rscale_dim(544, 4) == 544);   /* 1x default */
	CHECK(rscale_dim(960, 6) == 1440 && rscale_dim(544, 6) == 816);  /* 1.5x */
	CHECK(rscale_dim(960, 8) == 1920 && rscale_dim(544, 8) == 1088);
	CHECK(rscale_dim(960, 10) == 2400 && rscale_dim(544, 10) == 1360);
	CHECK(rscale_dim(960, 12) == 2880 && rscale_dim(544, 12) == 1632);
	CHECK(rscale_dim(960, 16) == 3840 && rscale_dim(544, 16) == 2176);
	CHECK(rscale_dim(960, 20) == 4800 && rscale_dim(544, 20) == 2720);
	CHECK(rscale_dim(960, 24) == 5760 && rscale_dim(544, 24) == 3264);
	CHECK(rscale_dim(0, 3) == 0 && rscale_dim(1, 2) == 1);           /* round half up: 0.5 -> 1 */
	/* old half-unit scales bit-identical: dim/coord vs (v*s2+1)/2 */
	for (int s2 = 2; s2 <= 12; s2++)
		for (int v = -2048; v <= 2048; v++) {
			if (v >= 0) CHECK(rscale_dim((uint32_t)v, 2 * s2) == (uint32_t)((v * s2 + 1) / 2));
			CHECK(rscale_coord(v, 2 * s2) == (v * s2 + (v >= 0 ? 1 : -1)) / 2);
		}
	/* coordinates tile at sub-1x: adjacent rects share endpoints */
	CHECK(rscale_coord(0, 3) == 0 && rscale_coord(960, 3) == 720 && rscale_coord(544, 3) == 408);
	CHECK(rscale_coord(960, 2) == 480 && rscale_coord(-960, 2) == -480);
	/* quantize: saved main sub-1x migrates to 1x */
	CHECK(rscale_quantize(1.0f) == 4 && rscale_quantize(1.5f) == 6 && rscale_quantize(2.0f) == 8);
	CHECK(rscale_quantize(2.5f) == 10 && rscale_quantize(6.0f) == 24);
	CHECK(rscale_quantize(0.5f) == 4 && rscale_quantize(0.75f) == 4);
	CHECK(rscale_quantize(0.0f) == 4 && rscale_quantize(99.0f) == 24);
	/* picks + F2 cycle */
	int n; const int *s = rscale_steps(&n);
	CHECK(n == 8 && s[0] == 4 && s[1] == 6 && s[2] == 8 && s[3] == 10 && s[7] == 24);
	CHECK(rscale_next(2) == 4 && rscale_next(4) == 6 && rscale_next(8) == 10 && rscale_next(24) == 4);
	CHECK(rscale_next(5) == 6);   /* a non-pick env value cycles to the next pick */
	/* Hor+ cap: same pixels as Asli at every scale, incl. sub-1x */
	CHECK(rscale_want_x(2, 1.259f, 1) == 2);    /* 0.5x Hor+ stays 480 wide */
	CHECK(rscale_want_x(3, 1.259f, 1) == 3);    /* 0.75x Hor+ stays 720 wide */
	CHECK(rscale_want_x(4, 1.259f, 1) == 4 && rscale_want_x(8, 2.016f, 1) == 8);
	CHECK(rscale_want_x(4, 1.0f, 1) == 4);      /* Asli */
	/* narrower explicit ratio keeps the floor; stock (xcap=0) rounds up */
	CHECK(rscale_want_x(4, 0.906f, 1) == 4);    /* 16:10 */
	CHECK(rscale_want_x(4, 1.259f, 0) == 5);    /* stock 1.25x across */
	CHECK(rscale_want_x(24, 2.5f, 0) == 32);    /* target cap 8x */
	CHECK(rscale_want_x(24, 1.259f, 1) == 24);  /* 6x Hor+ cap: 5760 wide, same pixels as Asli */
	CHECK(rscale_want_x(24, 1.259f, 0) == 30);  /* stock 6x Hor+ rounds to 7.5x across */
	CHECK(rscale_dim(960, rscale_want_x(24, 2.5f, 0)) == 7680);   /* Hor+ target cap width */
	/* corrupt written values never reach a float->int cast out of range */
	CHECK(rscale_quantize(0.0f / 0.0f) == 4);   /* NaN -> 1x */
	CHECK(rscale_quantize(1.0f / 0.0f) == 24);  /* +inf -> 6x */
	CHECK(rscale_quantize(-3.0f) == 4 && rscale_quantize(1e30f) == 24);
	CHECK(rscale_quantize(3.0f) == 12 && rscale_quantize(4.0f) == 16 && rscale_quantize(5.0f) == 20);
	CHECK(rscale_want_x(24, 0.0f / 0.0f, 0) == 24);   /* NaN k = native */
	CHECK(rscale_want_x(24, 100.0f, 0) == 32);        /* wild k still capped 8x */
	/* allocation-failure step-down: one pick at a time, floored at 2x */
	CHECK(rscale_step_down(24) == 20 && rscale_step_down(20) == 16 && rscale_step_down(16) == 12);
	CHECK(rscale_step_down(12) == 10 && rscale_step_down(10) == 8);
	CHECK(rscale_step_down(8) == 8 && rscale_step_down(6) == 6 && rscale_step_down(4) == 4);
	CHECK(rscale_step_down(18) == 16 && rscale_step_down(9) == 8);   /* non-pick env values */
	/* 6x frame + Hor+ cap pixel counts fit 32-bit byte sizes with room */
	CHECK((uint64_t)rscale_dim(960, 24) * rscale_dim(544, 24) == 18800640u);
	CHECK((uint64_t)rscale_dim(1024, 24) * rscale_dim(544, 24) * 16u < 0x7fffffffu);   /* stride-padded F32 target */
	CHECK(rscale_coord(960, 32) == 7680 && rscale_coord(-960, 32) == -7680);
	printf("render_scale: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
