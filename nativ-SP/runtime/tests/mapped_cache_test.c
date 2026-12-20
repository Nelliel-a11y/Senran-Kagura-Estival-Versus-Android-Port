#include <stdio.h>
#include <string.h>
#include "../gfx/mapped_cache.h"
static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
int main(void) {
	uint8_t a[4096], b[4096];
	for (int i = 0; i < 4096; i++) a[i] = b[i] = (uint8_t)(i * 37 + (i >> 3));
	uint64_t a0,a1,b0,b1,c0,c1;
	mapped_cache_hash(a, sizeof a, &a0, &a1);
	mapped_cache_hash(b, sizeof b, &b0, &b1);
	CHECK(a0 == b0 && a1 == b1);
	b[4095] ^= 1; mapped_cache_hash(b, sizeof b, &c0, &c1);
	CHECK(c0 != a0 || c1 != a1);
	CHECK(mapped_cache_key_eq(0x1000,4096,2,a0,a1,0x1000,4096,2,b0,b1));
	CHECK(!mapped_cache_key_eq(0x1000,4096,2,a0,a1,0x1000,4096,2,c0,c1));
	CHECK(!mapped_cache_candidate(4095));
	CHECK(mapped_cache_candidate(4096)); /* v106 min 4KiB */
	CHECK(mapped_cache_candidate(MAPPED_CACHE_MAX_BYTES));
	CHECK(!mapped_cache_candidate(MAPPED_CACHE_MAX_BYTES + 1));
	/* unaligned tail */
	mapped_cache_hash(a + 1, 1025, &a0, &a1);
	mapped_cache_hash(a + 1, 1025, &b0, &b1);
	CHECK(a0 == b0 && a1 == b1);
	{ b[4095]^=1; uint64_t f1=mapped_cache_fingerprint(a,4096); b[2048]^=1; CHECK(mapped_cache_fingerprint(b,4096)!=f1); b[2048]^=1; CHECK(mapped_cache_fingerprint(b,4096)==f1); }
	printf("mapped_cache: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
