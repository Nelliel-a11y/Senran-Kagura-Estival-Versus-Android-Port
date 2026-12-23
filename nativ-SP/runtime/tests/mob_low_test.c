/* Host test: mob_low classification/matching/percent (no GPU).
 * cc -std=c99 -Wall -Wextra -o /tmp/mob_low_test mob_low_test.c && /tmp/mob_low_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../gfx/mob_low.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

int main(void) {
	/* eboot shader table pairs (verified vs elf/eboot.bin.elf) */
	CHECK(mob_low_is_en00_body(0xbfc7d795u, 0x658665d2u));   /* EN00 0x24f: v193 missed this */
	CHECK(mob_low_is_en00_body(0x4723bae0u, 0x58098bf1u));   /* EN00 0x64f */
	CHECK(!mob_low_is_en00_body(0xf3530ad5u, 0x10008837u));  /* HRH0 hair: must NOT register */
	CHECK(mob_low_is_outline(0xfa0918c5u, 0x81926ac7u));
	CHECK(mob_low_is_outline(0x2377e818u, 0x358cda0fu));
	CHECK(!mob_low_is_outline(0xbfc7d795u, 0x658665d2u));

	static MobLowTable t; memset(&t, 0, sizeof t);
	/* zako body part: indices 0x9000, count 300, stream0 0x8000, frame 10 */
	mob_low_note_body(&t, 0x9000, 300, 0x8000, 10);
	CHECK(mob_low_match(&t, 0x9000, 300, 0x8000, 10) == 1);  /* outline same frame, full key */
	CHECK(mob_low_match(&t, 0x9000, 300, 0x8000, 11) == 1);  /* outline first next frame */
	CHECK(mob_low_match(&t, 0x9000, 300, 0x8000, 12) == 0);  /* stale: 2 frames later */
	CHECK(mob_low_match(&t, 0x9000, 300, 0x8100, 10) <= 0); /* vc218 stream differs: no tag (player clothes guard) */
	CHECK(mob_low_match(&t, 0x9100, 300, 0x8000, 10) <= 0); /* vc218 indices differ: no tag (player clothes guard) */
	CHECK(mob_low_match(&t, 0x9100, 300, 0x8100, 10) == -1); /* count only: near miss, no skip */
	CHECK(mob_low_match(&t, 0x9100, 301, 0x8100, 10) == 0);  /* main/boss part: untouched */

	/* percent: exact share over matched draws, evenly spread */
	for (int pct = 0; pct <= 100; pct += 5) {
		int acc = 0, skipped = 0, n = 1000;
		for (int i = 0; i < n; i++) skipped += mob_low_pct_take(&acc, pct);
		CHECK(skipped == n * pct / 100);
	}
	CHECK(mob_low_pct_clamp(-5) == 0 && mob_low_pct_clamp(250) == 100);
	{ int acc = 0; CHECK(mob_low_pct_take(&acc, 50) == 0); CHECK(mob_low_pct_take(&acc, 50) == 1); }

	/* crowded battle sim: 40 zako parts/frame, outline before body,
	 * body variant 0x24f (the v193 blind spot), pct 100/50/0 */
	for (int pct = 100; pct >= 0; pct -= 50) {
		static MobLowTable bt; memset(&bt, 0, sizeof bt);
		int acc = 0; long skipped = 0, matched = 0;
		for (uint64_t frame = 0; frame < 120; frame++) {
			for (int i = 0; i < 40; i++) {   /* outlines first */
				uint32_t idx = 0x10000 + (uint32_t)i * 0x100, str = 0x20000 + (uint32_t)i * 0x100;
				if (mob_low_match(&bt, idx, 240 + (uint32_t)i, str, frame) > 0) {
					matched++; skipped += mob_low_pct_take(&acc, pct);
				}
			}
			for (int i = 0; i < 40; i++)     /* then EN00 0x24f bodies */
				if (mob_low_is_en00_body(0xbfc7d795u, 0x658665d2u))
					mob_low_note_body(&bt, 0x10000 + (uint32_t)i * 0x100,
					                  240 + (uint32_t)i, 0x20000 + (uint32_t)i * 0x100, frame);
			/* main character outline (shared program, own geometry): never matched */
			CHECK(mob_low_match(&bt, 0x777000, 999, 0x777100, frame) <= 0);
		}
		printf("pct %3d: matched %ld skipped %ld (%.1f/fr)\n", pct, matched, skipped, skipped / 120.0);
		if (pct == 100) CHECK(skipped == matched && matched > 4000);
		if (pct == 50) CHECK(skipped * 2 >= matched - 1 && skipped * 2 <= matched + 1);
		if (pct == 0) CHECK(skipped == 0);
	}

	/* ---- vc203 replay: crowded scene, merged outline ----
	 * Consistent with the vc203 log windows: en00-body 100/fr,
	 * outline-seen 25/fr (10 merged zako + 10 main + 5 boss),
	 * matched 0, nearmiss 0 under the old geometry-key-only logic.
	 * 10 zako TMDs x 10 submeshes (one vertex array + one triangles
	 * array each, FORMAT.md), outline merged per TMD drawn BEFORE
	 * the bodies (worst order: relies on the previous frame). */
	{
		static const uint32_t tris[10] = { 90, 240, 150, 300, 60, 180, 120, 210, 75, 135 };
		uint32_t sum = 0; for (int i = 0; i < 10; i++) sum += tris[i];
		static const uint32_t main_cnt[10] = { 1002, 777, 555, 333, 111, 222, 444, 666, 888, 999 };
		static const uint32_t boss_cnt[5] = { 123, 234, 345, 456, 567 };
		/* old logic replica: direct-mapped 1024, slot = key & 1023,
		 * geometry keys only (pre-fix mob_low.h) */
		static uint64_t old_key[3][1024], old_frame[3][1024];
		long old_matched = 0, old_nearmiss = 0;
		for (uint64_t frame = 0; frame < 121; frame++) {
			for (int z = 0; z < 10; z++) {   /* merged zako outline */
				uint32_t idx = 0x80000000u + (uint32_t)z * 0x10000u;
				uint32_t str = 0x81000000u + (uint32_t)z * 0x10000u;
				uint64_t kk[3] = { mob_low_hash3(idx, sum * 3, str),
				                   mob_low_hash3(idx, sum * 3, 0x9e3779b9u),
				                   mob_low_hash3(str, sum * 3, 0x85ebca6bu) };
				int hit = 0;
				for (int i = 0; i < 3; i++)
					if (old_key[i][kk[i] & 1023] == kk[i] && frame - old_frame[i][kk[i] & 1023] <= 1) hit = 1;
				old_matched += hit;
			}
			for (int z = 0; z < 10; z++) {   /* EN00 bodies */
				uint32_t off = 0;
				for (int i = 0; i < 10; i++) {
					uint32_t idx = 0x80000000u + (uint32_t)z * 0x10000u + off * 6;
					uint32_t str = 0x81000000u + (uint32_t)z * 0x10000u;
					uint64_t kk[3] = { mob_low_hash3(idx, tris[i] * 3, str),
					                   mob_low_hash3(idx, tris[i] * 3, 0x9e3779b9u),
					                   mob_low_hash3(str, tris[i] * 3, 0x85ebca6bu) };
					for (int j = 0; j < 3; j++) { old_key[j][kk[j] & 1023] = kk[j]; old_frame[j][kk[j] & 1023] = frame; }
					off += tris[i];
				}
			}
		}
		printf("vc203 crowded BEFORE (old keys): matched %ld nearmiss %ld over 121 fr (body 100/fr, outline 25/fr)\n",
		       old_matched, old_nearmiss);
		CHECK(old_matched == 0 && old_nearmiss == 0);   /* the vc203 signature */

		static const int pcts[3] = { 100, 50, 10 };
		for (int pi = 0; pi < 3; pi++) { int pct = pcts[pi];
			static MobLowTable ct; memset(&ct, 0, sizeof ct);
			int acc = 0; long matched = 0, merged = 0, skipped = 0, main_hit = 0, coll = 0;
			for (uint64_t frame = 0; frame < 121; frame++) {
				for (int z = 0; z < 10; z++) {   /* merged zako outline first */
					uint32_t idx = 0x80000000u + (uint32_t)z * 0x10000u;
					uint32_t str = 0x81000000u + (uint32_t)z * 0x10000u;
					int reason = -1;
					int m = mob_low_match_streams(&ct, idx, sum * 3, &str, 1, 2, frame, 1, &reason, NULL);
					if (m > 0) { matched++; if (m == 4) merged++; skipped += mob_low_pct_take(&acc, pct); }
				}
				for (int i = 0; i < 10; i++) {   /* main outline: own allocs */
					uint32_t idx = 0x83000000u + (uint32_t)i * 0x1000u, str = 0x82000000u;
					if (mob_low_match_streams(&ct, idx, main_cnt[i], &str, 1, 2, frame, 1, NULL, NULL) > 0) main_hit++;
				}
				for (int i = 0; i < 5; i++) {    /* boss outline: own allocs */
					uint32_t idx = 0x85000000u + (uint32_t)i * 0x1000u, str = 0x84000000u;
					if (mob_low_match_streams(&ct, idx, boss_cnt[i], &str, 1, 2, frame, 1, NULL, NULL) > 0) main_hit++;
				}
				for (int z = 0; z < 10; z++)     /* EN00 bodies */
					for (int i = 0, off = 0; i < 10; i++) {
						uint32_t idx = 0x80000000u + (uint32_t)z * 0x10000u + (uint32_t)off * 6;
						uint32_t str = 0x81000000u + (uint32_t)z * 0x10000u;
						coll += mob_low_note_body_streams(&ct, idx, tris[i] * 3, &str, 1, 2, frame);
						off += (int)tris[i];
					}
			}
			printf("vc203 crowded AFTER pct %3d: matched %ld (%.1f/fr steady, merged %ld) skipped %ld main/boss-hit %ld coll %ld\n",
			       pct, matched, matched / 120.0, merged, skipped, main_hit, coll);
			CHECK(matched == 1200 && merged == 1200);       /* 10/fr, frame 0 has no body yet */
			CHECK(main_hit == 0);                           /* main/boss untouched */
			CHECK(skipped == matched * pct / 100);          /* pct exact */
		}

		/* guards: both identities required, stale, kill-switch, split,
		 * stream at a different slot */
		{
			static MobLowTable gt; memset(&gt, 0, sizeof gt);
			uint32_t body_streams[2] = { 0x81000000u, 0x81100000u };
			mob_low_note_body_streams(&gt, 0x80001000u, 900, body_streams, 2, 2, 10);
			int reason = -1; uint64_t age = 0;
			uint32_t arena = 0x81000000u;   /* shared stream, disjoint indices */
			CHECK(mob_low_match_streams(&gt, 0x83000000u, 4680, &arena, 1, 2, 10, 1, &reason, NULL) <= 0);
			uint32_t other = 0x82000000u;   /* overlapping indices, other stream */
			CHECK(mob_low_match_streams(&gt, 0x80000000u, 4680, &other, 1, 2, 10, 1, &reason, NULL) <= 0);
			uint32_t slot2[2] = { 0x81900000u, 0x81100000u };   /* shared stream at slot 1 */
			CHECK(mob_low_match_streams(&gt, 0x80000000u, 4680, slot2, 2, 2, 10, 1, &reason, NULL) == 4);
			CHECK(mob_low_match_streams(&gt, 0x80000000u, 4680, slot2, 2, 2, 12, 1, &reason, &age) == 0
			      && reason == MOB_LOW_R_STALE && age == 2);
			CHECK(mob_low_match_streams(&gt, 0x80000000u, 4680, slot2, 2, 2, 10, 0, &reason, NULL) <= 0); /* kill-switch */
			CHECK(mob_low_match_streams(&gt, 0x80001000u, 900, body_streams, 2, 2, 10, 0, &reason, NULL) == 1); /* per-submesh still */
			uint32_t one = 0x81000000u;     /* split outline inside body range */
			CHECK(mob_low_match_streams(&gt, 0x80001400u, 300, &one, 1, 2, 10, 1, &reason, NULL) == 4);
		}

		/* aligned identical zako: old slot entropy collapse vs fixed */
		{
			static MobLowTable at; memset(&at, 0, sizeof at);
			long coll = 0, hit = 0;
			for (int z = 0; z < 10; z++)
				for (int i = 0; i < 10; i++) {
					uint32_t idx = 0x80000000u + (uint32_t)z * 0x10000u + (uint32_t)i * 0x1000u;
					uint32_t str = 0x81000000u + (uint32_t)z * 0x10000u + (uint32_t)i * 0x2000u;
					coll += mob_low_note_body(&at, idx, 90 + (uint32_t)i * 37, str, 5);
				}
			for (int z = 0; z < 10; z++)
				for (int i = 0; i < 10; i++) {
					uint32_t idx = 0x80000000u + (uint32_t)z * 0x10000u + (uint32_t)i * 0x1000u;
					uint32_t str = 0x81000000u + (uint32_t)z * 0x10000u + (uint32_t)i * 0x2000u;
					if (mob_low_match(&at, idx, 90 + (uint32_t)i * 37, str, 5) > 0) hit++;
				}
			printf("aligned identical zako: %ld/100 parts matchable (old table 10/100), coll %ld\n", hit, coll);
			CHECK(hit == 100);
		}
	}

	/* vc218 player clothes: stride 48 never mob, EN00 stride 56 is */
	CHECK(mob_low_stride_ok(56));
	CHECK(!mob_low_stride_ok(48));
	CHECK(!mob_low_stride_ok(0));
	{ /* partial index overlap + shared stream: no tag */
		static MobLowTable pt; memset(&pt, 0, sizeof pt);
		uint32_t str = 0x81000000u;
		mob_low_note_body_streams(&pt, 0x80001000u, 900, &str, 1, 2, 10);
		CHECK(mob_low_match_streams(&pt, 0x80001600u, 900, &str, 1, 2, 10, 1, NULL, NULL) <= 0);
	}
	printf(fails ? "mob_low_test: %d FAIL\n" : "mob_low_test: all passed\n", fails);
	return fails ? 1 : 0;
}
