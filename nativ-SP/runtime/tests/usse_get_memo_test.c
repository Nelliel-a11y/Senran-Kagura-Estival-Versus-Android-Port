/* Integration test: usse_get lookup memo with the real guestwatch.
 * A synthetic GXP at a fixed guest address: arm on 2nd sighting, hits
 * skip the hash, a guest write to the program bytes (faults on the
 * protected page, stamps it) is detected and the new program served,
 * a write elsewhere on the page is a false dirty, shadow mode verifies.
 *     cc -O1 -g -Wall -D_GNU_SOURCE -I ../gfx -I ../core -I ../platform -I ../../recompiler -I ../.. usse_get_memo_test.c ../gfx/usse.c ../gfx/guestwatch.c ../platform/platform_posix.c -o /tmp/usse_get_memo_test -lm -lpthread -ldl && /tmp/usse_get_memo_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "usse.h"
#include "guestwatch.h"

uint8_t *recomp_mem;
uint32_t recomp_watch_lo, recomp_watch_hi;
void recomp_watch_write(uint32_t a, uint32_t v, int width) { (void)a; (void)v; (void)width; }

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define GXP 0x10000000u
static void put32(uint32_t a, uint32_t v) { memcpy(recomp_mem + a, &v, 4); }
static void make_gxp(uint32_t marker) {   /* minimal vertex GXP, marker in literal data */
	memset(recomp_mem + GXP, 0, 1024);
	put32(GXP + 8, 1024);                 /* size */
	put32(GXP + 20, 0);                   /* flags: vertex */
	put32(GXP + 48, 16);                  /* prim regs (u16 at 48) */
	put32(GXP + 60, 1);                   /* prim instr count */
	put32(GXP + 64, 512 - 64);            /* prim code at +512 */
	put32(GXP + 512, 0); put32(GXP + 516, 0);   /* one zero instruction word */
	put32(GXP + 320, marker);
}

int main(void) {
	recomp_mem = mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (recomp_mem == MAP_FAILED) { perror("mmap"); return 2; }
	if (!gwatch_on()) { printf("guestwatch unavailable on this host: skipped\n"); return 0; }
	UsseWatchHooks hooks = { gwatch_on, gwatch_protect, gwatch_unchanged };
	usse_set_watch_hooks(&hooks);
	usse_set_get_memo(1);
	UssePerfStats st;

	make_gxp(0x11111111u);
	const UsseProgram *p1 = usse_get(GXP);
	uint32_t h1 = usse_program_hash(p1);
	const UsseProgram *p2 = usse_get(GXP);          /* 2nd sighting: arms */
	CHECK(p1 == p2 && usse_program_hash(p2) == h1);
	usse_perf_stats(&st);
	CHECK(st.memo_protect == 1 && st.memo_hit == 0);
	uint64_t hash_bytes_armed = st.hash_bytes;
	for (int i = 0; i < 50; i++) CHECK(usse_get(GXP) == p1);
	usse_perf_stats(&st);
	CHECK(st.memo_hit == 50);
	CHECK(st.hash_bytes == hash_bytes_armed);       /* hits walked no GXP bytes */
	CHECK(st.memo_avoided_bytes == 50u * 1024u);

	/* guest rewrites the program at the same address (patcher ring):
	 * the write faults on the protected page and stamps it */
	make_gxp(0x22222222u);
	const UsseProgram *p3 = usse_get(GXP);
	CHECK(usse_program_hash(p3) != h1);             /* new program, never stale */
	usse_perf_stats(&st);
	CHECK(st.memo_dirty == 1 && st.memo_false_dirty == 0);
	uint32_t h2 = usse_program_hash(p3);
	for (int i = 0; i < 10; i++) CHECK(usse_program_hash(usse_get(GXP)) == h2);

	/* write elsewhere on the same page: false dirty, same program */
	put32(GXP + 2000, 0xDEADBEEFu);   /* same page, outside the 1024-byte GXP */
	CHECK(usse_program_hash(usse_get(GXP)) == h2);
	usse_perf_stats(&st);
	CHECK(st.memo_false_dirty == 1);

	/* shadow mode: hits still hash-verify, verify_fail stays 0 */
	usse_set_get_memo(2);
	for (int i = 0; i < 10; i++) CHECK(usse_program_hash(usse_get(GXP)) == h2);
	usse_perf_stats(&st);
	CHECK(st.memo_verify_fail == 0);

	/* mode 0: old path, hash every call */
	usse_set_get_memo(0);
	uint64_t hb = st.hash_bytes;
	for (int i = 0; i < 5; i++) usse_get(GXP);
	usse_perf_stats(&st);
	CHECK(st.hash_bytes == hb + 5u * 1024u);

	printf("usse_get_memo_test: hit %llu dirty %llu false-dirty %llu protect %llu disarm %llu verify-fail %llu\n",
	       (unsigned long long)st.memo_hit, (unsigned long long)st.memo_dirty,
	       (unsigned long long)st.memo_false_dirty, (unsigned long long)st.memo_protect,
	       (unsigned long long)st.memo_disarm, (unsigned long long)st.memo_verify_fail);
	printf(fails ? "usse_get_memo_test: %d FAIL\n" : "usse_get_memo_test: all ok\n", fails);
	return fails != 0;
}
