/* Senran Kualitas mob rendah (mob_low): pure classification/matching logic,
 * checked by runtime/tests/mob_low_test.c without a GPU.
 *
 * Program pairs from the eboot shader table (24-byte entries
 * [vprog][fprog][0][tag][ptr][flags]; hashes are usse_gxp_hash of the GXP
 * bytes, verified against elf/eboot.bin.elf 2026-12-21):
 *   EN00 body    flags 0x24f  bfc7d795/658665d2
 *   EN00 body    flags 0x64f  4723bae0/58098bf1
 *   EN00 outline flags 0x424f fa0918c5/81926ac7  (shared SKC0/CSB0/HRH0/...)
 *   EN00 outline flags 0x464f 2377e818/358cda0f  (shared SKC0/CSB0/...)
 * v193 registered only the 0x64f body pair and mistook the HRH0 (hair)
 * body pair f3530ad5/10008837 for the second EN00 body, so zako drawn
 * with the 0x24f body variant never registered and the geometry match
 * could never fire: mob-outline-skipped stayed 0 on the phone (vc200
 * G85 log, mob_low ON, no census line). Both EN00 body variants are
 * registered now; HRH0 is not (main-character hair must keep outline).
 *
 * The outline program pair is SHARED with the main character/bosses, so
 * an outline draw is a mob outline only when its geometry matches an
 * EN00 body draw from this or the previous presented frame. Three keys
 * are tried, strongest first: (indices+count+stream0), (indices+count),
 * (stream0+count). Same index buffer + count, or same vertex stream +
 * count, is the same model part; a main/boss part sharing either with a
 * zako part inside a 2-frame window would have to reuse the very same
 * guest allocation. Count alone is tracked only as a near-miss census
 * (diagnosis), never as a skip.
 *
 * vc203 log (2026-12-21): one window matched/skipped 6.8/fr (en00-body
 * 6.8/fr, outline-seen 25.2/fr), later crowded windows en00-body up to
 * 100/fr with outline-seen only 20-43/fr, matched 0 AND nearmiss 0.
 * Nearmiss 0 means no outline count equalled any body count in the
 * 2-frame window, which points at a merged outline draw (one outline
 * for several body parts, count = sum) vs split body parts in the
 * crowded scene -- not something to guess-skip (a main/boss outline
 * count could coincide). Two proven defects are fixed here instead:
 *  1. Slot entropy collapse: the old slot was key & 1023 of an FNV-style
 *     hash, whose low 10 bits depend ONLY on the low 10 bits of
 *     indices/count/stream0. Identical zako instances at an aligned
 *     stride (multiple of 0x400) therefore always collided in the
 *     direct-mapped table and evicted each other: in simulation only
 *     10 of 100 identical-zako body parts stayed matchable. Slots now
 *     use a splitmix-style mix of the full 64-bit key, and each table
 *     is 4-way set-associative (same 1024 entries). Skip criteria are
 *     unchanged (full key equality + 2-frame window), so main/boss
 *     safety is unchanged; only accidental evictions go away.
 *  2. No mismatch evidence: mob_low_match_ex now reports WHY an outline
 *     missed (stale geometry / indices-only / stream-only / both with a
 *     different count = merged-or-split signature / count-only / none)
 *     and mob_low_note_body returns live-collision evictions, so the
 *     next phone log separates merged-outline, address rotation
 *     (count-only + stale), and collisions instead of guessing.
 *     Indices-only/stream-only tables are census-only, never a skip.
 *  3. Merged outline (the crowded-scene root above): a TMD's submeshes
 *     share one vertex array and one triangles array (mod-tools
 *     FORMAT.md), body draws are per-submesh ranges of it, and the
 *     crowded outline-seen (~20/fr at en00-body 100/fr) fits one merged
 *     outline draw per zako TMD (indices = triangles base, count = sum
 *     of submesh counts) plus main-character outlines. An outline is
 *     therefore also a mob outline when its index range OVERLAPS a
 *     recent EN00 body draw's index range AND it shares a vertex-stream
 *     address with that body draw (merged or split, any count). Both
 *     identities must coincide: a main/boss outline has its own vertex
 *     and index allocations, so it would have to reuse the zako TMD's
 *     very buffers inside the 2-frame window to match. Sharing only a
 *     stream (arena base) or only overlapping indices never skips.
 *     Kill-switch: RECOMP_MOB_LOW_MERGED=0 in gfx_gpu.c disables only
 *     this criterion (geometry keys + census stay); mob_low OFF / pct 0
 *     remain the full rollback to original rendering.
 *
 * Percent (mob_low_pct, 0..100, default 100): the share of matched mob
 * outline draws skipped, spread evenly with a Bresenham accumulator
 * over the matched draws in draw order (50 = every second mob outline
 * draw skipped, 100 = all, 0 = none). Deterministic, no per-frame
 * randomness; bodies, main character and bosses are never touched. */
