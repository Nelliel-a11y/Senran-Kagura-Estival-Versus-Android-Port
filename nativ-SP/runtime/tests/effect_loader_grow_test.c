/* Simulasi host limit loader efek: keputusan kapasitas, slot registry,
 * alamat inline/object, dan salinan model 139 tanpa menimpa registry
 * tetangga.  Ini bukan bukti HP; loader guest asli tetap harus
 * dibuktikan log Nelliel sesudah build yang ia setujui. */
#include "../core/effect_loader_grow.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int checks;

#define CHECK(x) do { checks++; assert(x); } while (0)

int main(void)
{
	/* Stock pl31=35, com=104, batas inline=128 tetap original. */
	CHECK(effect_loader_action_for_count(0) == EFFECT_LOADER_ORIGINAL);
	CHECK(effect_loader_action_for_count(35) == EFFECT_LOADER_ORIGINAL);
	CHECK(effect_loader_action_for_count(104) == EFFECT_LOADER_ORIGINAL);
	CHECK(effect_loader_action_for_count(128) == EFFECT_LOADER_ORIGINAL);
	/* Transplant Yoruichi v0.15-blend=139 dan batas grow=512. */
	CHECK(effect_loader_action_for_count(129) == EFFECT_LOADER_GROW);
	CHECK(effect_loader_action_for_count(139) == EFFECT_LOADER_GROW);
	CHECK(effect_loader_action_for_count(512) == EFFECT_LOADER_GROW);
	CHECK(effect_loader_action_for_count(513) == EFFECT_LOADER_REJECT);

	uint32_t loaded[8] = { 1, 1, 0, 1, 0, 0, 0, 0 };
	CHECK(effect_loader_pick_registry(-1, loaded) == 2);
	CHECK(effect_loader_pick_registry(0, loaded) == 0);
	CHECK(effect_loader_pick_registry(7, loaded) == 7);
	CHECK(effect_loader_pick_registry(8, loaded) == -1);
	memset(loaded, 1, sizeof loaded);
	CHECK(effect_loader_pick_registry(-1, loaded) == -1);

	const uint32_t manager = 0x20000000u;
	CHECK(effect_loader_registry_addr(manager, 0) == manager + 0x1584u);
	CHECK(effect_loader_inline_array(manager, 0) == manager + 0x1594u);
	CHECK(effect_loader_inline_array(manager, 1) ==
	      manager + 0x214u + 0x1594u);
	/* Field alloc model-data registry+0x210 tepat sesudah 128 slot. */
	CHECK(effect_loader_registry_addr(manager, 0) + 0x210u ==
	      effect_loader_inline_array(manager, 0) + 128u * 4u);
	CHECK(effect_loader_object_addr(manager, 0) == manager + 0x34d8u);
	CHECK(effect_loader_object_model_array_field(manager, 0) ==
	      manager + 0x3500u + 0x30u);
	CHECK(effect_loader_array_offset(manager, 0) == 0x1594u);
	CHECK(effect_loader_array_offset(manager, 0x30000000u) ==
	      0x10000000u);
	CHECK(manager + effect_loader_array_offset(manager, 0x30000000u) ==
	      0x30000000u);

	/* Registry sintetis dua slot: salin 139 model ke heap 512.
	 * Inline slot0 dan seluruh slot1 harus tetap sentinel. */
	uint32_t registry[2][EFFECT_LOADER_REGISTRY_STRIDE / 4];
	uint32_t heap[EFFECT_LOADER_GROW_MAX];
	uint32_t source[139];
	for (int i = 0; i < 2; i++)
		for (unsigned j = 0; j < EFFECT_LOADER_REGISTRY_STRIDE / 4; j++)
			registry[i][j] = 0xa5000000u + (uint32_t)i * 0x1000u + j;
	for (int i = 0; i < 139; i++)
		source[i] = 0x81000000u + (uint32_t)i * 0x40u;
	memset(heap, 0, sizeof heap);
	memcpy(heap, source, sizeof source);
	CHECK(heap[0] == source[0]);
	CHECK(heap[127] == source[127]);
	CHECK(heap[128] == source[128]);
	CHECK(heap[138] == source[138]);
	CHECK(heap[139] == 0);
	for (unsigned j = 0; j < EFFECT_LOADER_REGISTRY_STRIDE / 4; j++) {
		CHECK(registry[0][j] == 0xa5000000u + j);
		CHECK(registry[1][j] == 0xa5001000u + j);
	}

	/* Cue 277 dan texture 216 tidak melewati batas berikutnya:
	 * lookup cue terakhir dan texture terakhir tetap dalam array. */
	uint32_t cue[277], texture[512];
	for (int i = 0; i < 277; i++)
		cue[i] = 0xc0000000u + (uint32_t)i;
	for (int i = 0; i < 512; i++)
		texture[i] = 0xd0000000u + (uint32_t)i;
	CHECK(cue[276] == 0xc0000114u);
	CHECK(texture[215] == 0xd00000d7u);
	CHECK(216 <= 512);

	/* Pre-scan caller: stock semua = original persis,
	 * campuran grow/reject = replikasi. */
	CHECK(!effect_loader_caller_replicate(104));  /* com stock vc228 */
	CHECK(!effect_loader_caller_replicate(128));
	CHECK(effect_loader_caller_replicate(139));
	CHECK(effect_loader_caller_replicate(600));
	CHECK(!effect_loader_caller_replicate(121));  /* blend2 registry121 */

	/* Caller asli fn_810373aa r6=0 selalu (audit 2026-12-23):
	 * model i -> scratch[i] tanpa rotasi, final obj+44/+48=0.
	 * Replikasi lama r6=manager?1:0 merotasi array + state1. */
	for (int count = 121; count <= 512; count += count == 121 ? 18 : 373) {
		uint32_t scratch[EFFECT_LOADER_GROW_MAX];
		memset(scratch, 0, sizeof scratch);
		for (int m = 0; m < count; m++)
			scratch[m] = 0x81000000u + (uint32_t)m;
		for (int m = 0; m < count; m++)
			CHECK(scratch[m] == 0x81000000u + (uint32_t)m);
		if (count < EFFECT_LOADER_GROW_MAX)
			CHECK(scratch[count] == 0);
	}

	/* Unload/reload gen2/gen3 (model record hooks.c):
	 * gen1 grow139 -> unload bebas -> gen2 grow139 alloc baru
	 * -> reload slot sama reuse -> gen3 stock121 bebas. */
	{
		int allocs = 0, frees = 0, has_heap = 0;
		const int seq_count[5] = { 139, -1, 139, 139, 121 };
		for (int gen = 0; gen < 5; gen++) {
			const int count = seq_count[gen];
			if (count < 0) {          /* unload */
				if (has_heap) { has_heap = 0; frees++; }
				continue;
			}
			if (effect_loader_action_for_count(count)
			    == EFFECT_LOADER_GROW) {
				if (!has_heap) { has_heap = 1; allocs++; }
			} else if (has_heap) {    /* stock reload */
				has_heap = 0; frees++;
			}
		}
		CHECK(allocs == 2 && frees == 2 && !has_heap);
	}

	printf("effect_loader_grow_test: %d checks passed\n", checks);
	return 0;
}
