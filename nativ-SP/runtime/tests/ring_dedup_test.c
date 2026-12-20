#include <stdio.h>
#include <string.h>
#include "../gfx/ring_dedup.h"
static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
int main(void) {
	static RingDedup t;
	ring_dedup_reset(&t);
	CHECK(ring_dedup_find(&t, 0x1000, 65536, 0, 0) == 0);
	ring_dedup_put(&t, 0x1000, 65536, 0, 0, 4096);
	const RingDedupEntry *e = ring_dedup_find(&t, 0x1000, 65536, 0, 0);
	CHECK(e && e->ring_off == 4096);
	/* key is exact: size, kind and isize all matter */
	CHECK(ring_dedup_find(&t, 0x1000, 32768, 0, 0) == 0);
	CHECK(ring_dedup_find(&t, 0x1000, 65536, 1, 2) == 0);
	ring_dedup_put(&t, 0x1000, 65536, 1, 2, 8192);
	e = ring_dedup_find(&t, 0x1000, 65536, 1, 2);
	CHECK(e && e->ring_off == 8192);
	e = ring_dedup_find(&t, 0x1000, 65536, 0, 0);
	CHECK(e && e->ring_off == 4096);
	/* same key replaces with the newest snapshot */
	ring_dedup_put(&t, 0x1000, 65536, 0, 0, 16384);
	e = ring_dedup_find(&t, 0x1000, 65536, 0, 0);
	CHECK(e && e->ring_off == 16384 && t.n == 2);
	/* reset (batch flush) forgets everything */
	ring_dedup_reset(&t);
	CHECK(t.n == 0 && ring_dedup_find(&t, 0x1000, 65536, 0, 0) == 0);
	/* many entries: all findable, table caps without corruption */
	for (int i = 0; i < 3000; i++)
		ring_dedup_put(&t, 0x10000 + (uint32_t)i * 0x1000, 16384 + (uint32_t)i, 0, 0, (uint32_t)i * 4);
	CHECK(t.n == RING_DEDUP_ENTRIES);
	int found = 0;
	for (int i = 0; i < RING_DEDUP_ENTRIES; i++) {
		e = ring_dedup_find(&t, 0x10000 + (uint32_t)i * 0x1000, 16384 + (uint32_t)i, 0, 0);
		if (e && e->ring_off == (uint32_t)i * 4) found++;
	}
	CHECK(found == RING_DEDUP_ENTRIES);
	/* content gate the caller applies: mutated bytes must not match */
	static uint8_t guest[64], snap[64];
	memset(guest, 7, sizeof guest); memset(snap, 7, sizeof snap);
	CHECK(memcmp(guest, snap, sizeof guest) == 0);
	guest[63] = 8;
	CHECK(memcmp(guest, snap, sizeof guest) != 0);
	printf("ring_dedup: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