#ifndef MOB_LOW_H
#define MOB_LOW_H
#include <stdint.h>
#include <string.h>

static inline int mob_low_is_en00_body(uint32_t vh, uint32_t fh) {
	return (vh == 0xbfc7d795u && fh == 0x658665d2u) ||
	       (vh == 0x4723bae0u && fh == 0x58098bf1u);
}
/* vc218: EN00/zako vertex format stride is 56; playable/main/boss
 * clothes+outline samples are stride 48 (log 2026-12-21). Program
 * pairs alone are not identity: player clothes must never enter the
 * mob layer even if an allocation/geometry key collides. */
static inline int mob_low_stride_ok(uint32_t stride0) { return stride0 == 56; }
static inline int mob_low_is_outline(uint32_t vh, uint32_t fh) {
	return (vh == 0xfa0918c5u && fh == 0x81926ac7u) ||
	       (vh == 0x2377e818u && fh == 0x358cda0fu);
}
static inline int mob_low_pct_clamp(int pct) {
	return pct < 0 ? 0 : pct > 100 ? 100 : pct;
}
/* 1 = skip this matched mob outline draw at pct percent. */
static inline int mob_low_pct_take(int *acc, int pct) {
	pct = mob_low_pct_clamp(pct);
	if (pct <= 0) return 0;
	if (pct >= 100) return 1;
	*acc += pct;
	if (*acc >= 100) { *acc -= 100; return 1; }
	return 0;
}

#define MOB_LOW_KEY_N 1024
#define MOB_LOW_WAYS 4
#define MOB_LOW_SETS (MOB_LOW_KEY_N / MOB_LOW_WAYS)
/* tables: 0 full, 1 indices+count, 2 stream0+count (skip criteria);
 * 3 count, 4 indices-only, 5 stream0-only (mismatch census only) */
#define MOB_LOW_TABLES 6
/* recent EN00 body draws, for the merged-outline overlap criterion */
#define MOB_LOW_REC_N 1024
#define MOB_LOW_REC_STREAMS 16
typedef struct {
	uint32_t indices, count, idx_bytes;
	uint32_t stream[MOB_LOW_REC_STREAMS];
	uint8_t nstream;
	uint64_t frame;
} MobLowRec;
typedef struct {
	uint64_t key[MOB_LOW_TABLES][MOB_LOW_KEY_N];
	uint64_t frame[MOB_LOW_TABLES][MOB_LOW_KEY_N];
	MobLowRec rec[MOB_LOW_REC_N];
	uint32_t rec_head;
} MobLowTable;

/* mismatch reasons (mob_low_match_ex); only MOB_LOW_R_MATCH may skip */
enum {
	MOB_LOW_R_NONE = 0,   /* no relation to any recent EN00 body */
	MOB_LOW_R_MATCH,      /* geometry key matched this/previous frame */
	MOB_LOW_R_STALE,      /* geometry key seen, but >1 frame ago (rotation/window) */
	MOB_LOW_R_IDX_STREAM, /* indices AND stream0 seen, count differs (merged/split) */
	MOB_LOW_R_IDX,        /* indices seen, stream0/count differ */
	MOB_LOW_R_STREAM,     /* stream0 seen, indices/count differ */
	MOB_LOW_R_COUNT       /* count only (address rotation signature) */
};

static inline uint64_t mob_low_hash3(uint32_t a, uint32_t b, uint32_t c) {
	uint64_t h = 1469598103934665603ull;
	h = (h ^ a) * 1099511628211ull;
	h = (h ^ b) * 1099511628211ull;
	h = (h ^ c) * 1099511628211ull;
	return h ? h : 1;
}
/* splitmix64 finalizer: slot must depend on ALL key bits, not the low
 * 10 (aligned guest allocations share those; see header comment). */
