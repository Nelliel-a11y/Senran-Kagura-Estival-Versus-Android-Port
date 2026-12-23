/*
 * hud_bounds_tex_index_test.c -- vc215 perf: HUD clip-bounds raw-input
 * cache key (runtime/gfx/bounds_key.h, gfx_soft.c clip_bounds) and the
 * 4-way texture hint index (runtime/gfx/tex_index.h, gfx_gpu.c
 * get_texture). Pure logic + work-model simulation from the vc215 G85
 * log; no GPU, no claim about phone FPS.
 *
 *   cc -O1 -Wall -I ../gfx hud_bounds_tex_index_test.c -o /tmp/hbti_test && /tmp/hbti_test
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "bounds_key.h"
#include "tex_index.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ---- bounds key: sensitivity of every input the PA fetch depends on ---- */
/* synthetic draw: 3 attrs (pos F32x3, uv F32x2, colour U8x4), stride 24,
 * 16 sampled indices, SA with a few nonzero words. Key built exactly as
 * gfx_soft.c clip_bounds builds it. */
typedef struct { uint16_t reg, offset; uint8_t format, comps; uint16_t stride; } Attr;
static uint64_t raw_key(const uint32_t sa[256], const Attr *at, int nattr,
                        const uint32_t *ix, const uint8_t *verts, int n) {
	uint64_t key = 0x84222325cbf29ce4ull ^ 0x1234u ^ ((uint64_t)600 << 20);
	key = bounds_mix_words_sparse(key ^ 0x5241574b4559ull, sa, 256);
	key = bounds_mix64(key, (uint64_t)(uint32_t)nattr | ((uint64_t)24 << 16));
	for (int i = 0; i < nattr; i++)
		key = bounds_mix64(key, (uint64_t)at[i].reg | ((uint64_t)at[i].offset << 16) |
		                   ((uint64_t)at[i].format << 32) | ((uint64_t)at[i].comps << 40) |
		                   ((uint64_t)at[i].stride << 48));
	for (int k = 0; k < n; k++) {
		key = bounds_mix64(key, ix[k]);
		for (int j = 0; j < nattr; j++)
			key = bounds_mix_bytes(key, verts + (size_t)ix[k] * at[j].stride + at[j].offset,
			                       (size_t)bounds_attr_raw_bytes(at[j].format, at[j].comps));
	}
	return key;
}
static void test_bounds_key(void) {
	static uint32_t sa[256]; sa[0] = 0x3f800000; sa[5] = 0x40000000; sa[40] = 7;
	Attr at[3] = { {0, 0, 9, 3, 24}, {4, 12, 9, 2, 24}, {8, 20, 0, 4, 24} };
	static uint8_t verts[64 * 24];
	for (int i = 0; i < 64 * 24; i++) verts[i] = (uint8_t)(i * 37 + 11);
	uint32_t ix[16]; for (int k = 0; k < 16; k++) ix[k] = (uint32_t)(k * 4);
	uint64_t base = raw_key(sa, at, 3, ix, verts, 16);
	CHECK(raw_key(sa, at, 3, ix, verts, 16) == base);          /* same inputs, same key */
	/* every SA word position matters, zero<->nonzero and moves */
	for (int p = 0; p < 256; p += 17) {
		sa[p] ^= 1; CHECK(raw_key(sa, at, 3, ix, verts, 16) != base); sa[p] ^= 1;
	}
	sa[41] = sa[40]; sa[40] = 0;
	CHECK(raw_key(sa, at, 3, ix, verts, 16) != base);          /* value moved one word */
	sa[40] = sa[41]; sa[41] = 0;
	/* sampled vertex bytes: pos, uv and colour bytes all matter */
	verts[0] ^= 1; CHECK(raw_key(sa, at, 3, ix, verts, 16) != base); verts[0] ^= 1;
	verts[12] ^= 1; CHECK(raw_key(sa, at, 3, ix, verts, 16) != base); verts[12] ^= 1;
	verts[20] ^= 1; CHECK(raw_key(sa, at, 3, ix, verts, 16) != base); verts[20] ^= 1;
	verts[60 * 24] ^= 1;                                       /* last sampled vertex (ix 60) */
	CHECK(raw_key(sa, at, 3, ix, verts, 16) != base); verts[60 * 24] ^= 1;
	verts[1 * 24] ^= 1;                                        /* unsampled vertex: key unchanged,
	                                                              exactly as the PA key behaved */
	CHECK(raw_key(sa, at, 3, ix, verts, 16) == base); verts[1 * 24] ^= 1;
	/* descriptors and indices matter */
	Attr at2[3]; memcpy(at2, at, sizeof at);
	at2[0].format = 8; CHECK(raw_key(sa, at2, 3, ix, verts, 16) != base);
	memcpy(at2, at, sizeof at); at2[1].offset = 8;
	CHECK(raw_key(sa, at2, 3, ix, verts, 16) != base);
	memcpy(at2, at, sizeof at); at2[2].reg = 9;
	CHECK(raw_key(sa, at2, 3, ix, verts, 16) != base);
	memcpy(at2, at, sizeof at); at2[0].stride = 32;
	CHECK(raw_key(sa, at2, 3, ix, verts, 16) != base);
	uint32_t ix2[16]; memcpy(ix2, ix, sizeof ix); ix2[3] = 13;
	CHECK(raw_key(sa, at, 3, ix2, verts, 16) != base);
	/* raw byte count covers typed (<=4 comps) and untyped (cap 16) reads */
	CHECK(bounds_attr_raw_bytes(9, 3) == 12);
	CHECK(bounds_attr_raw_bytes(9, 8) == 16);                   /* typed reads 16, untyped cap 16 */
	CHECK(bounds_attr_raw_bytes(0, 4) == 4);
	CHECK(bounds_attr_raw_bytes(0, 8) == 8);
	CHECK(bounds_attr_raw_bytes(8, 2) == 4);
	CHECK(bounds_attr_raw_bytes(9, 0) == 0);
	/* sparse vs dense SA mixing: both sensitive, sparse skips zero pairs
	 * (work counted in the simulation below, not asserted here) */
	CHECK(bounds_mix_words_sparse(1, sa, 256) != bounds_mix_words_sparse(1, (uint32_t[256]){0}, 256));
}

