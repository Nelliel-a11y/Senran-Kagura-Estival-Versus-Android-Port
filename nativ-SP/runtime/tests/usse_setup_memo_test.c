/*
 * Senran v86 CPU setup memo: usse_setup_registers / usse_spirv_key /
 * usse_spirv_predict_cube / usse_buffer_words must produce byte-identical
 * results from the precomputed decode tables (RECOMP_CPU_SETUP_MEMO on)
 * and from the old per-draw GXP-table walks (off), on a synthetic GXP
 * exercising containers 0/14/16/19, literals, every UBINFO reside kind
 * setup handles (0/14/15/16/18), dependent samplers (including a word!=0
 * entry and an overwrite), and dependent + register-indexed SMPs.
 *
 *     cc -O1 -g -Wall -D_GNU_SOURCE -I ../gfx -I ../core -I ../../recompiler -I ../.. usse_setup_memo_test.c ../gfx/usse.c ../gfx/usse_spirv.c -o /tmp/usse_setup_memo_test -lm && /tmp/usse_setup_memo_test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "usse.h"
#include "usse_internal.h"
#include "usse_spirv.h"

uint8_t *recomp_mem;
uint32_t recomp_watch_lo, recomp_watch_hi;
void recomp_watch_write(uint32_t a, uint32_t v, int width) { (void)a; (void)v; (void)width; }

static int checks, failed;
static void ck(int cond, const char *what) { checks++; printf("%-78s %s\n", what, cond ? "ok" : "FAIL"); if (!cond) failed++; }

#define GXP_ADDR 0x10000000u
enum { H_FLAGS = 20, H_PRIM_REGS = 48, H_PRIM_INSTR_COUNT = 60, H_PRIM_OFF = 64,
       H_LITERAL_SIZE = 88, H_TEXTURE_SIZE = 96, H_LITERAL_DATA_OFF = 104,
       H_LITERALS_COUNT = 112, H_LITERALS_OFF = 116, H_UBINFO_COUNT = 120, H_UBINFO_OFF = 124,
       H_DEPSAMP_COUNT = 128, H_DEPSAMP_OFF = 132, H_CONTAINER_COUNT = 144, H_CONTAINER_OFF = 148 };
enum { META_CONT = 176, META_LIT = 208, META_UB = 240, META_DEP = 288, LIT_DATA = 320, CODE = 512 };
static void put16(uint32_t a, uint16_t v) { memcpy(recomp_mem + a, &v, 2); }
static void put32(uint32_t a, uint32_t v) { memcpy(recomp_mem + a, &v, 4); }
static void put64(uint32_t a, uint64_t v) { memcpy(recomp_mem + a, &v, 8); }

/* SMP as in usse_smp_test.c: src1_bank 0 = TEMP0 (dynamic), 3 = SA4 (dependent) */
static uint64_t smp(int src1_bank, int dim) {
	return 0xE000000000000000ull | 3ull << 46 | (uint64_t)dim << 42 | 2ull << 40 |
	       8ull << 21 | 1ull << 14 | (uint64_t)src1_bank << 30 | (src1_bank == 3 ? 2ull << 7 : 0) | 2ull;
}