static inline uint64_t mob_low_set(uint64_t k) {
	k ^= k >> 33; k *= 0xff51afd7ed558ccdull;
	k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ull;
	k ^= k >> 33;
	return k & (MOB_LOW_SETS - 1);
}
static inline void mob_low_keys(uint32_t indices, uint32_t count, uint32_t stream0,
                                uint64_t out[MOB_LOW_TABLES]) {
	out[0] = mob_low_hash3(indices, count, stream0);
	out[1] = mob_low_hash3(indices, count, 0x9e3779b9u);
	out[2] = mob_low_hash3(stream0, count, 0x85ebca6bu);
	out[3] = mob_low_hash3(count, 0xc2b2ae35u, 0);
	out[4] = mob_low_hash3(indices, 0x27d4eb2fu, 0);
	out[5] = mob_low_hash3(stream0, 0x165667b1u, 0);
}
/* 1 = placed by evicting a different still-live (this/previous frame)
 * key: a real collision. 0 = same key refreshed, empty or stale way. */
static inline int mob_low_note_key(MobLowTable *t, int table, uint64_t k, uint64_t frame) {
	uint64_t base = mob_low_set(k) * MOB_LOW_WAYS;
	int victim = -1;
	for (int w = 0; w < MOB_LOW_WAYS; w++) {
		uint64_t slot = base + (uint64_t)w;
		if (t->key[table][slot] == k) { t->frame[table][slot] = frame; return 0; }
		if (!t->key[table][slot] || frame - t->frame[table][slot] > 1) { victim = w; break; }
		if (victim < 0 || t->frame[table][slot] < t->frame[table][base + (uint64_t)victim])
			victim = w;
	}
	uint64_t slot = base + (uint64_t)victim;
	int collided = t->key[table][slot] && frame - t->frame[table][slot] <= 1;
	t->key[table][slot] = k; t->frame[table][slot] = frame;
	return collided;
}
/* Returns live-collision evictions across the 3 skip-criteria tables.
 * streams/nstream: all vertex-stream addresses of the body draw (the
 * outline may bind the shared vertex array at a different slot). */
static inline int mob_low_note_body_streams(MobLowTable *t, uint32_t indices, uint32_t count,
                                            const uint32_t *streams, int nstream,
                                            uint32_t idx_bytes, uint64_t frame) {
	uint32_t stream0 = nstream > 0 ? streams[0] : 0;
	uint64_t k[MOB_LOW_TABLES]; mob_low_keys(indices, count, stream0, k);
	int coll = 0;
	for (int i = 0; i < 3; i++) coll += mob_low_note_key(t, i, k[i], frame);
	mob_low_note_key(t, 3, k[3], frame);
	if (indices) mob_low_note_key(t, 4, k[4], frame);
	if (stream0) mob_low_note_key(t, 5, k[5], frame);
	if (indices && count) {
		MobLowRec *r = &t->rec[t->rec_head & (MOB_LOW_REC_N - 1)];
		t->rec_head++;
		r->indices = indices; r->count = count;
		r->idx_bytes = idx_bytes ? idx_bytes : 2;
		r->nstream = (uint8_t)(nstream < 0 ? 0 :
		                       nstream > MOB_LOW_REC_STREAMS ? MOB_LOW_REC_STREAMS : nstream);
		for (int i = 0; i < r->nstream; i++) r->stream[i] = streams[i];
		r->frame = frame;
	}
	return coll;
}
static inline int mob_low_note_body(MobLowTable *t, uint32_t indices, uint32_t count,
                                     uint32_t stream0, uint64_t frame) {
	return mob_low_note_body_streams(t, indices, count, &stream0, 1, 2, frame);
}
/* 1 = fresh (this/previous frame), -1 = present but stale, 0 = absent */
static inline int mob_low_find(const MobLowTable *t, int table, uint64_t k,
                               uint64_t frame, uint64_t *age) {
	uint64_t base = mob_low_set(k) * MOB_LOW_WAYS;
	for (int w = 0; w < MOB_LOW_WAYS; w++) {
		uint64_t slot = base + (uint64_t)w;
		if (t->key[table][slot] == k) {
			uint64_t a = frame - t->frame[table][slot];
			if (age) *age = a;
			return a <= 1 ? 1 : -1;
		}
	}
	return 0;
}
/* Merged/split outline: index range overlaps a recent EN00 body draw
 * AND a vertex-stream address is shared with it. 1 = fresh match,
 * -1 = such a body draw exists but is stale, 0 = none. Sanity caps
 * keep a bogus huge count from spanning unrelated allocations. */
