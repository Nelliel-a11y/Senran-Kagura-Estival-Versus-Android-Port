/* usse_get lookup memo state machine (pure logic; usse.c drives it with
 * guestwatch page stamps, runtime/tests/usse_memo_test.c simulates it).
 *
 * usse_get re-hashes the whole GXP on every call (~734 B average in the
 * vc202 G85 log, ~376 calls/presented frame in battle = ~0.27 MB hashed
 * per frame) because the shader patcher reuses addresses for different
 * programs. The memo validates by guestwatch generation instead: the
 * pages under an armed program are read-only, so any write to them
 * stamps a newer clock (guestwatch.h's invariant) and the next lookup
 * falls back to the exact old hash path. Unchanged stamp => the bytes
 * are byte-identical to the ones hashed when armed. That is the same
 * validation the texture cache and the mapped index cache (v105) use.
 *
 * Admission + circuit breaker keep the failure modes bounded:
 * - a program arms only on its SECOND sighting with identical hash
 *   (one-sighting programs never pay a protect);
 * - every slow path that does not end in a hit (dirty stamp, changed
 *   bytes on the speculative protect, false dirty from a hot shared
 *   page) counts toward a streak; 4 in a row disarms the entry for
 *   good and it returns to the old hash-every-time path. A hit resets
 *   the streak, so a program dirtied once a frame but hit many times
 *   a frame stays armed (the census counters show that trade).
 * Worst case per entry is therefore ~4 protect+fault cycles, ever,
 * after which behaviour is exactly the pre-memo path. */
#ifndef USSE_MEMO_H
#define USSE_MEMO_H
#include <stdint.h>

#define USSE_MEMO_BAD_MAX 4
typedef struct {
	uint32_t wclock;      /* guestwatch clock when armed (protect, before the hash) */
	uint32_t last_hash, last_size;
	uint8_t armed, disarmed, sightings, bad_streak;
} UsseMemo;

/* Protect before hashing this lookup? Armed entries are checked with
 * gwatch_unchanged first and only reach the hash path when dirty, so
 * for them this is the re-arm protect; unarmed entries protect
 * speculatively from the second sighting on. */
static inline int usse_memo_want_protect(const UsseMemo *m) {
	return !m->disarmed && (m->armed || m->sightings >= 1);
}
static inline void usse_memo_note_hit(UsseMemo *m) { m->bad_streak = 0; }

/* After a hash on the slow path. clock/can_arm: the protect taken
 * BEFORE the hash (can_arm 0 = no protect / watch broken). was_dirty:
 * the entry was armed and its stamp had moved. Returns 1 when this
 * call disarmed the entry (for the census counter). */
static inline int usse_memo_note_hash(UsseMemo *m, uint32_t hash, uint32_t size,
                                      uint32_t clock, int can_arm, int was_dirty) {
	if (m->disarmed) return 0;
	int same = m->sightings >= 1 && hash == m->last_hash && size == m->last_size;
	if (was_dirty) {
		/* armed but stamped: re-arm on the new clock unless the
		 * streak says this page is too hot / the program churns */
		if (++m->bad_streak >= USSE_MEMO_BAD_MAX || !can_arm) {
			m->armed = 0; m->disarmed = 1; return 1;
		}
		m->wclock = clock; m->last_hash = hash; m->last_size = size;
		if (m->sightings < 2) m->sightings = 2;
		return 0;
	}
	if (same && can_arm) {   /* second identical sighting: arm */
		m->armed = 1; m->wclock = clock; m->bad_streak = 0;
		if (m->sightings < 2) m->sightings = 2;
		return 0;
	}
	/* first sighting, changed bytes, or no watch: record and count a
	 * wasted speculative protect against the streak */
	if (m->sightings >= 1 && can_arm && ++m->bad_streak >= USSE_MEMO_BAD_MAX) {
		m->armed = 0; m->disarmed = 1; m->last_hash = hash; m->last_size = size;
		return 1;
	}
	m->sightings = 1; m->last_hash = hash; m->last_size = size;
	return 0;
}
#endif