/* ---- work model: old fetch-all key vs raw key, vc215 G85 parameters ---- */
/* Log anchors: draws/frame 335, hud 5.96 ms/frame median (record stats,
 * draws>=200). Classify calls/frame is not in the log (non-depth-writing
 * presented draws that reach hud_classify); model 120/180/240 and report
 * the ratio, which is what transfers. Per call, bytes touched:
 *   old hit/miss key: 16 fetches (memset 1984 B UsseInst + convert) +
 *     hash (256 + 16*npa) words; miss adds interpreter runs.
 *   new hit key: sparse SA scan 256 words + raw hash 16*(24 B attrs);
 *     miss adds fetch+run per sample actually run (early exit ~1 for
 *     w!=1 blended 3D, 16 for HUD/full).
 * Setup+secondary per call and interpreter runs on a miss are unchanged
 * and excluded from both sides; the ratio therefore bounds only the
 * fetch+hash share of hud_ms. */
static void test_work_model(void) {
	const int npa = 24, samples = 16, attr_bytes = 24, inst_bytes = 1984;
	double old_key = samples * (inst_bytes + attr_bytes) + (256 + samples * npa) * 4.0;
	double new_hit = 256 * 4.0 + samples * attr_bytes;
	double new_miss_early = new_hit + 1 * (inst_bytes + attr_bytes);
	double new_miss_full = new_hit + samples * (inst_bytes + attr_bytes);
	printf("work model per classify call (bytes touched, fetch+hash only):\n");
	printf("  old key (hit or miss) %.0f B; new hit %.0f B (%.1fx less); new early miss %.0f B (%.1fx); new full miss %.0f B (%.2fx)\n",
	       old_key, new_hit, old_key / new_hit, new_miss_early, old_key / new_miss_early,
	       new_miss_full, old_key / new_miss_full);
	CHECK(old_key / new_hit > 20);
	CHECK(old_key / new_miss_early > 8);
	CHECK(new_miss_full < old_key * 1.1);   /* worst case ~parity, never much worse */
	/* blended frame: 60% hit, 30% early miss, 10% full miss (animated
	 * effects miss+early-exit, static HUD hits; assumption, labelled) */
	double blended = 0.6 * new_hit + 0.3 * new_miss_early + 0.1 * new_miss_full;
	printf("  blended 60/30/10 hit/early/full: %.0f B vs old %.0f B = %.1fx less fetch+hash work\n",
	       blended, old_key, old_key / blended);
	printf("  if fetch+hash is 50-80%% of hud 5.96 ms, saving ~= %.2f-%.2f ms/frame (simulation, not a phone claim)\n",
	       5.96 * 0.5 * (1 - blended / old_key), 5.96 * 0.8 * (1 - blended / old_key));
	CHECK(blended < old_key / 4);
}