int main(void) {
	recomp_mem = mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (recomp_mem == MAP_FAILED) { perror("mmap"); return 2; }
	const uint32_t g = GXP_ADDR;
	memset(recomp_mem + g, 0, 1024);
	put32(g + 8, CODE + 16);
	put32(g + H_FLAGS, 1);
	put32(g + H_PRIM_REGS, 16);
	put32(g + H_PRIM_INSTR_COUNT, 2);
	put32(g + H_PRIM_OFF, CODE - H_PRIM_OFF);
	put64(g + CODE, smp(3, 2));        /* dependent, 3D */
	put64(g + CODE + 8, smp(0, 1));    /* register-indexed */
	put32(g + H_TEXTURE_SIZE, 64);     /* texture_words: depsamp also writes SA */
	put32(g + H_LITERAL_SIZE, 16);
	put32(g + H_LITERAL_DATA_OFF, LIT_DATA - H_LITERAL_DATA_OFF);
	/* containers: 0 -> SA0 x4, 14 -> SA8 x4, 16 -> SA16 x4, 19 -> SA32 x16 */
	put32(g + H_CONTAINER_COUNT, 4);
	put32(g + H_CONTAINER_OFF, META_CONT - H_CONTAINER_OFF);
	const int cont[4][3] = { {0, 0, 4}, {14, 8, 4}, {16, 16, 4}, {19, 32, 16} };
	for (int i = 0; i < 4; i++) { put16(g + META_CONT + 8 * i, (uint16_t)cont[i][0]); put16(g + META_CONT + 8 * i + 4, (uint16_t)cont[i][1]); put16(g + META_CONT + 8 * i + 6, (uint16_t)cont[i][2]); }
	/* literals into container 16 (SA16): +0, +2, and an out-of-range +300 */
	put32(g + H_LITERALS_COUNT, 3);
	put32(g + H_LITERALS_OFF, META_LIT - H_LITERALS_OFF);
	put32(g + META_LIT, 0); put32(g + META_LIT + 4, 0x11111111u);
	put32(g + META_LIT + 8, 2); put32(g + META_LIT + 12, 0x22222222u);
	put32(g + META_LIT + 16, 300); put32(g + META_LIT + 20, 0x33333333u);
	/* UBINFO into container 19 (SA32): reside 0/14/16/18/15/17 */
	put32(g + H_UBINFO_COUNT, 6);
	put32(g + H_UBINFO_OFF, META_UB - H_UBINFO_OFF);
	const int ub[6][3] = { {0, 0, 16}, {14, 1, 8}, {16, 2, 4}, {18, 3, -4}, {15, 4, 12}, {17, 5, 99} };
	for (int i = 0; i < 6; i++) { put16(g + META_UB + 8 * i, (uint16_t)ub[i][0]); put16(g + META_UB + 8 * i + 2, (uint16_t)ub[i][1]); put32(g + META_UB + 8 * i + 4, (uint32_t)ub[i][2]); }
	/* DEPSAMP: unit3 word0 -> SA37, unit5 word1 (ignored), unit7 word0 -> SA37 (overwrite) */
	put32(g + H_DEPSAMP_COUNT, 3);
	put32(g + H_DEPSAMP_OFF, META_DEP - H_DEPSAMP_OFF);
	put16(g + META_DEP, 3 * 4); put16(g + META_DEP + 2, 5);
	put16(g + META_DEP + 4, 5 * 4 + 1); put16(g + META_DEP + 6, 6);
	put16(g + META_DEP + 8, 7 * 4); put16(g + META_DEP + 10, 5);

	/* uniform buffers in guest memory */
	const uint32_t ubuf0 = 0x20000000u, defbuf = 0x20001000u;
	for (int i = 0; i < 4; i++) { put32(ubuf0 + 4 * i, 0xA0000000u + (uint32_t)i); put32(defbuf + 4 * i, 0xB0000000u + (uint32_t)i); }
	uint32_t ubuf[14] = {0}; ubuf[0] = ubuf0;

	UsseProgram *p = usse_decode_uncached(g);
	ck(p != 0, "synthetic GXP decodes");
	UsseDraw memo, old;
	usse_set_setup_memo(1);
	usse_setup_registers(p, &memo, defbuf, ubuf);
	usse_set_setup_memo(0);
	usse_setup_registers(p, &old, defbuf, ubuf);
	ck(memcmp(&memo, &old, sizeof memo) == 0, "setup SA + sa_unit byte-identical memo vs old walk");
	ck(memo.sa[0].u == 0xA0000000u && memo.sa[8].u == 0xB0000000u, "container 0/14 windows copied");
	ck(memo.sa[16].u == 0x11111111u && memo.sa[18].u == 0x22222222u, "literals landed in container 16");
	ck(memo.sa[32].u == ubuf0 + 16 && memo.sa[33].u == defbuf + 8, "UBINFO reside 0/14 pointers + bias");
	ck(memo.sa[34].u == g + LIT_DATA + 4, "UBINFO reside 16 literal pointer + bias");
	ck(memo.sa[35].u == 0xFFFFFFFCu && memo.sa[36].u == 12, "UBINFO reside 18/15 bias words");
	ck(memo.sa[37].u == 7 && memo.sa_unit[37] == 8, "depsamp overwrite wins, texture word written");
	ck(usse_buffer_words(p, 0) == 4 && usse_buffer_words(p, 14) == 4 && usse_buffer_words(p, 3) == 0,
	   "usse_buffer_words memo/old agree");

	/* spirv_key + predict_cube, dynamic SMP on and off */
	uint32_t sa[256] = {0}; sa[4] = 3;
	for (int dyn = 0; dyn <= 1; dyn++) {
		usse_spirv_set_dynamic_smp(dyn);
		int kind_m = 1, kind_o = 1; uint32_t cube_m = 0xFFFF, cube_o = 0xFFFF, snap_m = 0xFFFF, snap_o = 0xFFFF;
		usse_set_setup_memo(1);
		usse_spirv_key(p, usse_fragment_layout(p), sa, &kind_m, &cube_m, &snap_m);
		uint32_t pred_m = usse_spirv_predict_cube(p, usse_fragment_layout(p), sa);
		usse_set_setup_memo(0);
		usse_spirv_key(p, usse_fragment_layout(p), sa, &kind_o, &cube_o, &snap_o);
		uint32_t pred_o = usse_spirv_predict_cube(p, usse_fragment_layout(p), sa);
		char what[96]; snprintf(what, sizeof what, "spirv_key/predict identical memo vs scan (dynamic %d)", dyn);
		ck(kind_m == kind_o && cube_m == cube_o && snap_m == snap_o && pred_m == pred_o, what);
		ck(pred_m == (1u << 3), "predict_cube finds the dependent 3D SMP unit");
	}
	UssePerfStats st; usse_perf_stats(&st);
	ck(st.setup_calls >= 2 && st.setup_memo >= 1 && st.key_calls >= 2, "v86 counters count setup/key calls");
	usse_program_free(p);
	printf("%d checks, %d failed\n", checks, failed);
	return failed != 0;
}
