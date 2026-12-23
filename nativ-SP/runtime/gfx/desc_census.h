/* Descriptor-layout census (diagnostic only, record-stats gated in
 * gfx_gpu.c): how many distinct SDL_GPU descriptor layouts the issued
 * draws actually use, how often the layout switches between consecutive
 * draws, and how concentrated draws are in the top layouts. This is the
 * evidence needed before any layout-unification / descriptor-cache work:
 * if distinct is small and same-as-previous is high, SDL's per-pipeline
 * descriptor-set rebuild is already mostly avoided by the existing
 * bind memos; if switches/fr is high with few layouts, unifying the
 * counts (padding samplers/storage/uniforms to a common layout) could
 * cut set rebuilds on pipeline switches. No behaviour change: counters
 * only, and only while Diagnostik/record-stats is on.
 *
 * A layout key packs the counts SDL_CreateGPUShader was given (make_shader:
 * num_samplers / num_storage_buffers / num_uniform_buffers per stage)
 * plus the fragment framebuffer-fetch sampler and fp_disabled (null
 * fragment shader: no fragment descriptors at all). Uniform counts are
 * the caller's reconstruction (uniform_slim ? motion?4:2 : motion?2:1);
 * the census compares layouts, it does not need SDL's internals.
 * Pure logic, checked by runtime/tests/desc_census_test.c. */
#ifndef DESC_CENSUS_H
#define DESC_CENSUS_H
#include <stdint.h>
#include <string.h>

static inline uint32_t desc_layout_key(int vs_smp, int vs_storage, int vs_uniform,
                                       int fs_smp, int fs_storage, int fs_uniform,
                                       int fetch, int fp_disabled) {
	uint32_t k = 0;
	k |= (uint32_t)(vs_smp < 0 ? 0 : vs_smp > 31 ? 31 : vs_smp);
	k |= (uint32_t)(vs_storage < 0 ? 0 : vs_storage > 7 ? 7 : vs_storage) << 5;
	k |= (uint32_t)(vs_uniform < 0 ? 0 : vs_uniform > 7 ? 7 : vs_uniform) << 8;
	k |= (uint32_t)(fs_smp < 0 ? 0 : fs_smp > 31 ? 31 : fs_smp) << 11;
	k |= (uint32_t)(fs_storage < 0 ? 0 : fs_storage > 7 ? 7 : fs_storage) << 16;
	k |= (uint32_t)(fs_uniform < 0 ? 0 : fs_uniform > 7 ? 7 : fs_uniform) << 19;
	if (fetch) k |= 1u << 22;
	if (fp_disabled) k |= 1u << 23;
	return k ? k : 1u << 24;   /* 0 = empty slot in the table below */
}

#define DESC_CENSUS_SLOTS 256
typedef struct {
	uint32_t key[DESC_CENSUS_SLOTS];
	uint32_t count[DESC_CENSUS_SLOTS];
	uint64_t draws, switches, same_prev, overflow;
	uint32_t prev_key; int have_prev;
} DescCensus;

static inline void desc_census_reset(DescCensus *c) { memset(c, 0, sizeof *c); }

static inline void desc_census_note(DescCensus *c, uint32_t key) {
	c->draws++;
	if (c->have_prev) { if (key == c->prev_key) c->same_prev++; else c->switches++; }
	c->prev_key = key; c->have_prev = 1;
	uint32_t slot = (key * 2654435761u) >> 24;   /* top 8 bits: 256 slots */
	for (int probe = 0; probe < DESC_CENSUS_SLOTS; probe++) {
		uint32_t s = (slot + (uint32_t)probe) & (DESC_CENSUS_SLOTS - 1);
		if (c->key[s] == key) { c->count[s]++; return; }
		if (!c->key[s]) { c->key[s] = key; c->count[s] = 1; return; }
	}
	c->overflow++;   /* >256 distinct layouts in the window: counted, not stored */
}

typedef struct {
	uint64_t draws, switches, same_prev, overflow;
	int distinct;
	uint32_t top_key[3]; uint64_t top_count[3];
} DescCensusSnap;

static inline void desc_census_snapshot(const DescCensus *c, DescCensusSnap *out) {
	memset(out, 0, sizeof *out);
	out->draws = c->draws; out->switches = c->switches;
	out->same_prev = c->same_prev; out->overflow = c->overflow;
	for (int i = 0; i < DESC_CENSUS_SLOTS; i++) {
		if (!c->key[i]) continue;
		out->distinct++;
		uint64_t n = c->count[i];
		for (int t = 0; t < 3; t++) if (n > out->top_count[t]) {
			for (int u = 2; u > t; u--) { out->top_count[u] = out->top_count[u - 1]; out->top_key[u] = out->top_key[u - 1]; }
			out->top_count[t] = n; out->top_key[t] = c->key[i];
			break;
		}
	}
}
#endif
