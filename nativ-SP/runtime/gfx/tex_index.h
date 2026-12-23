/*
 * tex_index.h -- the texture table's hint index (gfx_gpu.c get_texture).
 *
 * The hint was direct-mapped (16384 slots, one entry index per
 * descriptor hash): when two live textures hashed to the same slot,
 * every bind of the evicted one fell back to a linear scan of the whole
 * texture table (up to MAXTEX 4096 large entries, a cache miss per
 * stride) and re-stored its hint, evicting the other -- two hot
 * textures sharing a slot scanned on every bind, forever. vc215 G85
 * texhash_ms median 2.04 ms/frame at ~300 sampler binds/frame is far
 * above the fresh-path cost (one write-clock load) that the watch
 * design promises, and hint collisions + page re-checks are the two
 * paths that can spend it; this removes the collision half by
 * construction and counts both so the next log separates them.
 *
 * Same memory, 4-way set-associative (4096 sets x 4 ways of uint16
 * slot+1): a lookup checks the set's four hints (each still verified
 * by the caller's exact descriptor match, so a stale hint can never
 * return a wrong entry), a store takes an empty way or a
 * hash-determined victim. RECOMP_TEX_INDEX_4WAY=0 restricts lookup and
 * store to way 0 (the old direct-mapped behaviour on a 4096-slot
 * table) for bisect.
 */
#ifndef TEX_INDEX_H
#define TEX_INDEX_H
#include <stdint.h>

#define TEX_INDEX_SETS 4096
#define TEX_INDEX_WAYS 4

/* the set for a descriptor hash (the caller hashes data/format/size) */
static inline unsigned tex_index_set(uint32_t h) { return (h ^ h >> 15) & (TEX_INDEX_SETS - 1); }

/* ways to probe: 4, or 1 with the kill switch */
static inline int tex_index_ways(int four_way) { return four_way ? TEX_INDEX_WAYS : 1; }

/* store slot+1 for hash h; an existing identical hint is kept */
static inline void tex_index_store(uint16_t tab[TEX_INDEX_SETS][TEX_INDEX_WAYS],
                                   uint32_t h, uint16_t slot1, int four_way) {
	uint16_t *set = tab[tex_index_set(h)];
	int ways = tex_index_ways(four_way);
	for (int i = 0; i < ways; i++) if (set[i] == slot1) return;
	for (int i = 0; i < ways; i++) if (!set[i]) { set[i] = slot1; return; }
	set[(h >> 12) & (unsigned)(ways - 1)] = slot1;   /* deterministic victim */
}
#endif
