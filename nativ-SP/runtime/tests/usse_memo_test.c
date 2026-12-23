/* Host sim: usse_get lookup memo state machine against a fake
 * guestwatch (page stamps + write clock, same contract as guestwatch.h:
 * protect returns the clock, a later write stamps a newer one,
 * unchanged(since) is false iff a page was stamped after since).
 * Proves: mutation at a reused address is never served stale, a hot
 * shared page / churning program disarms to the old hash path within
 * USSE_MEMO_BAD_MAX slow paths, and the battle gain model.
 * cc -std=c99 -Wall -Wextra -o /tmp/usse_memo_test usse_memo_test.c && /tmp/usse_memo_test */
#include <stdio.h>
#include <string.h>
#include "../gfx/usse_memo.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

/* fake guest memory: one program slot, bytes = hash stand-in */
static uint32_t fake_clock, fake_stamp, fake_hash, fake_size;
static long n_hash, n_protect, n_hit, n_dirty, n_false_dirty, n_disarm;
static uint32_t fake_protect(void) { n_protect++; return fake_clock; }
static int fake_unchanged(uint32_t since) { return fake_stamp <= since; }
static void fake_write(uint32_t hash, uint32_t size) {   /* guest/patcher write: stamp first */
	fake_stamp = ++fake_clock; fake_hash = hash; fake_size = size;
}
static void fake_write_same_page_other_data(void) { fake_stamp = ++fake_clock; }

/* one usse_get, mirroring usse.c's drive order; returns served hash */
static uint32_t sim_get(UsseMemo *m, int watch_on) {
	if (m->armed && watch_on) {
		if (fake_unchanged(m->wclock)) { usse_memo_note_hit(m); n_hit++; return m->last_hash; }
		uint32_t clock = fake_protect();
		n_hash++; n_dirty++;
		if (fake_hash == m->last_hash && fake_size == m->last_size) n_false_dirty++;
		n_disarm += usse_memo_note_hash(m, fake_hash, fake_size, clock, 1, 1);
		return fake_hash;
	}
	int protect = watch_on && usse_memo_want_protect(m);
	uint32_t clock = protect ? fake_protect() : 0;
	n_hash++;
	n_disarm += usse_memo_note_hash(m, fake_hash, fake_size, clock, protect, m->armed && !watch_on);
	return fake_hash;
}
static void reset(uint32_t hash, uint32_t size) {
	fake_clock = fake_stamp = 0; fake_hash = hash; fake_size = size;
	n_hash = n_protect = n_hit = n_dirty = n_false_dirty = n_disarm = 0;
}

