/*
 * shader_predict_test.c -- vc217: predicted-shader pass gate.
 *   cc -O1 -Wall -I ../gfx shader_predict_test.c -o /tmp/sp_test && /tmp/sp_test
 */
#include <stdio.h>
#include "shader_predict.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
	/* canonical varyings off: never (fragment not buildable alone) */
	CHECK(!shader_predict_default(0, 1, 1, 1, 1));
	/* Metal / NVIDIA: as upstream */
	CHECK(shader_predict_default(1, 1, 0, 0, 0));
	CHECK(shader_predict_default(1, 0, 1, 0, 0));
	/* vc217: Android Vulkan follows shader_prep */
	CHECK(shader_predict_default(1, 0, 0, 1, 1));
	CHECK(!shader_predict_default(1, 0, 0, 1, 0));
	/* desktop non-NVIDIA Vulkan: unchanged */
	CHECK(!shader_predict_default(1, 0, 0, 0, 1));
	/* vc217 first play: all shaders upfront only when prep+predict on,
	 * programs exist, and the first-time marker is absent */
	CHECK(shader_first_all_needed(1, 1, 325, 0));
	CHECK(!shader_first_all_needed(0, 1, 325, 0));
	CHECK(!shader_first_all_needed(1, 0, 325, 0));
	CHECK(!shader_first_all_needed(1, 1, 0, 0));
	CHECK(!shader_first_all_needed(1, 1, 325, 1));
	CHECK(shader_first_all_total(134, 104, 325, 3) == 134 + 104 + 325 * 4);
	CHECK(shader_first_all_total(-1, -2, -3, -4) == 0);
	/* states bound */
	CHECK(shader_predict_states_default(1) == 3);
	CHECK(shader_predict_states_default(0) == 5);
	printf("shader_predict_test: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