static inline int mob_low_overlap(const MobLowTable *t, uint32_t indices, uint32_t count,
                                  const uint32_t *streams, int nstream,
                                  uint32_t idx_bytes, uint64_t frame, uint64_t *age) {
	if (!indices || !count || count > (1u << 20)) return 0;
	uint64_t o_lo = indices, o_hi = o_lo + (uint64_t)count * (idx_bytes ? idx_bytes : 2);
	int stale = 0; uint64_t best_age = ~(uint64_t)0;
	uint32_t n = t->rec_head < MOB_LOW_REC_N ? t->rec_head : MOB_LOW_REC_N;
	for (uint32_t i = 0; i < n; i++) {
		const MobLowRec *r = &t->rec[i];
		if (!r->indices || !r->count || r->count > (1u << 20)) continue;
		uint64_t b_lo = r->indices, b_hi = b_lo + (uint64_t)r->count * r->idx_bytes;
		/* vc218: partial overlap is not identity (adjacent/reused
		 * allocations, player clothes). Merged outline contains the
		 * body submesh range; split outline is contained by it. */
		if (!((o_lo <= b_lo && b_hi <= o_hi) || (b_lo <= o_lo && o_hi <= b_hi))) continue;
		int shared = 0;
		for (int a = 0; a < nstream && !shared; a++) {
			if (!streams[a]) continue;
			for (int b = 0; b < r->nstream; b++)
				if (streams[a] == r->stream[b]) { shared = 1; break; }
		}
		if (!shared) continue;
		uint64_t ag = frame - r->frame;
		if (ag <= 1) return 1;
		stale = 1; if (ag < best_age) best_age = ag;
	}
	if (stale && age) *age = best_age;
	return stale ? -1 : 0;
}
/* 1..3 = matched geometry-key strength (1 full), 4 = merged/split
 * overlap match, -1 = count-only near miss, 0 = no skip. *reason (if
 * non-NULL) gets a MOB_LOW_R_* census code; *stale_age (if non-NULL)
 * the smallest age for MOB_LOW_R_STALE. allow_overlap=0 is the
 * kill-switch for the merged criterion only. */
static inline int mob_low_match_streams(const MobLowTable *t, uint32_t indices, uint32_t count,
                                        const uint32_t *streams, int nstream,
                                        uint32_t idx_bytes, uint64_t frame, int allow_overlap,
                                        int *reason, uint64_t *stale_age) {
	uint32_t stream0 = nstream > 0 ? streams[0] : 0;
	uint64_t k[MOB_LOW_TABLES]; mob_low_keys(indices, count, stream0, k);
	uint64_t best_age = ~(uint64_t)0; int stale = 0;
	/* vc218: only the full geometry key (indices+count+stream0) may
	 * tag. Indices+count or stream+count alone can collide with
	 * player clothes (shared arena base / equal count); those tables
	 * are census-only now. Merged/split containment below remains. */
	{ uint64_t age = 0; int f = mob_low_find(t, 0, k[0], frame, &age);
	  if (f > 0) { if (reason) *reason = MOB_LOW_R_MATCH; return 1; }
	  if (f < 0) { stale = 1; if (age < best_age) best_age = age; } }
	if (allow_overlap) {
		uint64_t age = 0;
		int f = mob_low_overlap(t, indices, count, streams, nstream, idx_bytes, frame, &age);
		if (f > 0) { if (reason) *reason = MOB_LOW_R_MATCH; return 4; }
		if (f < 0) { stale = 1; if (age < best_age) best_age = age; }
	}
	if (stale) {
		if (reason) *reason = MOB_LOW_R_STALE;
		if (stale_age) *stale_age = best_age;
		return 0;
	}
	int idx = indices && mob_low_find(t, 4, k[4], frame, NULL) > 0;
	int str = stream0 && mob_low_find(t, 5, k[5], frame, NULL) > 0;
	if (idx && str) { if (reason) *reason = MOB_LOW_R_IDX_STREAM; return 0; }
	if (idx) { if (reason) *reason = MOB_LOW_R_IDX; return 0; }
	if (str) { if (reason) *reason = MOB_LOW_R_STREAM; return 0; }
	if (mob_low_find(t, 3, k[3], frame, NULL) > 0) {
		if (reason) *reason = MOB_LOW_R_COUNT;
		return -1;
	}
	if (reason) *reason = MOB_LOW_R_NONE;
	return 0;
}
static inline int mob_low_match_ex(const MobLowTable *t, uint32_t indices, uint32_t count,
                                   uint32_t stream0, uint64_t frame,
                                   int *reason, uint64_t *stale_age) {
	return mob_low_match_streams(t, indices, count, &stream0, 1, 2, frame, 1, reason, stale_age);
}
static inline int mob_low_match(const MobLowTable *t, uint32_t indices, uint32_t count,
                                uint32_t stream0, uint64_t frame) {
	return mob_low_match_ex(t, indices, count, stream0, frame, NULL, NULL);
}
#endif