int main(void) {
	UsseMemo m;
	/* static program: arm on 2nd sighting, then pure hits */
	reset(0xAAAA, 700); memset(&m, 0, sizeof m);
	CHECK(sim_get(&m, 1) == 0xAAAA && !m.armed && n_protect == 0);  /* 1st: no protect */
	CHECK(sim_get(&m, 1) == 0xAAAA && m.armed && n_protect == 1);   /* 2nd: arm */
	for (int i = 0; i < 100; i++) CHECK(sim_get(&m, 1) == 0xAAAA);
	CHECK(n_hit == 100 && n_hash == 2);

	/* patcher reuses the address for another program: never stale */
	fake_write(0xBBBB, 900);
	CHECK(sim_get(&m, 1) == 0xBBBB);          /* dirty -> rehash -> new program */
	CHECK(m.armed);                            /* re-armed on the new clock */
	for (int i = 0; i < 10; i++) CHECK(sim_get(&m, 1) == 0xBBBB);
	fake_write(0xAAAA, 700);                   /* ring wraps back */
	CHECK(sim_get(&m, 1) == 0xAAAA);

	/* size-only change also detected (stamp covers the header page) */
	fake_write(0xAAAA, 701);
	CHECK(sim_get(&m, 1) == 0xAAAA && m.last_size == 701);

	/* hot shared page: other data written between every get.
	 * Hits never happen, false-dirty streak disarms within BAD_MAX,
	 * then the old path: hash every time, zero protects. */
	reset(0xCCCC, 500); memset(&m, 0, sizeof m);
	sim_get(&m, 1); sim_get(&m, 1); CHECK(m.armed);
	for (int i = 0; i < 20; i++) { fake_write_same_page_other_data(); CHECK(sim_get(&m, 1) == 0xCCCC); }
	CHECK(m.disarmed && n_disarm == 1);
	CHECK(n_protect <= 1 + USSE_MEMO_BAD_MAX);
	long p0 = n_protect;
	for (int i = 0; i < 10; i++) sim_get(&m, 1);
	CHECK(n_protect == p0);                    /* disarmed: no more protect/fault cycles */

	/* churning program (new bytes every sighting, never arms) */
	reset(1, 500); memset(&m, 0, sizeof m);
	for (uint32_t i = 1; i <= 20; i++) { fake_write(i, 500); CHECK(sim_get(&m, 1) == i); }
	CHECK(m.disarmed && n_protect <= USSE_MEMO_BAD_MAX + 1);

	/* dirty once a frame but hit many times: stays armed (profitable) */
	reset(0xDDDD, 700); memset(&m, 0, sizeof m);
	sim_get(&m, 1); sim_get(&m, 1);
	for (int fr = 0; fr < 30; fr++) {
		fake_write_same_page_other_data();
		CHECK(sim_get(&m, 1) == 0xDDDD);       /* 1 dirty rehash */
		for (int i = 0; i < 20; i++) sim_get(&m, 1);   /* 20 hits reset the streak */
	}
	CHECK(m.armed && !m.disarmed);

	/* watch off / broken: exact old path, never arms, no protect */
	reset(0xEEEE, 700); memset(&m, 0, sizeof m);
	for (int i = 0; i < 10; i++) CHECK(sim_get(&m, 0) == 0xEEEE);
	CHECK(!m.armed && n_protect == 0 && n_hash == 10);
	/* watch breaks while armed: next get rehashes and disarms */
	reset(0xEEEE, 700); memset(&m, 0, sizeof m);
	sim_get(&m, 1); sim_get(&m, 1); CHECK(m.armed);
	CHECK(sim_get(&m, 0) == 0xEEEE && m.disarmed);

	/* battle gain model (vc202 G85): 345 draws/fr, 2 usse_get/draw,
	 * avg GXP 734 B, programs repeat within the frame (character parts
	 * share vp/fp). Model 24 distinct programs cycled per frame, static
	 * bytes: hash bytes avoided after warm-up. */
	{
		enum { NPROG = 24, FRAMES = 120, GETS = 690 };
		static UsseMemo tab[NPROG];
		memset(tab, 0, sizeof tab);
		long hits = 0, hashes = 0;
		for (int fr = 0; fr < FRAMES; fr++)
			for (int i = 0; i < GETS; i++) {
				int p = (i * 7) % NPROG;       /* interleaved repeats */
				reset(0x1000 + (uint32_t)p, 734);   /* per-slot fake: stamp/clock reset is
				                                     * fine, bytes never change in this model */
				uint32_t before_h = (uint32_t)n_hash, before_hit = (uint32_t)n_hit;
				CHECK(sim_get(&tab[p], 1) == 0x1000u + (uint32_t)p);
				hashes += (long)(n_hash - before_h); hits += (long)(n_hit - before_hit);
			}
		double avoided_kb_fr = (double)hits * 734.0 / FRAMES / 1024.0;
		printf("battle model: %d gets/fr, hits %.0f/fr, hashes %.1f/fr, hash avoided %.0f KiB/fr\n",
		       GETS, (double)hits / FRAMES, (double)hashes / FRAMES, avoided_kb_fr);
		CHECK(hits > (long)FRAMES * GETS * 9 / 10);   /* >90% of lookups skip the hash */
	}

	printf(fails ? "usse_memo_test: %d FAIL\n" : "usse_memo_test: all ok\n", fails);
	return fails != 0;
}
