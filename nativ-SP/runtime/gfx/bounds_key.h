/*
 * bounds_key.h -- key mixing for the clip-bounds cache (gfx_soft.c
 * clip_bounds, the HUD classifier's per-draw cost).
 *
 * vc215 G85 log: hud 5.96 ms/frame median in record stats (draws>=200),
 * the largest single slice of pass_ms 12.84. The old key fetched all 16
 * sampled vertices into PA records first (gfx_fetch_vertex_pa memsets a
 * ~2 KB UsseInst per sample, then converts every attribute) and hashed
 * 16 x npa PA words plus the 256 SA words -- before the cache lookup, so
 * even a hit paid 16 fetches, and a miss that the w-early-exit would
 * decide on sample 1 still fetched all 16.
 *
 * The PA record is a deterministic function of the vertex layout (fixed
 * by vprog, already in the key), the attribute descriptors, the sampled
 * index values and the raw guest bytes those attributes read. Hashing
 * those inputs directly is therefore the same key up to the same 64-bit
 * collision class: equal raw inputs => equal PA => equal bounds; raw
 * inputs that differ only where the fetch conversion is many-to-one
 * (an unused attribute, a normalised-format rounding) miss and
 * recompute the identical bounds. The fetch itself then happens only
 * on a miss, one sample at a time, so the early exit also skips the
 * remaining fetches. RECOMP_HUD_BOUNDS_RAWKEY=0 in gfx_soft.c restores
 * the PA-word key (fetch-all) for bisect; results are identical either
 * way, only the key values differ (the cache is process-local).
 *
 * SA words are mixed sparse (zero pairs skipped, position mixed for
 * nonzero pairs): most of the 256 words are zero, and a word moving
 * position or becoming nonzero still changes the key.
 */
#ifndef BOUNDS_KEY_H
#define BOUNDS_KEY_H
#include <stdint.h>
#include <string.h>

static inline uint64_t bounds_mix64(uint64_t h, uint64_t x) {
	h ^= x; h *= 0x9e3779b97f4a7c15ull; h ^= h >> 29;
	return h;
}
/* every word included, pairs at a time (the old mix_words) */
static inline uint64_t bounds_mix_words(uint64_t h, const void *p, size_t words) {
	const uint32_t *q = (const uint32_t *)p; size_t i = 0;
	for (; i + 1 < words; i += 2) h = bounds_mix64(h, (uint64_t)q[i] | ((uint64_t)q[i + 1] << 32));
	if (i < words) h = bounds_mix64(h, q[i]);
	return h;
}
/* zero pairs skipped; a nonzero pair mixes its position, so moving a
 * value to another word (or zero<->nonzero anywhere) changes the key */
static inline uint64_t bounds_mix_words_sparse(uint64_t h, const void *p, size_t words) {
	const uint32_t *q = (const uint32_t *)p; size_t i = 0;
	h = bounds_mix64(h, (uint64_t)words ^ 0x535041525345ull);
	for (; i + 1 < words; i += 2) {
		uint64_t v = (uint64_t)q[i] | ((uint64_t)q[i + 1] << 32);
		if (v) h = bounds_mix64(h, v ^ ((uint64_t)i * 0xbf58476d1ce4e5b9ull));
	}
	if (i < words && q[i]) h = bounds_mix64(h, (uint64_t)q[i] ^ ((uint64_t)i * 0xbf58476d1ce4e5b9ull));
	return h;
}
/* raw guest bytes of one attribute of one sampled vertex */
static inline uint64_t bounds_mix_bytes(uint64_t h, const void *p, size_t n) {
	const uint8_t *q = (const uint8_t *)p;
	h = bounds_mix64(h, (uint64_t)n ^ 0x524157ull);
	while (n >= 8) { uint64_t v; memcpy(&v, q, 8); h = bounds_mix64(h, v); q += 8; n -= 8; }
	if (n) { uint64_t v = 0; memcpy(&v, q, n); h = bounds_mix64(h, v); }
	return h;
}
/* SceGxmAttributeFormat component size (gfx_soft.c attr_comp's table) */
static inline int bounds_attr_byte_size(uint8_t fmt) {
	switch (fmt) { case 9: case 10: return 4; case 6: case 3: case 7: case 2: case 8: return 2; default: return 1; }
}
/* bytes the fetch reads for one attribute: typed conversion reads up to
 * 4 components, the untyped raw copy reads comps*size capped at 16 --
 * this covers both (a superset only ever costs an extra miss) */
static inline int bounds_attr_raw_bytes(uint8_t fmt, uint8_t comps) {
	int n = (int)comps * bounds_attr_byte_size(fmt);
	return n > 16 ? 16 : n;
}
#endif
