/* Senran v103: within-batch exact dedup of verbatim vertex/index ring
 * copies (pure table, host-tested). Crowded frames re-copy the same large
 * guest streams several times into the same batch (shared character/effect
 * geometry); each repeat costs a memcpy plus its share of the batch's one
 * ring upload. An entry remembers where this batch already placed those
 * exact guest bytes; the caller memcmps the guest bytes against the ring
 * snapshot before reusing, so a mutated buffer can never alias stale data.
 * The table is reset at every batch flush: reuse never crosses a submit,
 * so the batch upload range/fence still covers the reused region via the
 * first occurrence's draw. No visual change: identical bytes, same offsets
 * semantics, only fewer copies. RECOMP_RING_DEDUP=0 disables. */
#pragma once
#include <stdint.h>
#include <string.h>

#define RING_DEDUP_ENTRIES 1024
#define RING_DEDUP_SLOTS 2048   /* power of two, load <= 1/2 */

typedef struct {
	uint32_t src;      /* guest address */
	uint32_t bytes;
	uint32_t ring_off; /* bytes into its ring */
	uint8_t kind;      /* 0 vertex stream, 1 index */
	uint8_t isize;     /* index element size (kind 1), else 0 */
	uint8_t set;
} RingDedupEntry;

typedef struct {
	RingDedupEntry e[RING_DEDUP_ENTRIES];
	int16_t slot[RING_DEDUP_SLOTS];   /* entry index + 1, 0 = empty */
	int n;
} RingDedup;

static inline void ring_dedup_reset(RingDedup *t) {
	memset(t->slot, 0, sizeof t->slot);
	t->n = 0;
}

static inline uint32_t ring_dedup_hash(uint32_t src, uint32_t bytes, int kind, int isize) {
	uint32_t h = src * 2654435761u ^ bytes * 40503u ^ (uint32_t)(kind * 131 + isize * 17);
	h ^= h >> 16; h *= 2246822519u; h ^= h >> 13;
	return h & (RING_DEDUP_SLOTS - 1);
}

/* Entry for this exact key, or NULL. Caller must still memcmp content. */
static inline const RingDedupEntry *ring_dedup_find(const RingDedup *t, uint32_t src, uint32_t bytes, int kind, int isize) {
	uint32_t h = ring_dedup_hash(src, bytes, kind, isize);
	for (int i = 0; i < RING_DEDUP_SLOTS; i++) {
		int16_t v = t->slot[(h + i) & (RING_DEDUP_SLOTS - 1)];
		if (!v) return 0;
		const RingDedupEntry *e = &t->e[v - 1];
		if (e->src == src && e->bytes == bytes && e->kind == kind && e->isize == isize) return e;
	}
	return 0;
}

/* Remember a placement. Same key replaces (newest snapshot wins); a full
 * table simply stops learning until the next batch reset. */
static inline void ring_dedup_put(RingDedup *t, uint32_t src, uint32_t bytes, int kind, int isize, uint32_t ring_off) {
	uint32_t h = ring_dedup_hash(src, bytes, kind, isize);
	for (int i = 0; i < RING_DEDUP_SLOTS; i++) {
		uint32_t s = (h + i) & (RING_DEDUP_SLOTS - 1);
		int16_t v = t->slot[s];
		if (v) {
			RingDedupEntry *e = &t->e[v - 1];
			if (e->src == src && e->bytes == bytes && e->kind == kind && e->isize == isize) {
				e->ring_off = ring_off; return;
			}
			continue;
		}
		if (t->n >= RING_DEDUP_ENTRIES) return;
		RingDedupEntry *e = &t->e[t->n];
		e->src = src; e->bytes = bytes; e->ring_off = ring_off;
		e->kind = (uint8_t)kind; e->isize = (uint8_t)isize; e->set = 1;
		t->slot[s] = (int16_t)(t->n + 1);
		t->n++;
		return;
	}
}