/* ---- tex index: correctness + collision simulation ---- */
static uint32_t lcg_state = 0x1234567;
static uint32_t lcg(void) { lcg_state = lcg_state * 1664525u + 1013904223u; return lcg_state >> 8; }
static void test_tex_index(void) {
	static uint16_t tab[TEX_INDEX_SETS][TEX_INDEX_WAYS];
	/* store/lookup: a stored hint is found in its set; ways=1 keeps way 0 only */
	tex_index_store(tab, 0xdeadbeef, 42, 1);
	int found = 0;
	for (int w = 0; w < TEX_INDEX_WAYS; w++) found |= tab[tex_index_set(0xdeadbeef)][w] == 42;
	CHECK(found);
	tex_index_store(tab, 0xdeadbeef, 42, 1);   /* idempotent */
	int count42 = 0;
	for (int w = 0; w < TEX_INDEX_WAYS; w++) count42 += tab[tex_index_set(0xdeadbeef)][w] == 42;
	CHECK(count42 == 1);
	/* simulation: 800 live textures, 300 binds/frame x 300 frames,
	 * bind popularity skewed (texture i weight ~1/(i+8)). Old: direct
	 * 16384 slots. New: 4096x4. A bind scans the table (entries up to
	 * its position) when its hint was evicted. */
	enum { NTEX = 800, BINDS = 300, FRAMES = 300 };
	static uint32_t hash[NTEX];
	{ static const uint32_t fmts[3] = { 0x0c000000u, 0x12005000u, 0x0a000000u };
	  static const uint32_t sizes[4] = { 64, 128, 256, 512 };
	  uint32_t addr = 0x200000;
	  for (int i = 0; i < NTEX; i++) {   /* descriptor-like hash, as tex_key */
		addr += 0x4000u << (lcg() & 3);
		uint32_t w = sizes[lcg() & 3];
		hash[i] = addr * 0x9E3779B1u ^ fmts[lcg() % 3] * 0x85EBCA77u ^
		          ((w << 16) | w) * 0xC2B2AE3Du;
	  } }
	static uint16_t old_tab[16384];
	static uint16_t new_tab[TEX_INDEX_SETS][TEX_INDEX_WAYS];
	long old_scans = 0, old_entries = 0, new_scans = 0, new_entries = 0;
	/* cumulative weights for skewed picks */
	static double cum[NTEX]; double tot = 0;
	for (int i = 0; i < NTEX; i++) { tot += 1.0 / (i + 8); cum[i] = tot; }
	for (int fr = 0; fr < FRAMES; fr++) for (int b = 0; b < BINDS; b++) {
		double r = (lcg() & 0xffffff) / 16777216.0 * tot;
		int i = 0; while (i < NTEX - 1 && cum[i] < r) i++;
		uint32_t h = hash[i];
		unsigned oslot = (h ^ h >> 15) & 16383;
		if (old_tab[oslot] != (uint16_t)(i + 1)) { old_scans++; old_entries += i + 1; old_tab[oslot] = (uint16_t)(i + 1); }
		const uint16_t *set = new_tab[tex_index_set(h)];
		int hit = 0;
		for (int w = 0; w < TEX_INDEX_WAYS; w++) hit |= set[w] == (uint16_t)(i + 1);
		if (!hit) { new_scans++; new_entries += i + 1; tex_index_store(new_tab, h, (uint16_t)(i + 1), 1); }
	}
	printf("tex index sim (%d textures, %d binds/frame): old scans %.1f/frame (%.0f entries/frame), "
	       "4-way scans %.1f/frame (%.0f entries/frame)\n",
	       NTEX, BINDS, (double)old_scans / FRAMES, (double)old_entries / FRAMES,
	       (double)new_scans / FRAMES, (double)new_entries / FRAMES);
	CHECK(new_scans < old_scans);
	CHECK(new_entries < old_entries);
	/* adversarial: two hot textures, same old slot, alternating binds */
	uint32_t h1 = 0, h2 = 0;
	for (uint32_t a = 0x200000; !h2; a += 0x1000) {
		uint32_t h = a * 0x9E3779B1u ^ 0x0c000000u * 0x85EBCA77u ^ ((128u << 16) | 128u) * 0xC2B2AE3Du;
		if (!h1) h1 = h;
		else if (((h ^ h >> 15) & 16383) == ((h1 ^ h1 >> 15) & 16383) && h != h1) h2 = h;
	}
	static uint16_t adv_old[16384];
	static uint16_t adv_new[TEX_INDEX_SETS][TEX_INDEX_WAYS];
	long adv_old_scans = 0, adv_new_scans = 0;
	for (int b = 0; b < 1000; b++) {
		uint32_t h = b & 1 ? h2 : h1; uint16_t slot1 = (uint16_t)((b & 1) + 1);
		unsigned oslot = (h ^ h >> 15) & 16383;
		if (adv_old[oslot] != slot1) { adv_old_scans++; adv_old[oslot] = slot1; }
		const uint16_t *set = adv_new[tex_index_set(h)];
		int hit = 0;
		for (int w = 0; w < TEX_INDEX_WAYS; w++) hit |= set[w] == slot1;
		if (!hit) { adv_new_scans++; tex_index_store(adv_new, h, slot1, 1); }
	}
	printf("tex index adversarial pair (same old slot, 1000 alternating binds): old scans %ld, 4-way scans %ld\n",
	       adv_old_scans, adv_new_scans);
	CHECK(adv_old_scans == 1000);       /* every bind rescans: the bug */
	CHECK(adv_new_scans <= 2);          /* both hints stay resident */
}

int main(void) {
	test_bounds_key();
	test_work_model();
	test_tex_index();
	printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
