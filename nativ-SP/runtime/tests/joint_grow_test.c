/* v159 joint-grow host test: real packs/PCSE00787/joint_grow.h over a
 * mock guest arena. Guest alloc/free/SetJointMap are simulated with
 * the exact guest semantics (Init/SetTmo/SetTmoBlend/identity write
 * loops replicated from eboot), canaries guard every record/matrix
 * buffer, alloc failure is injected. Sizes measured from real files:
 * Kurumi v0.1 act clips 453/455/165/150/29 vs skeletons 245/82/126/13;
 * Kurumi v0.2 max 244/75/119/8; stock pl01_act body 179/141/128, face
 * 74, hair 60; stock pl19_act 141/74/59/8; Gintoki v0.7 act max
 * 208/205/74 vs skeletons 208/205/71; Miyabi v1.0.13 skeletons
 * 141/128/74/60 (stock pl01 act).
 * Build: cc -fsanitize=address,undefined -g -Wall -Wextra \
 *   joint_grow_test.c -o /tmp/joint_grow_test && /tmp/joint_grow_test */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Cpu {
	uint32_t r[16];
	uint32_t n, z, c, v, q, _pad;
	union { uint32_t s[64]; uint64_t d[32]; float f[64]; } vfp;
	uint32_t fpscr, stop;
} Cpu;
static uint8_t *arena;
#define G(a) (arena + (uint32_t)(a))
static uint32_t RD32(uint32_t a) { uint32_t v; memcpy(&v, G(a), 4); return v; }
static uint16_t RD16(uint32_t a) { uint16_t v; memcpy(&v, G(a), 2); return v; }
static void WR32(uint32_t a, uint32_t v) { memcpy(G(a), &v, 4); }
static void WR16(uint32_t a, uint16_t v) { memcpy(G(a), &v, 2); }

/* mock guest heap: bump alloc in arena, registry for free/double-free */
#define HEAP_BASE 0x100000u
static uint32_t heap_next = HEAP_BASE;
static struct { uint32_t ptr, size; int freed; } allocs[1024];
static int nallocs, fail_next_alloc, fail_alloc_skip, double_frees, bad_frees;
void fn_812278d2(Cpu *c) {   /* guest debug alloc(align,size,...) */
	if (fail_next_alloc) {
		if (fail_alloc_skip > 0) fail_alloc_skip--;
		else { fail_next_alloc = 0; c->r[0] = 0; return; }
	}
	uint32_t size = (c->r[1] + 15u) & ~15u;
	uint32_t align = c->r[0] >= 16u ? c->r[0] : 16u;
	heap_next = (heap_next + align - 1u) & ~(align - 1u);
	c->r[0] = heap_next;
	allocs[nallocs].ptr = heap_next; allocs[nallocs].size = size;
	allocs[nallocs].freed = 0; nallocs++;
	memset(G(heap_next), 0xa5, size);
	heap_next += size + 64;   /* canary gap */
}
void fn_81227a16(Cpu *c) {   /* guest debug free */
	uint32_t p = c->r[0];
	for (int i = 0; i < nallocs; i++)
		if (allocs[i].ptr == p) {
			if (allocs[i].freed) double_frees++;
			allocs[i].freed = 1; return;
		}
	bad_frees++;
}
static int alloc_size_of(uint32_t p) {
	for (int i = 0; i < nallocs; i++)
		if (allocs[i].ptr == p) return (int)allocs[i].size;
	return -1;
}
/* current-object hash array for mock SetJointMap: hash[i] at obj data */
void fn_8120c618(Cpu *c) {   /* original SetJointMap(this, list) */
	uint32_t self = c->r[0], list = c->r[1];
	int cap = (int32_t)RD32(self + 0xc);
	uint32_t rec = RD32(self + 8);
	uint32_t obj = RD32(self + 0x18);
	uint32_t hashes = RD32(RD32(obj + 8) + 0x18);  /* hash array */
	int list_n = (int32_t)RD32(list + 0x400);
	for (int i = 0; i < cap; i++) {
		uint32_t h = RD32(hashes + (uint32_t)i * 4u);
		int idx = -1;
		for (int k = 0; k < list_n; k++)
			if (RD32(list + 0x10u + (uint32_t)k * 4u) == h) { idx = k; break; }
		WR16(rec + (uint32_t)i * 44u + 0x24u, (uint16_t)idx);
	}
}
/* v161 script mocks: chunk table + SetScript + parsers */
#define SENRAN_SCRIPT_TABLE 0x200000u
#define SENRAN_CHUNK_COUNT_ADDR 0x210000u
#define SENRAN_CHUNK_BASE_ADDR 0x210004u
#define SENRAN_PARAM_ENEMY 0x3000000u
#define SENRAN_PARAM_PLAYER 0x3100000u
#define SENRAN_PARAM_EXTRA (SENRAN_PARAM_ENEMY + 0x11300u)
#define SENRAN_CHUNK_GLOBAL 0x220000u
#define SENRAN_RAW_PTR_MIN 0x100000u
#define SENRAN_RAW_PTR_MAX 0x40000000u
static uint32_t mock_chunk_src[8192];
static uint32_t mock_reload_src[8192];  /* v162: loadChunk result */
static int mock_loadchunk_calls[8192];
static int mock_setscript_calls, mock_parse_calls, mock_setscript_alloc_fail;
static uint32_t mock_anim_ra, mock_atk_ra, mock_ai_ra;
static uint32_t mock_pool_frees[64];
static int mock_pool_free_n;
int recomp_hook_senran_act_parse_diag(Cpu *c);
int recomp_hook_senran_ai_parse_guard(Cpu *c);
/* v163 mocks: lender capacity, RLE size/decompress, deployed-data
 * getChunkData (entry+0x18 when loaded, like guest fn_81052ec6) */
static uint32_t mock_lender_cap[80];
static uint32_t mock_last_src[3];
void fn_81057820(Cpu *c) { c->r[0] = c->r[0] < 80 ? mock_lender_cap[c->r[0]] : 0; }
void fn_81054a3c(Cpu *c) { c->r[0] = RD32(c->r[0]); }  /* [raw]=dec size */
void fn_81054a88(Cpu *c) {  /* mock RLE: payload at raw+12 */
	memcpy(G(c->r[1]), G(c->r[0] + 12u), RD32(c->r[0]));
}
void fn_81052ec6(Cpu *c) {
	uint32_t f = c->r[0];
	uint32_t base = RD32(SENRAN_CHUNK_BASE_ADDR);
	if (base && f < 8192) {
		uint32_t e = base + f * 0x90u;
		if ((RD32(e + 0x10u) & 4u) && RD32(e + 0x18u)) {
			c->r[0] = RD32(e + 0x18u); return;
		}
	}
	c->r[0] = f < 8192 ? mock_chunk_src[f] : 0;
}
void fn_810526fc(Cpu *c) {  /* loadChunk: entry data/flags like guest */
	uint32_t f = c->r[0];
	if (f >= 8192) return;
	mock_loadchunk_calls[f]++;
	uint32_t base = RD32(SENRAN_CHUNK_BASE_ADDR);
	uint32_t entry = base ? base + f * 0x90u : 0;
	if (entry && (RD32(entry + 0x10u) & 4u)) return;  /* early-out */
	if (entry && !RD32(entry + 0x14u)) return;         /* no source */
	mock_chunk_src[f] = mock_reload_src[f];
	if (entry) {
		WR32(entry + 0x18u, mock_reload_src[f]);
		WR32(entry + 0x10u, RD32(entry + 0x10u) | 4u);
	}
}
void fn_8105766c(Cpu *c) {  /* pool free(2,ptr,...) */
	if (mock_pool_free_n < 64) mock_pool_frees[mock_pool_free_n++] = c->r[1];
}
void fn_81078b6c(Cpu *c) {  /* original SetScript: fill slot or alloc-fail */
	mock_setscript_calls++;
	{ /* record what getChunkData would hand the parsers */
		uint32_t af, kf, iif, saved0 = c->r[0];
		/* files recomputed inline (senran_script_files is below) */
		int id = (int)c->r[0];
		if (id < 2) { af = 0x127du; kf = iif = 0; }
		else if (id <= 36) { af = 0x127cu + id; kf = 0x129fu + id; iif = 0x12c2u + id; }
		else { af = 0x12c3u + id; kf = 0x12d7u + id; iif = 0x12ebu + id; }
		c->r[0] = af; fn_81052ec6(c); mock_last_src[0] = c->r[0];
		c->r[0] = kf; fn_81052ec6(c); mock_last_src[1] = kf ? c->r[0] : 0;
		c->r[0] = iif; fn_81052ec6(c); mock_last_src[2] = iif ? c->r[0] : 0;
		c->r[0] = saved0;
	}
	uint32_t s = SENRAN_SCRIPT_TABLE + c->r[0] * 0x1cu;
	if (mock_setscript_alloc_fail) { memset(G(s), 0, 0x1cu); return; }
	for (int i = 0; i < 7; i++) WR32(s + (uint32_t)i * 4u, 0x300000u + c->r[0] * 0x100u + (uint32_t)i * 4u);
	WR32(s + 0x18u, RD32(s + 0xcu));
}
void fn_81134db8(Cpu *c) { c->r[0] = 0x1000u; }
void fn_8113519c(Cpu *c) { c->r[0] = 0x800u; }
void fn_810d5b10(Cpu *c) { c->r[0] = 0x400u; }
void fn_81134df4(Cpu *c) {  /* anim parser, hook at entry like recomp */
	mock_anim_ra = c->r[14];
	if (recomp_hook_senran_act_parse_diag(c)) return;
	mock_parse_calls++; WR32(c->r[1], 0xA111u);
}
void fn_8113520c(Cpu *c) {  /* attack parser */
	mock_atk_ra = c->r[14];
	if (recomp_hook_senran_act_parse_diag(c)) return;
	mock_parse_calls++; WR32(c->r[1], 0xA222u);
}
void fn_810d5b48(Cpu *c) {  /* ai parser */
	mock_ai_ra = c->r[14];
	if (recomp_hook_senran_ai_parse_guard(c)) return;
	mock_parse_calls++; WR32(c->r[2], 0xA333u);
}
void fn_8105b868(Cpu *c) {  /* original blend joint map (mock) */
	uint32_t self = c->r[0], list = c->r[1];
	fn_8120c618(c);  /* base */
	uint32_t slots = RD32(self + 0x50);
	int max_blend = RD16(self + 0x48);
	uint32_t obj = RD32(self + 0x18);
	uint32_t hashes = RD32(RD32(obj + 8) + 0x18);
	int bones = (int16_t)RD16(RD32(RD32(obj + 8) + 4) + 2);
	int list_n = (int32_t)RD32(list + 0x400);
	if (!slots) return;
	(void)list_n;
	for (int s = 1; s < max_blend; s++) {
		uint32_t rec = RD32(slots + (uint32_t)(s - 1) * 4u);
		if (!rec) continue;
		for (int i = 0; i < bones; i++) {
			uint32_t h = RD32(hashes + (uint32_t)i * 4u);
			int idx = -1;
			for (int k = 0; k < list_n; k++)
				if (RD32(list + 0x10u + (uint32_t)k * 4u) == h) { idx = k; break; }
			WR16(rec + (uint32_t)i * 44u + 0x24u, (uint16_t)idx);
		}
	}
}
/* v165 mocks: pool alloc + CAT arena sizing/placement.
 * fn_8105256e mock: caps from mock_cat_cap[file], lender placement
 * fails (base 0, entry linked into lender list) when
 * mock_cat_place_fail, else base = lender arena mock. */
static uint32_t mock_cat_cpu_cap[8192], mock_cat_gpu_cap[8192];
static int mock_cat_place_fail, mock_pool_alloc_calls, mock_pool_alloc_fail;
static uint32_t mock_pool_last_type, mock_pool_last_align, mock_pool_last_size;
void fn_810575e6(Cpu *c) {  /* pool alloc(type,align,size,file,tag,[sp]=file,[sp+4]=line) */
	mock_pool_alloc_calls++;
	mock_pool_last_type = c->r[0]; mock_pool_last_align = c->r[1];
	mock_pool_last_size = c->r[2];
	if (mock_pool_alloc_fail) { c->r[0] = 0; return; }
	uint32_t align = c->r[1] ? c->r[1] : 16;
	heap_next = (heap_next + align - 1) & ~(align - 1);
	uint32_t ptr = heap_next;
	uint32_t size = (c->r[2] + 15u) & ~15u;
	allocs[nallocs].ptr = ptr; allocs[nallocs].size = size;
	allocs[nallocs].freed = 0; nallocs++;
	memset(G(ptr), 0xa5, size);
	heap_next += size + 64;
	c->r[0] = ptr;
}
void fn_8105256e(Cpu *c) {  /* CAT arena size/place(file,raw) */
	uint32_t f = c->r[0];
	uint32_t base = RD32(SENRAN_CHUNK_BASE_ADDR);
	if (!base || f >= 8192) return;
	uint32_t e = base + f * 0x90u;
	int32_t lender = (int32_t)RD32(e + 8u);
	WR32(e + 0x68u, mock_cat_cpu_cap[f]);
	WR32(e + 0x6cu, mock_cat_gpu_cap[f]);
	WR32(e + 0x60u, 0); WR32(e + 0x64u, 0);
	if (!RD32(e + 0x70u) && mock_cat_cpu_cap[f]) {
		if (mock_cat_place_fail || lender >= 0) {
			WR32(e + 0x70u, 0);
			/* placement links entry even on failure */
			WR32(e + 0x78u, e); WR32(e + 0x7cu, e);
			if (lender >= 0 && lender <= 0x4e)
				WR32(SENRAN_CHUNK_GLOBAL + 0x8u + (uint32_t)lender * 4u, f);
		}
	}
	if (!RD32(e + 0x74u) && mock_cat_gpu_cap[f]) {
		if (mock_cat_place_fail || lender >= 0) {
			WR32(e + 0x74u, 0);
			WR32(e + 0x80u, e); WR32(e + 0x84u, e);
			if (lender >= 0 && lender <= 0x4e)
				WR32(SENRAN_CHUNK_GLOBAL + 0x144u + (uint32_t)lender * 4u, f);
		}
	}
}
#include "../../packs/PCSE00787/joint_grow.h"

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; \
	printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); \
	printf("\n"); } } while (0)

/* guest object fixture: obj -> data -> hdr(s16 bones at +2), hashes */
static uint32_t mk_obj(int bones, const uint32_t *hashes) {
	uint32_t obj = heap_next; heap_next += 0x100;
	uint32_t data = heap_next; heap_next += 0x100;
	uint32_t hdr = heap_next; heap_next += 0x100;
	uint32_t hash = heap_next; heap_next += (uint32_t)(bones * 4 + 0x100);
	memset(G(obj), 0, 0x100); memset(G(data), 0, 0x100);
	memset(G(hdr), 0, 0x100);
	WR32(obj + 8, data); WR32(data + 4, hdr); WR16(hdr + 2, (uint16_t)bones);
	WR32(data + 0x18, hash);
	for (int i = 0; i < bones; i++)
		WR32(hash + (uint32_t)i * 4u, hashes ? hashes[i] : 0xA0000000u + (uint32_t)i);
	return obj;
}
/* joint-map list object like guest: [list]=vtbl, vtbl+0xac=find,
 * hashes at +0x10 (mock), count at +0x400 (mock) */
static uint32_t mk_list(const uint32_t *hashes, int n) {
	uint32_t list = heap_next; heap_next += 0x800;
	uint32_t vtbl = heap_next; heap_next += 0x100;
	memset(G(list), 0, 0x800); memset(G(vtbl), 0, 0x100);
	WR32(list, vtbl); WR32(vtbl + 0xac, 0x81000001u);
	for (int i = 0; i < n; i++)
		WR32(list + 0x10u + (uint32_t)i * 4u, hashes[i]);
	WR32(list + 0x400, (uint32_t)n);
	return list;
}
/* TmoInstance fixture like Init(cap, lender buf) with canary after */
static uint32_t mk_instance(Cpu *c, int cap, int blend_max) {
	uint32_t self = heap_next; heap_next += 0x100;
	memset(G(self), 0, 0x100);
	uint32_t buf = heap_next; heap_next += (uint32_t)(cap * 44 + 64);
	memset(G(buf), 0, (size_t)cap * 44);
	memset(G(buf + (uint32_t)cap * 44), 0x5a, 64);   /* canary */
	for (int i = 0; i < cap; i++) {
		WR16(buf + (uint32_t)i * 44u + 0x24u, (uint16_t)i);
		WR16(buf + (uint32_t)i * 44u + 0x26u, (uint16_t)i);
		WR16(buf + (uint32_t)i * 44u + 0x28u, 0xffffu);
	}
	WR32(self + 8, buf); WR32(self + 0xc, (uint32_t)cap);
	WR32(self, SENRAN_PLAIN_VPTR);   /* v165: phone plain form */
	if (blend_max > 1) {
		WR32(self, SENRAN_BLEND_VPTR);
		WR16(self + 0x48, (uint16_t)blend_max);
		uint32_t slots = heap_next; heap_next += 0x100;
		memset(G(slots), 0, 0x100);
		WR32(self + 0x50, slots);
		for (int i = 1; i < blend_max; i++) {
			uint32_t sb = heap_next;
			heap_next += (uint32_t)(cap * 44 + 64);
			memset(G(sb), 0, (size_t)cap * 44);
			memset(G(sb + (uint32_t)cap * 44), 0x5a, 64);
			for (int j = 0; j < cap; j++) {
				WR16(sb + (uint32_t)j * 44u + 0x24u, (uint16_t)j);
				WR16(sb + (uint32_t)j * 44u + 0x26u, (uint16_t)j);
				WR16(sb + (uint32_t)j * 44u + 0x28u, 0xffffu);
			}
			WR32(slots + (uint32_t)(i - 1) * 4u, sb);
		}
	}
	(void)c;
	return self;
}
static int canary_ok(uint32_t buf, int cap) {
	for (int i = 0; i < 64; i++)
		if (G(buf + (uint32_t)cap * 44u)[i] != 0x5a) return 0;
	return 1;
}
/* guest SetTmo write loop: clip records, fields +0..+0x20 only */
static void guest_settmo_write(uint32_t rec, int clip) {
	for (int j = 0; j < clip; j++) {
		uint32_t r = rec + (uint32_t)j * 44u;
		WR32(r, 0x1000u + (uint32_t)j); WR16(r + 4, (uint16_t)j);
		WR32(r + 0xc, 0x2000u + (uint32_t)j); WR32(r + 0x18, 0x3000u + (uint32_t)j);
		WR16(r + 0x20, (uint16_t)j);
	}
}
static void call_settmo(Cpu *c, uint32_t self, uint32_t obj) {
	c->r[0] = self; c->r[1] = obj;
	recomp_hook_senran_settmo_grow(c);
	WR32(self + 0x18, obj);   /* original stores current object */
	guest_settmo_write(RD32(self + 8), senran_obj_bones(obj));
}

/* v161 attack-fix fixtures */
static uint32_t mk_anim_src(void) {
	uint32_t s = heap_next; heap_next += 0x2000; memset(G(s), 0, 0x2000);
	WR32(s, 104); WR32(s + 4, 397); WR32(s + 8, 75);
	return s;
}
static uint32_t mk_atk_src(const int groups[10], uint32_t tail) {
	uint32_t s = heap_next; heap_next += 0x8000; memset(G(s), 0, 0x8000);
	WR32(s, 0x67u);
	uint32_t cur = s + 4;
	for (int g = 0; g < 10; g++) {
		WR32(cur, (uint32_t)groups[g]); cur += 4;
		for (int i = 0; i < groups[g] * 0xc8; i += 4)
			WR32(cur + (uint32_t)i, 0x3f800000u + (uint32_t)i);
		cur += (uint32_t)groups[g] * 0xc8u;
	}
	WR32(cur + 12, tail);
	return s;
}
static uint32_t mk_ai_src(void) {
	uint32_t s = heap_next; heap_next += 0x4000; memset(G(s), 0, 0x4000);
	WR32(s + 0x33b4, 555);
	return s;
}
static void set_script_srcs(int id, uint32_t anim, uint32_t atk, uint32_t ai) {
	uint32_t af, kf, iif;
	senran_script_files(id, &af, &kf, &iif);
	mock_chunk_src[af] = anim;
	if (id >= 2) { mock_chunk_src[kf] = atk; mock_chunk_src[iif] = ai; }
}
static void fill_pattern(uint32_t addr, uint32_t size, uint32_t seed) {
	for (uint32_t i = 0; i < size; i++) G(addr)[i] = (uint8_t)(seed + i);
}
static int pattern_ok(uint32_t addr, uint32_t size, uint32_t seed) {
	for (uint32_t i = 0; i < size; i++)
		if (G(addr)[i] != (uint8_t)(seed + i)) return 0;
	return 1;
}
static int zero_ok(uint32_t addr, uint32_t size) {
	for (uint32_t i = 0; i < size; i++)
		if (G(addr)[i] != 0) return 0;
	return 1;
}
static uint32_t mk_pattern(uint32_t size, uint32_t seed) {
	uint32_t s = heap_next; heap_next += size + 0x100;
	fill_pattern(s, size, seed);
	return s;
}
static void reset_script_state(Cpu *cpu) {
	recomp_hook_senran_script_clear_guard(cpu);
	memset(G(SENRAN_SCRIPT_TABLE), 0, 57 * 0x1c);
	memset(G(SENRAN_PARAM_ENEMY), 0, 0x11400);
	memset(G(SENRAN_PARAM_PLAYER), 0, 0xe600);
	memset(mock_chunk_src, 0, sizeof mock_chunk_src);
	{ uint32_t cb = RD32(SENRAN_CHUNK_BASE_ADDR);
	  if (cb) memset(G(cb), 0, 8192 * 0x90); }
	memset(mock_last_src, 0, sizeof mock_last_src);
	memset(mock_reload_src, 0, sizeof mock_reload_src);
	memset(mock_loadchunk_calls, 0, sizeof mock_loadchunk_calls);
	mock_setscript_calls = 0; mock_parse_calls = 0;
	mock_pool_free_n = 0;
}
static void seed_donor(int d) {
	uint32_t s = senran_script_slot(d);
	for (int i = 0; i < 7; i++)
		WR32(s + (uint32_t)i * 4u, 0x310000u + (uint32_t)d * 0x100u + (uint32_t)i * 4u);
	WR32(s + 0x18u, RD32(s + 0xcu));
}

int main(void) {
	arena = calloc(1, 64u << 20);
	Cpu cpu; memset(&cpu, 0, sizeof cpu);
	cpu.r[13] = 0x800000u;
	if (getenv("RECOMP_SENRAN_JOINT_GROW_OFF")) {
		uint32_t self = mk_instance(&cpu, 245, 0);
		uint32_t buf0 = RD32(self + 8);
		cpu.r[0] = self; cpu.r[1] = mk_obj(453, NULL);
		recomp_hook_senran_settmo_grow(&cpu);
		int ok = RD32(self + 8) == buf0 && senran_grow_count == 0;
		printf("joint_grow_test kill-switch: %s\n", ok ? "ok" : "FAIL");
		return ok ? 0 : 1;
	}

	/* 1. stock sizes: no grow, buffer untouched (pl19 141, pl01 face
	 * 74, hair 60, weapon 8; caps = skeleton) */
	{
		const int pairs[][2] = {{141,141},{74,74},{60,60},{13,8},
		                        {128,128},{193,193},{208,208},{205,205}};
		for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++) {
			uint32_t self = mk_instance(&cpu, pairs[i][0], 0);
			uint32_t buf0 = RD32(self + 8);
			call_settmo(&cpu, self, mk_obj(pairs[i][1], NULL));
			CHECK(RD32(self + 8) == buf0 && RD32(self + 4) == 0,
			      "stock cap=%d clip=%d grew", pairs[i][0], pairs[i][1]);
			CHECK(canary_ok(buf0, pairs[i][0]), "stock canary");
		}
		CHECK(senran_grow_count == 0, "stock grow count %u", senran_grow_count);
	}
	/* 2. Kurumi v0.1 parts: grow to clip, writes in bounds, joint
	 * map clamp with skeleton current, evaluator skip logic */
	{
		const int pairs[][2] = {{245,453},{245,455},{82,165},
		                        {126,150},{13,29}};
		for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++) {
			int cap = pairs[i][0], clip = pairs[i][1];
			uint32_t self = mk_instance(&cpu, cap, 0);
			uint32_t lender = RD32(self + 8);
			/* clip hashes: skeleton bones interleaved */
			uint32_t *ch = malloc(sizeof(uint32_t) * (size_t)clip);
			uint32_t *sk = malloc(sizeof(uint32_t) * (size_t)cap);
			for (int k = 0; k < cap; k++) sk[k] = 0xA0000000u + (uint32_t)k;
			int si = 0;
			for (int j = 0; j < clip; j++)
				ch[j] = (j % 2 == 0 && si < cap) ? sk[si++]
				                                 : 0xB0000000u + (uint32_t)j;
			uint32_t clipobj = mk_obj(clip, ch);
			call_settmo(&cpu, self, clipobj);
			uint32_t rec = RD32(self + 8);
			CHECK(rec != lender, "kurumi cap=%d clip=%d no grow", cap, clip);
			CHECK((int)RD32(self + 0xc) == clip, "cap field %d != %d",
			      (int)RD32(self + 0xc), clip);
			CHECK(alloc_size_of(RD32(self + 4)) >= 32 + clip * 44,
			      "grown alloc too small");
			CHECK(canary_ok(lender, cap), "lender canary cap=%d", cap);
			/* tail init before jointmap: +0x26=index */
			CHECK(RD16(rec + (uint32_t)(clip - 1) * 44u + 0x26u) == clip - 1,
			      "tail +0x26");
			/* joint map: current = clip, list = skeleton hashes */
			cpu.r[0] = self; cpu.r[1] = mk_list(sk, cap);
			CHECK(recomp_hook_senran_jointmap_clamp(&cpu) == 0,
			      "jointmap clamp fired at cap==bones");
			fn_8120c618(&cpu);
			int mapped = 0, unmapped = 0, bad = 0;
			for (int j = 0; j < clip; j++) {
				int16_t a = (int16_t)RD16(rec + (uint32_t)j * 44u + 0x24u);
				int16_t b = (int16_t)RD16(rec + (uint32_t)j * 44u + 0x26u);
				if (a < 0 || b < 0) unmapped++;
				else { mapped++; if (a >= cap) bad++; }
			}
			CHECK(mapped == si && unmapped == clip - si && !bad,
			      "mapped=%d si=%d unmapped=%d bad=%d", mapped, si,
			      unmapped, bad);
			/* joint map again with skeleton current: clamp path */
			WR32(self + 0x18, mk_obj(cap, sk));
			cpu.r[0] = self; cpu.r[1] = mk_list(sk, cap);
			CHECK(recomp_hook_senran_jointmap_clamp(&cpu) == 1,
			      "jointmap clamp did not fire cap=%d bones=%d", clip, cap);
			CHECK((int)RD32(self + 0xc) == clip, "cap not restored");
			CHECK((int16_t)RD16(rec + (uint32_t)(clip - 1) * 44u + 0x24u) == -1,
			      "clamp tail not -1");
			/* identity clamp: matrices skeleton-sized + canary */
			uint32_t mat = heap_next; heap_next += (uint32_t)(cap * 64 + 64);
			memset(G(mat + (uint32_t)cap * 64), 0x5a, 64);
			WR32(self + 0x1c, mat);
			WR32(self + 0x18, clipobj);
			cpu.r[0] = self;
			CHECK(recomp_hook_senran_identity_clamp(&cpu) == 1,
			      "identity clamp did not fire clip=%d cap=%d", clip, cap);
			CHECK(RD32(self + 0x18) == 0, "identity current not cleared");
			CHECK(RD32(mat) == 0x3f800000u &&
			      RD32(mat + (uint32_t)(cap - 1) * 64u + 60u) == 0x3f800000u,
			      "identity matrices");
			int cok = 1;
			for (int k = 0; k < 64; k++)
				if (G(mat + (uint32_t)cap * 64u)[k] != 0x5a) cok = 0;
			CHECK(cok, "matrix canary clip=%d", clip);
			/* dtor frees grown base exactly once */
			cpu.r[0] = RD32(self + 4); fn_81227a16(&cpu);
			free(ch); free(sk);
		}
	}
	/* 3. re-grow 453 -> 455 preserves records + orig_cap, frees old */
	{
		uint32_t self = mk_instance(&cpu, 245, 0);
		call_settmo(&cpu, self, mk_obj(453, NULL));
		uint32_t rec1 = RD32(self + 8), owned1 = RD32(self + 4);
		WR32(rec1 + 44u * 100u, 0xdeadbeefu);
		call_settmo(&cpu, self, mk_obj(455, NULL));
		CHECK(RD32(self + 8) != rec1, "re-grow no new buf");
		CHECK(RD32(RD32(self + 8) + 44u * 100u) == 0x1000u + 100u,
		      "re-grow record rewritten by settmo");
		int pc = 0, po = 0;
		CHECK(senran_buf_prefix(self, RD32(self + 8), &pc, &po) &&
		      pc == 455 && po == 245, "prefix cap=%d orig=%d", pc, po);
		int freed_old = 0;
		for (int i = 0; i < nallocs; i++)
			if (allocs[i].ptr == owned1) freed_old = allocs[i].freed;
		CHECK(freed_old, "old grown buffer not freed");
		/* smaller clip after grow: no shrink, cap stays */
		call_settmo(&cpu, self, mk_obj(141, NULL));
		CHECK((int)RD32(self + 0xc) == 455, "cap shrank");
	}
	/* 4. blend: SetTmoBlend clips 453/455/300/141, maxBlend 4:
	 * base + all 3 slots grown; slot writes in bounds */
	{
		uint32_t self = mk_instance(&cpu, 245, 4);
		uint32_t slots = RD32(self + 0x50);
		uint32_t slot0[3];
		for (int i = 0; i < 3; i++) slot0[i] = RD32(slots + (uint32_t)i * 4u);
		uint32_t list = heap_next; heap_next += 0x800;
		memset(G(list), 0, 0x800);
		const int clips[4] = {453, 455, 300, 141};
		for (int i = 0; i < 4; i++)
			WR32(list + (uint32_t)i * 4u, mk_obj(clips[i], NULL));
		WR32(list + 0x110, 4);
		cpu.r[0] = self; cpu.r[1] = list;
		recomp_hook_senran_settmoblend_grow(&cpu);
		CHECK((int)RD32(self + 0xc) == 455, "blend cap %d",
		      (int)RD32(self + 0xc));
		guest_settmo_write(RD32(self + 8), 453);
		for (int i = 0; i < 3; i++) {
			uint32_t sb = RD32(slots + (uint32_t)i * 4u);
			CHECK(sb != slot0[i], "blend slot %d not grown", i);
			CHECK(canary_ok(slot0[i], 245), "blend slot lender canary");
			guest_settmo_write(sb, clips[i + 1]);
			CHECK(RD32(sb + (uint32_t)(clips[i + 1] - 1) * 44u) ==
			      0x1000u + (uint32_t)(clips[i + 1] - 1),
			      "blend slot %d tail write", i);
		}
		/* count==1 still grows slots (raised cap invariant) */
		uint32_t self2 = mk_instance(&cpu, 245, 4);
		uint32_t list2 = heap_next; heap_next += 0x800;
		memset(G(list2), 0, 0x800);
		WR32(list2, mk_obj(455, NULL)); WR32(list2 + 0x110, 1);
		cpu.r[0] = self2; cpu.r[1] = list2;
		recomp_hook_senran_settmoblend_grow(&cpu);
		uint32_t slots2 = RD32(self2 + 0x50);
		int sc = 0, so = 0;
		CHECK(senran_buf_prefix(self2, RD32(slots2), &sc, &so) && sc == 455,
		      "count==1 slot cap=%d", sc);
	}
	/* 5. direct SetTmo on blend base grows slots (vptr path) */
	{
		uint32_t self = mk_instance(&cpu, 245, 4);
		call_settmo(&cpu, self, mk_obj(453, NULL));
		uint32_t slots = RD32(self + 0x50);
		for (int i = 0; i < 3; i++) {
			int sc = 0, so = 0;
			CHECK(senran_buf_prefix(self, RD32(slots + (uint32_t)i * 4u),
			                        &sc, &so) && sc == 453 && so == 245,
			      "direct settmo slot %d cap=%d orig=%d", i, sc, so);
		}
	}
	/* 6. Miyabi/Gintoki measured sizes: cap>=clip no grow;
	 * cap<clip (stock pl01 179 into 141, Gintoki hair 74 into 71)
	 * grows safely */
	{
		const int pairs[][2] = {{141,179},{128,141},{71,74},{153,208}};
		for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++) {
			uint32_t self = mk_instance(&cpu, pairs[i][0], 0);
			uint32_t lender = RD32(self + 8);
			call_settmo(&cpu, self, mk_obj(pairs[i][1], NULL));
			CHECK((int)RD32(self + 0xc) == pairs[i][1],
			      "cap=%d clip=%d cap field", pairs[i][0], pairs[i][1]);
			CHECK(canary_ok(lender, pairs[i][0]), "lender canary");
		}
	}
	/* 7. alloc failure: instance untouched, counter/log, retry works */
	{
		uint32_t self = mk_instance(&cpu, 245, 0);
		uint32_t buf0 = RD32(self + 8);
		unsigned fails0 = senran_grow_fail_count;
		fail_next_alloc = 1;
		cpu.r[0] = self; cpu.r[1] = mk_obj(453, NULL);
		recomp_hook_senran_settmo_grow(&cpu);
		CHECK(RD32(self + 8) == buf0 && RD32(self + 4) == 0 &&
		      (int)RD32(self + 0xc) == 245,
		      "alloc failure mutated instance");
		CHECK(senran_grow_fail_count == fails0 + 1, "fail counter");
		recomp_hook_senran_settmo_grow(&cpu);   /* retry */
		CHECK(RD32(self + 8) != buf0 && (int)RD32(self + 0xc) == 453,
		      "retry after alloc failure");
		/* blend slot alloc failure: base grows, slot logged+left
		 * untouched; blend-jointmap recovery then grows it */
		uint32_t bself = mk_instance(&cpu, 245, 2);
		uint32_t bslots = RD32(bself + 0x50);
		uint32_t bslot0 = RD32(bslots);
		unsigned bfails0 = senran_grow_fail_count;
		fail_next_alloc = 1; fail_alloc_skip = 1;  /* base ok, slot fails */
		cpu.r[0] = bself; cpu.r[1] = mk_obj(453, NULL);
		recomp_hook_senran_settmo_grow(&cpu);
		CHECK((int)RD32(bself + 0xc) == 453, "slot-fail base cap");
		CHECK(RD32(bslots) == bslot0, "failed slot mutated");
		CHECK(senran_grow_fail_count == bfails0 + 1, "slot fail counter");
		WR16(bself + 0x4a, 2);
		cpu.r[0] = bself; cpu.r[1] = mk_list(NULL, 0);
		recomp_hook_senran_blend_jointmap_grow(&cpu);
		int bsc = 0, bso = 0;
		CHECK(senran_buf_prefix(bself, RD32(bslots), &bsc, &bso) &&
		      bsc == 453, "slot recovery after failure cap=%d", bsc);
	}
	/* 8. jointmap with no current object: all unmapped, skip */
	{
		uint32_t self = mk_instance(&cpu, 245, 0);
		call_settmo(&cpu, self, mk_obj(453, NULL));
		WR32(self + 0x18, 0);
		cpu.r[0] = self; cpu.r[1] = mk_list(NULL, 0);
		CHECK(recomp_hook_senran_jointmap_clamp(&cpu) == 1,
		      "null-current jointmap not skipped");
		CHECK((int16_t)RD16(RD32(self + 8) + 0x24u) == -1 &&
		      (int16_t)RD16(RD32(self + 8) + 452u * 44u + 0x24u) == -1,
		      "null-current tail");
	}
	/* 9. blend jointmap slot recovery: cap raised, slot undersized */
	{
		uint32_t self = mk_instance(&cpu, 245, 3);
		uint32_t slots = RD32(self + 0x50);
		/* simulate cap raised without slot grow: base grown
		 * (prefix orig=245) to 453, slots still 245 */
		call_settmo(&cpu, self, mk_obj(141, NULL)); /* no-op warm */
		{
			uint32_t rec = senran_grow_buf(&cpu, self, RD32(self + 8),
			                               245, 453, 245, "test-base");
			WR32(self + 8, rec); WR32(self + 4, rec - SENRAN_GROW_PREFIX);
			WR32(self + 0xc, 453);
		}
		WR16(self + 0x4a, 3);
		uint32_t old1 = RD32(slots), old2 = RD32(slots + 4);
		WR32(old1, 0xcafebabeu);   /* valid head record curve ptr */
		cpu.r[0] = self; cpu.r[1] = mk_list(NULL, 0);
		CHECK(recomp_hook_senran_blend_jointmap_grow(&cpu) == 0,
		      "blend jointmap hook must let original run");
		CHECK(RD32(slots) != old1 && RD32(slots + 4) != old2,
		      "recovery slots not grown");
		CHECK(RD32(RD32(slots)) == 0xcafebabeu,
		      "recovery lost head record");
		int sc = 0, so = 0;
		CHECK(senran_buf_prefix(self, RD32(slots), &sc, &so) && sc == 453,
		      "recovery slot cap=%d", sc);
	}
	/* 10. implausible need refused, instance untouched */
	{
		uint32_t self = mk_instance(&cpu, 245, 0);
		uint32_t buf0 = RD32(self + 8);
		cpu.r[0] = self; cpu.r[1] = mk_obj(9000, NULL);
		recomp_hook_senran_settmo_grow(&cpu);
		CHECK(RD32(self + 8) == buf0 && (int)RD32(self + 0xc) == 245,
		      "refused need mutated instance");
	}

	/* 11. v160 Init pre-grow512: orig skeleton, tail unmapped,
	 * full Kurumi clip writes in bounds without on-demand grow */
	{
		const int caps[] = {245, 82, 126};
		const int clips[] = {455, 165, 150};
		for (unsigned i = 0; i < sizeof caps / sizeof *caps; i++) {
			uint32_t self = heap_next; heap_next += 0x100;
			memset(G(self), 0, 0x100);
			uint32_t lender = heap_next; heap_next += (uint32_t)(caps[i] * 44 + 64);
			memset(G(lender), 0, (size_t)caps[i] * 44);
			memset(G(lender + (uint32_t)caps[i] * 44), 0x5a, 64);
			cpu.r[0] = self; cpu.r[1] = (uint32_t)caps[i]; cpu.r[2] = lender;
			cpu.r[14] = 0x8101b783u;
			CHECK(recomp_hook_senran_tmo_init_pregrow(&cpu) == 1,
			      "pregrow cap=%d not replaced", caps[i]);
			CHECK((int)RD32(self + 0xc) == 512, "pregrow cap field");
			int pc = 0, po = 0;
			CHECK(senran_buf_prefix(self, RD32(self + 8), &pc, &po) &&
			      pc == 512 && po == caps[i],
			      "pregrow prefix pc=%d po=%d", pc, po);
			CHECK((int16_t)RD16(RD32(self + 8) + (uint32_t)(caps[i] - 1) * 44u + 0x24u) == caps[i] - 1,
			      "pregrow head joint");
			if (caps[i] < 512)
				CHECK((int16_t)RD16(RD32(self + 8) + (uint32_t)caps[i] * 44u + 0x24u) == -1,
				      "pregrow tail joint");
			unsigned grows0 = senran_grow_count;
			call_settmo(&cpu, self, mk_obj(clips[i], NULL));
			CHECK(senran_grow_count == grows0,
			      "pregrow clip=%d still on-demand grew", clips[i]);
			CHECK(canary_ok(lender, caps[i]), "pregrow lender canary");
		}
		/* alloc failure: original Init must run (return 0) */
		uint32_t self = heap_next; heap_next += 0x100; memset(G(self), 0, 0x100);
		fail_next_alloc = 1;
		cpu.r[0] = self; cpu.r[1] = 245; cpu.r[2] = 0;
		CHECK(recomp_hook_senran_tmo_init_pregrow(&cpu) == 0,
		      "pregrow alloc failure must fall back");
	}
	/* 12. v160 blend: stock slots NOT realloc'd (152->152 bug);
	 * pre-grown base grows slots once to 512 on SetTmoBlend */
	{
		uint32_t self = mk_instance(&cpu, 152, 3);
		uint32_t slots = RD32(self + 0x50);
		uint32_t s0 = RD32(slots), s1 = RD32(slots + 4);
		WR16(self + 0x4a, 3);
		cpu.r[0] = self; cpu.r[1] = mk_list(NULL, 0);
		CHECK(recomp_hook_senran_blend_jointmap_grow(&cpu) == 0,
		      "stock blend jointmap");
		CHECK(RD32(slots) == s0 && RD32(slots + 4) == s1,
		      "stock blend slots realloc'd (v159 bug)");
		/* pre-grown blend base orig245 cap512, slots 245 */
		uint32_t b = mk_instance(&cpu, 245, 3);
		uint32_t bslots = RD32(b + 0x50);
		cpu.r[0] = b; cpu.r[1] = 245; cpu.r[2] = RD32(b + 8);
		/* simulate BlendConstruct Init pre-grow on base only */
		CHECK(recomp_hook_senran_tmo_init_pregrow(&cpu) == 1, "blend pregrow");
		WR32(b, SENRAN_BLEND_VPTR); WR16(b + 0x48, 3); WR16(b + 0x4a, 3);
		WR32(b + 0x50, bslots);
		uint32_t list = heap_next; heap_next += 0x200; memset(G(list), 0, 0x200);
		WR32(list, mk_obj(453, NULL)); WR32(list + 4, mk_obj(455, NULL));
		WR32(list + 0x110, 2);
		cpu.r[0] = b; cpu.r[1] = list;
		recomp_hook_senran_settmoblend_grow(&cpu);
		int sc = 0, so = 0;
		CHECK(senran_buf_prefix(b, RD32(bslots), &sc, &so) && sc == 512 && so == 245,
		      "pregrow blend slot cap=%d orig=%d", sc, so);
		guest_settmo_write(RD32(bslots), 455);
		uint32_t slot_after = RD32(bslots);
		cpu.r[0] = b; cpu.r[1] = mk_list(NULL, 0);
		recomp_hook_senran_blend_jointmap_grow(&cpu);
		CHECK(RD32(bslots) == slot_after, "blend slot regrown");
	}
	/* 13. v161 selective pre-grow: stock/Miyabi/Gintoki/weapon caps
	 * unchanged (return 0), blend construct only Kurumi caps */
	{
		const int stock[] = {13, 60, 67, 71, 74, 128, 136, 141, 152, 193, 205, 208, 455};  /* v162: Kurumi skeleton 455 stays 455 */
		for (unsigned i = 0; i < sizeof stock / sizeof *stock; i++) {
			uint32_t self = heap_next; heap_next += 0x100;
			memset(G(self), 0, 0x100);
			cpu.r[0] = self; cpu.r[1] = (uint32_t)stock[i]; cpu.r[2] = 0;
			CHECK(recomp_hook_senran_tmo_init_pregrow(&cpu) == 0,
			      "v161 stock cap=%d pre-grown", stock[i]);
			cpu.r[0] = self; cpu.r[1] = (uint32_t)stock[i];
			cpu.r[2] = 4; cpu.r[3] = 0x123400u;
			recomp_hook_senran_blend_construct_diag(&cpu);
			CHECK(cpu.r[1] == (uint32_t)stock[i] && cpu.r[3] == 0x123400u,
			      "v161 stock blend bone=%d changed", stock[i]);
		}
		const int kurumi[] = {245, 82, 126};
		for (unsigned i = 0; i < 3; i++) {
			cpu.r[0] = 0x400000u; cpu.r[1] = (uint32_t)kurumi[i];
			cpu.r[2] = 4; cpu.r[3] = 0x123400u;
			recomp_hook_senran_blend_construct_diag(&cpu);
			CHECK(cpu.r[1] == 512 && cpu.r[3] == 0,
			      "v161 kurumi blend bone=%d not pre-grown", kurumi[i]);
		}
	}
	/* 14. v161 SetScript guard: missing src -> empty fallback;
	 * donor clone; valid src -> original; alloc-fail -> repair;
	 * clear zeroes fallback slots (no double-free) */
	{
		memset(G(SENRAN_SCRIPT_TABLE), 0, 57 * 0x1c);
		WR32(SENRAN_CHUNK_COUNT_ADDR, 8192);
		uint32_t cbase = heap_next; heap_next += 8192 * 0x90;
		memset(G(cbase), 0, 8192 * 0x90);
		WR32(SENRAN_CHUNK_BASE_ADDR, cbase);
		/* act-size provenance entry */
		WR32(cbase + 0x900 * 0x90 + 0x10, 4);
		WR32(cbase + 0x900 * 0x90 + 0x18, 0x500000u);
		WR32(cbase + 0x900 * 0x90 + 0x1c, 15562944u);
		/* id21 src missing, no donor -> empty */
		cpu.r[0] = 21; cpu.r[14] = 0x811160fdu;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1, "v161 id21 not skipped");
		CHECK(senran_script_slot_valid(21), "v161 id21 empty slot invalid");
		CHECK(RD32(RD32(senran_script_slot(21) + 0xcu)) == 0xA111u,
		      "v161 empty anim obj not parser-built");
		CHECK(mock_setscript_calls == 0, "v161 original ran on missing src");
		/* donor: seed slot 3 valid, id22 missing -> clone */
		uint32_t d = senran_script_slot(3);
		for (int i = 0; i < 7; i++) WR32(d + (uint32_t)i * 4u, 0x310000u + (uint32_t)i * 4u);
		WR32(d + 0x18u, RD32(d + 0xcu));
		cpu.r[0] = 22;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1, "v161 id22");
		CHECK(RD32(senran_script_slot(22) + 0xcu) == RD32(d + 0xcu),
		      "v161 donor clone obj");
		/* valid src id23 -> original runs, slot valid */
		uint32_t anim = heap_next; heap_next += 0x1000; memset(G(anim), 0, 0x1000);
		WR32(anim, 104); WR32(anim + 4, 397); WR32(anim + 8, 75);
		uint32_t atk = heap_next; heap_next += 0x1000; memset(G(atk), 0, 0x1000);
		WR32(atk, 0x67u);
		uint32_t ai = heap_next; heap_next += 0x4000; memset(G(ai), 0, 0x4000);
		WR32(ai + 0x33b4, 555);
		mock_chunk_src[0x127c + 23] = anim;
		mock_chunk_src[0x129f + 23] = atk;
		mock_chunk_src[0x12c2 + 23] = ai;
		cpu.r[0] = 23;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1, "v161 id23 wrapper");
		CHECK(mock_setscript_calls == 1 && senran_script_slot_valid(23),
		      "v161 valid src original/slot");
		/* alloc failure in original id24 -> donor repair */
		mock_chunk_src[0x127c + 24] = anim;
		mock_chunk_src[0x129f + 24] = atk;
		mock_chunk_src[0x12c2 + 24] = ai;
		mock_setscript_alloc_fail = 1;
		cpu.r[0] = 24;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1, "v161 id24");
		mock_setscript_alloc_fail = 0;
		CHECK(senran_script_slot_valid(24), "v161 alloc-fail repair invalid");
		/* ai parse guard regs: src=r1 dst=r2 */
		uint32_t dst = heap_next; heap_next += 0x4000; memset(G(dst), 0x5a, 0x4000);
		cpu.r[0] = 100; cpu.r[1] = 0; cpu.r[2] = dst; cpu.r[13] = 0x800000u;
		WR32(cpu.r[13], 0x999u);
		CHECK(recomp_hook_senran_ai_parse_guard(&cpu) == 1, "v161 ai guard");
		CHECK(RD32(dst) == 0, "v161 ai fallback-zero");
		/* clear: fallback slots zeroed, donor slot untouched */
		recomp_hook_senran_script_clear_guard(&cpu);
		CHECK(RD32(senran_script_slot(21) + 0x18u) == 0 &&
		      RD32(senran_script_slot(22) + 0x18u) == 0 &&
		      RD32(senran_script_slot(24) + 0x18u) == 0,
		      "v161 clear fallback slots");
		CHECK(RD32(d + 0x18u) != 0, "v161 clear donor untouched");
	}
	/* 15. v161 attack fix: header-skip validator, zako mapping,
	 * fallback param copies, retry/desync, empty RA, second Mulai */
	{
		const int pl01_groups[10] = {12, 18, 11, 0, 6, 0, 7, 1, 1, 1};
		uint32_t pl01_atk = mk_atk_src(pl01_groups, 5);
		CHECK(senran_attack_src_ok(pl01_atk),
		      "pl01 attack header0x67 groups rejected (FB no-attack)");
		const int bad_groups[10] = {4097, 0, 0, 0, 0, 0, 0, 0, 0, 0};
		CHECK(!senran_attack_src_ok(mk_atk_src(bad_groups, 0)),
		      "attack group count 4097 accepted");
		CHECK(!senran_attack_src_ok(mk_atk_src(pl01_groups, 4097)),
		      "attack tail count 4097 accepted");
		CHECK(!senran_attack_src_ok(0), "attack null accepted");
		/* direct parse guard: valid attack at attack RA passes */
		cpu.r[0] = pl01_atk; cpu.r[1] = heap_next; heap_next += 0x100;
		cpu.r[2] = 0; cpu.r[14] = 0x81078d1fu;
		CHECK(recomp_hook_senran_act_parse_diag(&cpu) == 0,
		      "attack parse guard FALLBACK-ZERO valid pl01");
		/* mapping exact: id1, 2, 36, 37, 41, 52, 56 */
		uint32_t af, kf, iif;
		senran_script_files(1, &af, &kf, &iif);
		CHECK(af == 0x127d && kf == 0 && iif == 0, "map id1");
		senran_script_files(2, &af, &kf, &iif);
		CHECK(af == 0x127e && kf == 0x12a1 && iif == 0x12c4, "map id2");
		senran_script_files(36, &af, &kf, &iif);
		CHECK(af == 0x12a0 && kf == 0x12c3 && iif == 0x12e6, "map id36");
		senran_script_files(37, &af, &kf, &iif);
		CHECK(af == 0x12e8 && kf == 0x12fc && iif == 0x1310, "map id37");
		senran_script_files(41, &af, &kf, &iif);
		CHECK(af == 0x12ec && kf == 0x1300 && iif == 0x1314, "map id41");
		senran_script_files(52, &af, &kf, &iif);
		CHECK(af == 0x12f7 && kf == 0x130b && iif == 0x131f, "map id52");
		senran_script_files(56, &af, &kf, &iif);
		CHECK(af == 0x12fb && kf == 0x130f && iif == 0x1323, "map id56");
		/* id3 (FB pl1) + id41/id52 zako: valid src at mapped
		 * files only -> original runs, no fallback */
		reset_script_state(&cpu);
		set_script_srcs(3, mk_anim_src(), pl01_atk, mk_ai_src());
		set_script_srcs(41, mk_anim_src(), mk_atk_src(pl01_groups, 5), mk_ai_src());
		set_script_srcs(52, mk_anim_src(), mk_atk_src(pl01_groups, 5), mk_ai_src());
		cpu.r[0] = 3; cpu.r[14] = 0x811160fdu;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[3],
		      "id3 valid attack fell back");
		cpu.r[0] = 41;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 2 && !senran_script_fallback[41],
		      "id41 zako mapping fell back");
		cpu.r[0] = 52;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 3 && !senran_script_fallback[52],
		      "id52 zako mapping fell back");
		/* fallback param copies id10 (sb8): enemy+player+overlay */
		reset_script_state(&cpu);
		seed_donor(3);
		uint32_t enemy_src = mk_pattern(0x500, 0x11);
		uint32_t player_src = mk_pattern(0x68c, 0x77);
		mock_chunk_src[0x18d8 + 10] = enemy_src;
		mock_chunk_src[0x18b5 + 10] = player_src;
		cpu.r[0] = 10;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[10] == 1, "id10 donor fallback");
		uint32_t enemy_dst = SENRAN_PARAM_ENEMY + 8 * 0x500;
		uint32_t player_dst = SENRAN_PARAM_PLAYER + 8 * 0x68c;
		CHECK(pattern_ok(player_dst, 0x68c, 0x77), "player param copy");
		CHECK(pattern_ok(enemy_dst, 0x30, 0x77),
		      "enemy overlay first 0x30 from player");
		CHECK(pattern_ok(enemy_dst + 0x30, 0x500 - 0x30, 0x11 + 0x30),
		      "enemy param copy beyond overlay");
		/* sb36 extra copy, no player row: id56 empty fallback */
		reset_script_state(&cpu);
		mock_chunk_src[0x18d8 + 56] = mk_pattern(0x518, 0x21);
		cpu.r[0] = 56;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[56] == 2, "id56 empty fallback");
		CHECK(pattern_ok(SENRAN_PARAM_ENEMY + 54 * 0x500, 0x500, 0x21),
		      "id56 enemy param copy");
		CHECK(pattern_ok(SENRAN_PARAM_EXTRA, 0x18, 0x21 + 0x500),
		      "id56 sb36 extra 0x18 copy");
		CHECK(zero_ok(SENRAN_PARAM_PLAYER, 0x100),
		      "id56 player param must stay zero");
		/* late enemy param: player first, enemy loads later,
		 * overlay re-applied on keep-fallback */
		reset_script_state(&cpu);
		mock_chunk_src[0x18b5 + 11] = mk_pattern(0x68c, 0x55);
		cpu.r[0] = 11;
		recomp_hook_senran_setscript_guard(&cpu);
		enemy_dst = SENRAN_PARAM_ENEMY + 9 * 0x500;
		CHECK(pattern_ok(enemy_dst, 0x30, 0x55) &&
		      zero_ok(enemy_dst + 0x30, 0x100),
		      "id11 player-only overlay");
		mock_chunk_src[0x18d8 + 11] = mk_pattern(0x500, 0x33);
		cpu.r[0] = 11;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[11] == 2, "id11 keep fallback");
		CHECK(pattern_ok(enemy_dst, 0x30, 0x55) &&
		      pattern_ok(enemy_dst + 0x30, 0x500 - 0x30, 0x33 + 0x30),
		      "id11 late enemy copy + overlay re-applied");
		/* empty RA per type + no FALLBACK-ZERO markers, then
		 * replace-real retires allocs, clear frees them */
		reset_script_state(&cpu);
		cpu.r[0] = 21;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[21] == 2, "id21 empty");
		CHECK(mock_anim_ra == 0x81078ce7u && mock_atk_ra == 0x81078d1fu &&
		      mock_ai_ra == 0x81078d5bu,
		      "empty parser RAs anim=%#x atk=%#x ai=%#x",
		      mock_anim_ra, mock_atk_ra, mock_ai_ra);
		uint32_t eobj = RD32(senran_script_slot(21) + 0xcu);
		CHECK(RD32(eobj) == 0xA111u && RD32(eobj + 0x14f0u) == 0xA222u &&
		      RD32(eobj + 0x1554u) == 0xA333u,
		      "empty parser markers (FALLBACK-ZERO?)");
		set_script_srcs(21, mk_anim_src(), mk_atk_src(pl01_groups, 5),
		                mk_ai_src());
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21] &&
		      senran_script_slot_valid(21),
		      "id21 replace-real on src load");
		CHECK(senran_script_retired_n > 0, "empty allocs retired");
		int retired_freed_before = 0;
		for (unsigned i = 0; i < senran_script_retired_n; i++)
			for (int k = 0; k < nallocs; k++)
				if (allocs[k].ptr == senran_script_retired[i] &&
				    allocs[k].freed)
					retired_freed_before = 1;
		CHECK(!retired_freed_before, "retired freed before clear");
		recomp_hook_senran_script_clear_guard(&cpu);
		CHECK(senran_script_retired_n == 0, "retired freed at clear");
		/* donor changed: clone zeroed, re-evaluate to empty */
		reset_script_state(&cpu);
		seed_donor(3);
		cpu.r[0] = 22;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[22] == 1, "id22 donor clone");
		uint32_t clone_obj = RD32(senran_script_slot(22) + 0xcu);
		memset(G(senran_script_slot(3)), 0, 0x1c);  /* donor gone */
		cpu.r[0] = 22;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[22] == 2 &&
		      RD32(senran_script_slot(22) + 0xcu) != clone_obj,
		      "donor-changed clone not re-evaluated");
		/* stale flag, slot changed to real: untouched, original */
		reset_script_state(&cpu);
		cpu.r[0] = 23;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[23] == 2, "id23 empty");
		uint32_t s23 = senran_script_slot(23);
		for (int i = 0; i < 7; i++)
			WR32(s23 + (uint32_t)i * 4u, 0x3abc00u + (uint32_t)i * 4u);
		WR32(s23 + 0x18u, RD32(s23 + 0xcu));
		cpu.r[0] = 23;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 0 &&
		      !senran_script_fallback[23] &&
		      RD32(s23 + 0xcu) == 0x3abc0cu,
		      "stale-clear touched real slot");
		/* clear guard stale: slot left for original clear */
		reset_script_state(&cpu);
		cpu.r[0] = 24;
		recomp_hook_senran_setscript_guard(&cpu);
		WR32(senran_script_slot(24) + 0xcu, 0x3def00u);
		recomp_hook_senran_script_clear_guard(&cpu);
		CHECK(!senran_script_fallback[24] &&
		      RD32(senran_script_slot(24) + 0xcu) == 0x3def00u,
		      "clear-stale zeroed changed slot");
		/* partial slot cleanup: pool-free +8/+0/+4/+0x18 order */
		reset_script_state(&cpu);
		uint32_t s26 = senran_script_slot(26);
		WR32(s26, 0x81001000u); WR32(s26 + 4, 0x81002000u);
		WR32(s26 + 8, 0x81003000u); WR32(s26 + 0x18, 0x81004000u);
		cpu.r[0] = 26;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(mock_pool_free_n == 4 &&
		      mock_pool_frees[0] == 0x81003000u &&
		      mock_pool_frees[1] == 0x81001000u &&
		      mock_pool_frees[2] == 0x81002000u &&
		      mock_pool_frees[3] == 0x81004000u,
		      "partial cleanup pool-free order n=%d", mock_pool_free_n);
		CHECK(senran_script_fallback[26] == 2, "id26 empty after cleanup");
		/* second Mulai same session: clear, fallback+params
		 * again, then real; clear again, real again */
		reset_script_state(&cpu);
		mock_chunk_src[0x18d8 + 25] = mk_pattern(0x500, 0x44);
		mock_chunk_src[0x18b5 + 25] = mk_pattern(0x68c, 0x66);
		cpu.r[0] = 25;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[25] == 2, "run1 id25 empty");
		reset_script_state(&cpu);  /* script-clear + original zeroing */
		mock_chunk_src[0x18d8 + 25] = mk_pattern(0x500, 0x44);
		mock_chunk_src[0x18b5 + 25] = mk_pattern(0x68c, 0x66);
		cpu.r[0] = 25;
		recomp_hook_senran_setscript_guard(&cpu);
		enemy_dst = SENRAN_PARAM_ENEMY + 23 * 0x500;
		CHECK(senran_script_fallback[25] == 2 &&
		      pattern_ok(enemy_dst, 0x30, 0x66) &&
		      pattern_ok(enemy_dst + 0x30, 0x500 - 0x30, 0x44 + 0x30),
		      "run2 id25 fallback+params recopied");
		set_script_srcs(25, mk_anim_src(), mk_atk_src(pl01_groups, 5),
		                mk_ai_src());
		cpu.r[0] = 25;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[25],
		      "run2 id25 replace-real");
		reset_script_state(&cpu);
		set_script_srcs(25, mk_anim_src(), mk_atk_src(pl01_groups, 5),
		                mk_ai_src());
		cpu.r[0] = 25;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && senran_script_slot_valid(25),
		      "run3 id25 real parse after clear");
		/* id1 empty: anim RA 0x81078c1d, no params */
		reset_script_state(&cpu);
		cpu.r[0] = 1;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[1] == 2 &&
		      mock_anim_ra == 0x81078c1du &&
		      senran_script_slot_valid(1),
		      "id1 empty anim RA=%#x", mock_anim_ra);
		reset_script_state(&cpu);
	}
	/* 16. v162: chunk reload data-null, donor-construct (no
	 * empty), duplicate same-character, second Mulai reload,
	 * part-create/size vtable guards, cap455 */
	{
		const int groups[10] = {12, 18, 11, 0, 6, 0, 7, 1, 1, 1};
		uint32_t cbase = RD32(SENRAN_CHUNK_BASE_ADDR);
		/* reopen id21: entries flags6 loaded size>0 data0,
		 * reload delivers real srcs -> real parse, no fallback */
		reset_script_state(&cpu);
		uint32_t af, kf, iif;
		senran_script_files(21, &af, &kf, &iif);
		mock_reload_src[af] = mk_anim_src();
		mock_reload_src[kf] = mk_atk_src(groups, 5);
		mock_reload_src[iif] = mk_ai_src();
		mock_reload_src[0x18d8 + 21] = mk_pattern(0x500, 0x31);
		mock_reload_src[0x18b5 + 21] = mk_pattern(0x68c, 0x32);
		const uint32_t files21[3] = {af, kf, iif};
		for (int i = 0; i < 3; i++) {
			uint32_t e = cbase + files21[i] * 0x90u;
			WR32(e + 0x10u, 6); WR32(e + 0x18u, 0);
			WR32(e + 0x1cu, 148352u); WR32(e + 8u, 0xffffffffu);
			WR32(e + 0x14u, 0x1234u);
		}
		cpu.r[0] = 21; cpu.r[14] = 0x811160fdu;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21] &&
		      senran_script_slot_valid(21),
		      "v162 id21 reload real parse");
		CHECK(mock_loadchunk_calls[af] == 1 &&
		      mock_loadchunk_calls[kf] == 1 &&
		      mock_loadchunk_calls[iif] == 1,
		      "v162 id21 reload once per file");
		/* duplicate pl19 second cast: cache valid, original
		 * returns, no reload, no fallback */
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 0 &&
		      mock_loadchunk_calls[af] == 1,
		      "v162 duplicate id21 cache");
		/* second Mulai: clear resets reload attempts; chunk
		 * evicted again (data0 loaded) -> reload again */
		reset_script_state(&cpu);
		mock_reload_src[af] = mk_anim_src();
		mock_reload_src[kf] = mk_atk_src(groups, 5);
		mock_reload_src[iif] = mk_ai_src();
		for (int i = 0; i < 3; i++) {
			uint32_t e = cbase + files21[i] * 0x90u;
			WR32(e + 0x10u, 6); WR32(e + 0x18u, 0); WR32(e + 0x14u, 0x1234u);
		}
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21],
		      "v162 second Mulai id21 reload again");
		/* reload still missing + no parsed donor -> construct
		 * donor id2 by load+parse, clone, NOT empty */
		reset_script_state(&cpu);
		uint32_t daf, dkf, diif;
		senran_script_files(2, &daf, &dkf, &diif);
		mock_reload_src[daf] = mk_anim_src();
		mock_reload_src[dkf] = mk_atk_src(groups, 5);
		mock_reload_src[diif] = mk_ai_src();
		for (int i = 0; i < 3; i++) {
			uint32_t e = cbase + files21[i] * 0x90u;
			WR32(e + 0x10u, 6); WR32(e + 0x18u, 0); WR32(e + 0x14u, 0x1234u);
			uint32_t de = cbase + (i == 0 ? daf : i == 1 ? dkf : diif) * 0x90u;
			WR32(de + 0x14u, 0x1234u); WR32(de + 0x10u, 0);
		}
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[21] == 1 &&
		      senran_script_donor[21] == 2 &&
		      senran_script_slot_valid(21) &&
		      RD32(senran_script_slot(21) + 0xcu) ==
		          RD32(senran_script_slot(2) + 0xcu),
		      "v162 donor-construct id2 clone, no empty");
		/* donor construct impossible -> empty last resort */
		reset_script_state(&cpu);
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[21] == 2,
		      "v162 empty only when donor construct fails");
		reset_script_state(&cpu);
		/* part-create guard: broken c4 vtable+0x80 -> skip;
		 * valid vtables -> original runs */
		uint32_t owner = heap_next; heap_next += 0x100; memset(G(owner), 0, 0x100);
		uint32_t parts = heap_next; heap_next += 0x1000; memset(G(parts), 0, 0x1000);
		WR32(owner + 0x28u, parts);
		uint32_t desc = heap_next; heap_next += 0x100; memset(G(desc), 0, 0x100);
		uint32_t vt = heap_next; heap_next += 0x100; memset(G(vt), 0, 0x100);
		for (int i = 0; i < 0x90; i += 4) WR32(vt + (uint32_t)i, 0x81000001u);
		uint32_t objs[3];
		for (int i = 0; i < 3; i++) {
			objs[i] = heap_next; heap_next += 0x100;
			memset(G(objs[i]), 0, 0x100); WR32(objs[i], vt);
		}
		uint32_t sb = parts + 2 * 0x188u;
		WR32(sb + 0xc0u, objs[0]); WR32(sb + 0xc4u, objs[1]);
		WR32(sb + 0xc8u, objs[2]);
		cpu.r[0] = owner; cpu.r[1] = 2; cpu.r[2] = desc; cpu.r[3] = 0;
		cpu.r[14] = 0x810f19a1u;
		CHECK(recomp_hook_senran_part_create_guard(&cpu) == 0,
		      "v162 part guard valid vtables");
		uint32_t badvt = heap_next; heap_next += 0x100;
		memset(G(badvt), 0, 0x100);
		for (int i = 0; i < 0x90; i += 4) WR32(badvt + (uint32_t)i, 0x81000001u);
		WR32(badvt + 0x80u, 0);   /* gen2 crash slot */
		WR32(objs[1], badvt);
		CHECK(recomp_hook_senran_part_create_guard(&cpu) == 1,
		      "v162 part guard vtbl+80=0 skip");
		WR32(sb + 0xc4u, 0);
		CHECK(recomp_hook_senran_part_create_guard(&cpu) == 1,
		      "v162 part guard null c4 skip");
		/* size guard: sub vtbl+0x18=0 -> zero sub, original;
		 * tmd=0 -> size0 skip; valid -> untouched */
		WR32(desc, 0x500000u); WR32(desc + 4u, objs[0]);
		WR32(objs[0], vt);
		cpu.r[0] = desc; cpu.r[14] = 0x810f1265u;
		CHECK(recomp_hook_senran_part_size_guard(&cpu) == 0 &&
		      RD32(desc + 4u) == objs[0],
		      "v162 size guard valid");
		uint32_t badvt2 = heap_next; heap_next += 0x100;
		memset(G(badvt2), 0, 0x100); WR32(objs[0], badvt2);
		CHECK(recomp_hook_senran_part_size_guard(&cpu) == 0 &&
		      RD32(desc + 4u) == 0,
		      "v162 size guard zero-sub");
		WR32(desc, 0);
		CHECK(recomp_hook_senran_part_size_guard(&cpu) == 1 &&
		      cpu.r[0] == 0, "v162 size guard tmd0");
		/* Kurumi skeleton cap455 clip453/455: no grow/pregrow */
		uint32_t self455 = mk_instance(&cpu, 455, 0);
		uint32_t buf455 = RD32(self455 + 8);
		call_settmo(&cpu, self455, mk_obj(453, NULL));
		call_settmo(&cpu, self455, mk_obj(455, NULL));
		CHECK(RD32(self455 + 8) == buf455 &&
		      (int)RD32(self455 + 0xc) == 455,
		      "v162 cap455 skeleton untouched");
	}

	/* 17. v163 raw-deploy: exact v162 log id21 (lender1 data0,
	 * sizes 148352/80256/75456/1280/1728, raw contiguous, donor
	 * id2/id3 empty) -> real parse, no EMPTY; duplicate, clear,
	 * second Mulai, reopen, compaction, invalid/compressed/
	 * alloc-fail raw */
	{
		const int pl19_groups[10] = {12, 12, 7, 0, 4, 0, 13, 1, 1, 1};
		uint32_t cbase = RD32(SENRAN_CHUNK_BASE_ADDR);
		/* lender1 base/cap: placement offset beyond capacity */
		uint32_t lender_base = heap_next; heap_next += 0x100000;
		memset(G(lender_base), 0, 0x100000);
		WR32(SENRAN_CHUNK_GLOBAL + 0x28cu + 4u, lender_base);
		mock_lender_cap[1] = 0x80000u;
		/* exact-size raw buffers, contiguous like the log:
		 * anim, attack, param-player, ai, param-enemy */
		uint32_t raw_anim = heap_next; heap_next += 148352;
		fill_pattern(raw_anim, 148352, 0x21);
		WR32(raw_anim, 104); WR32(raw_anim + 4, 397);
		WR32(raw_anim + 8, 75); WR32(raw_anim + 0xc, 15);
		WR32(raw_anim + 0x10, 63);
		uint32_t raw_atk = heap_next; heap_next += 80256;
		CHECK(raw_atk == raw_anim + 148352, "v163 raw contiguous anim->atk");
		fill_pattern(raw_atk, 80256, 0x22);
		WR32(raw_atk, 0x67u);
		{ uint32_t cur = raw_atk + 4;
		  for (int g = 0; g < 10; g++) {
			WR32(cur, (uint32_t)pl19_groups[g]);
			cur += 4u + (uint32_t)pl19_groups[g] * 0xc8u;
		  }
		  WR32(cur + 12, 55); }
		uint32_t raw_pp = heap_next; heap_next += 1728;
		CHECK(raw_pp == raw_atk + 80256, "v163 raw contiguous atk->param-player");
		fill_pattern(raw_pp, 1728, 0x23);
		uint32_t raw_ai = heap_next; heap_next += 75456;
		CHECK(raw_ai == raw_pp + 1728, "v163 raw contiguous param-player->ai");
		fill_pattern(raw_ai, 75456, 0x24);
		WR32(raw_ai + 0x33b4, 555);
		uint32_t raw_pe = heap_next; heap_next += 1280;
		CHECK(raw_pe == raw_ai + 75456, "v163 raw contiguous ai->param-enemy");
		fill_pattern(raw_pe, 1280, 0x25);
		heap_next += 0x1000;
		const struct { uint32_t file, raw, size; } fx[5] = {
			{0x1291u, raw_anim, 148352u}, {0x12b4u, raw_atk, 80256u},
			{0x12d7u, raw_ai, 75456u}, {0x18edu, raw_pe, 1280u},
			{0x18cau, raw_pp, 1728u}};
		/* seed exact log state; reload delivers nothing */
		#define SEED_ID21() do { \
			for (int i = 0; i < 5; i++) { \
				uint32_t e = cbase + fx[i].file * 0x90u; \
				memset(G(e), 0, 0x90); \
				WR32(e, fx[i].file); WR32(e + 4, fx[i].size); \
				WR32(e + 8, 1); WR32(e + 0xc, 0x7f000u); \
				WR32(e + 0x10, 6); WR32(e + 0x14, fx[i].raw); \
				WR32(e + 0x18, 0); WR32(e + 0x1c, fx[i].size); \
				WR16(e + 0x5c, 1); WR16(e + 0x5e, 0); \
			} \
			/* donor id2/id3 empty like log: flags1 size0 raw0 */ \
			for (int d = 2; d <= 3; d++) { \
				uint32_t daf, dkf, diif; \
				senran_script_files(d, &daf, &dkf, &diif); \
				const uint32_t df[3] = {daf, dkf, diif}; \
				for (int i = 0; i < 3; i++) { \
					uint32_t e = cbase + df[i] * 0x90u; \
					memset(G(e), 0, 0x90); WR32(e + 0x10, 1); \
				} \
			} \
		} while (0)
		reset_script_state(&cpu);
		SEED_ID21();
		cpu.r[0] = 21; cpu.r[14] = 0x811160fdu;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21] &&
		      senran_script_slot_valid(21),
		      "v163 id21 raw-deploy real parse, no EMPTY/donor");
		CHECK(senran_raw_deploy_n == 5,
		      "v163 raw-deploy tracked n=%u (anim/atk/ai/params)",
		      senran_raw_deploy_n);
		uint32_t deployed[5];
		for (int i = 0; i < 5; i++) {
			uint32_t e = cbase + fx[i].file * 0x90u;
			deployed[i] = RD32(e + 0x18u);
			CHECK(deployed[i] && deployed[i] != fx[i].raw &&
			      (RD32(e + 0x10u) & 4u) && RD32(e + 0x1cu) == fx[i].size,
			      "v163 deployed entry file=%#x ptr=%#x", fx[i].file, deployed[i]);
			CHECK(memcmp(G(deployed[i]), G(fx[i].raw), fx[i].size) == 0,
			      "v163 deployed content file=%#x size=%u", fx[i].file, fx[i].size);
		}
		CHECK(mock_last_src[0] == deployed[0] &&
		      mock_last_src[1] == deployed[1] &&
		      mock_last_src[2] == deployed[2],
		      "v163 original SetScript read deployed anim/atk/ai");
		CHECK(RD32(deployed[0]) == 104 && RD32(deployed[0] + 4) == 397 &&
		      RD32(deployed[1]) == 0x67u &&
		      RD32(deployed[2] + 0x33b4) == 555,
		      "v163 deployed headers exact");
		/* duplicate player+enemy: cache, shared copy, no alloc */
		int nallocs_dup = nallocs;
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 0 &&
		      nallocs == nallocs_dup && senran_raw_deploy_n == 5,
		      "v163 duplicate id21 shared deployed copy");
		/* clear: undeploy + free once, entry data0 loaded cleared */
		recomp_hook_senran_script_clear_guard(&cpu);
		CHECK(senran_raw_deploy_n == 0, "v163 clear registry empty");
		for (int i = 0; i < 5; i++) {
			uint32_t e = cbase + fx[i].file * 0x90u;
			CHECK(RD32(e + 0x18u) == 0 && !(RD32(e + 0x10u) & 4u),
			      "v163 clear undeployed file=%#x", fx[i].file);
			int freed = 0;
			for (int k = 0; k < nallocs; k++)
				if (allocs[k].ptr == deployed[i]) freed = allocs[k].freed;
			CHECK(freed, "v163 clear freed deployed file=%#x", fx[i].file);
		}
		/* second Mulai same session: script table zeroed by
		 * original clear, raw still resident -> redeploy */
		memset(G(SENRAN_SCRIPT_TABLE), 0, 57 * 0x1c);
		mock_setscript_calls = 0;
		SEED_ID21();
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21] &&
		      senran_raw_deploy_n == 5,
		      "v163 second Mulai redeploy real parse");
		uint32_t deployed2 = RD32(cbase + 0x1291u * 0x90u + 0x18u);
		CHECK(deployed2 && deployed2 != deployed[0] &&
		      memcmp(G(deployed2), G(raw_anim), 148352) == 0,
		      "v163 second Mulai new deployed copy");
		/* compaction: game memmoves deployed data into lender,
		 * entry+0x18 becomes lender ptr; clear must not touch
		 * entry nor free lender ptr, only our alloc */
		uint32_t ours_atk = RD32(cbase + 0x12b4u * 0x90u + 0x18u);
		memcpy(G(lender_base), G(ours_atk), 80256);
		WR32(cbase + 0x12b4u * 0x90u + 0x18u, lender_base);
		WR32(cbase + 0x12b4u * 0x90u + 0x10u,
		     RD32(cbase + 0x12b4u * 0x90u + 0x10u) | 0x20u);
		/* duplicate cast after compaction still serves cache;
		 * fetch path serves lender copy if slot cleared */
		memset(G(SENRAN_SCRIPT_TABLE), 0, 57 * 0x1c);
		mock_setscript_calls = 0;
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21] &&
		      mock_last_src[1] == lender_base,
		      "v163 compaction-moved attack served from lender");
		recomp_hook_senran_script_clear_guard(&cpu);
		CHECK(RD32(cbase + 0x12b4u * 0x90u + 0x18u) == lender_base,
		      "v163 clear-compaction entry untouched");
		{ int freed = 0;
		  for (int k = 0; k < nallocs; k++)
			if (allocs[k].ptr == ours_atk) freed = allocs[k].freed;
		  CHECK(freed, "v163 clear-compaction ours freed once"); }
		/* reopen simulation: fresh script table + log state
		 * (statics survive in-process; registry was cleared) */
		reset_script_state(&cpu);
		SEED_ID21();
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      mock_setscript_calls == 1 && !senran_script_fallback[21] &&
		      senran_raw_deploy_n == 5,
		      "v163 reopen redeploy real parse");
		reset_script_state(&cpu);
		/* invalid raw header: no deploy, empty last resort */
		SEED_ID21();
		WR32(raw_anim + 4, 396);   /* corrupt anim count */
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[21] == 2 &&
		      RD32(cbase + 0x1291u * 0x90u + 0x18u) == 0,
		      "v163 invalid raw refused, empty only then");
		WR32(raw_anim + 4, 397);
		reset_script_state(&cpu);
		/* attack group walk beyond size: refused */
		SEED_ID21();
		WR32(raw_atk + 4, 4096);   /* group0 entries overflow size */
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[21] == 2 &&
		      RD32(cbase + 0x12b4u * 0x90u + 0x18u) == 0,
		      "v163 attack oversize walk refused");
		WR32(raw_atk + 4, 12);
		reset_script_state(&cpu);
		/* alloc failure on valid raw: fallback, then keep-
		 * fallback retry raw-deploys and replaces real */
		SEED_ID21();
		fail_next_alloc = 1;
		cpu.r[0] = 21;
		recomp_hook_senran_setscript_guard(&cpu);
		CHECK(senran_script_fallback[21] == 2,
		      "v163 alloc-fail valid raw fallback (logged)");
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      !senran_script_fallback[21] && senran_raw_deploy_n == 5,
		      "v163 alloc-fail retry replace-real raw-deploy");
		reset_script_state(&cpu);
		/* dangling raw pointer: refused without dereference */
		SEED_ID21();
		WR32(cbase + 0x1291u * 0x90u + 0x14u, 0x10u);
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      senran_script_fallback[21] == 2 &&
		      RD32(cbase + 0x1291u * 0x90u + 0x18u) == 0,
		      "v163 dangling raw ptr refused");
		reset_script_state(&cpu);
		/* RLE-compressed anim raw (decompress5e=1): deploy
		 * decompressed copy with valid header */
		SEED_ID21();
		uint32_t comp = heap_next; heap_next += 12 + 148352 + 0x100;
		WR32(comp, 148352); WR32(comp + 4, 0); WR32(comp + 8, 0);
		memcpy(G(comp + 12), G(raw_anim), 148352);
		{ uint32_t e = cbase + 0x1291u * 0x90u;
		  WR32(e + 0x14, comp); WR32(e + 4, 12 + 148352);
		  WR16(e + 0x5e, 1); }
		cpu.r[0] = 21;
		CHECK(recomp_hook_senran_setscript_guard(&cpu) == 1 &&
		      !senran_script_fallback[21] && senran_raw_deploy_n == 5 &&
		      memcmp(G(RD32(cbase + 0x1291u * 0x90u + 0x18u)),
		             G(raw_anim), 148352) == 0,
		      "v163 compressed raw decompress-deploy");
		reset_script_state(&cpu);
		#undef SEED_ID21
	}
	/* 18. cross-part hair drive: body clip HairBone/BangsBone
	 * records -> paired hair instance, chain never copied */
	{
		static uint32_t body_hashes[455], hair_hashes[150];
		static uint32_t hair_skel[126], body_skel[245];
		for (int i = 0; i < 365; i++) body_hashes[i] = 0xB0000000u + (uint32_t)i;
		for (int i = 0; i < 90; i++) body_hashes[365 + i] = senran_kurumi_hair_hashes[i];
		for (int i = 0; i < 60; i++) hair_hashes[i] = 0xC0000000u + (uint32_t)i;
		for (int i = 0; i < 90; i++) hair_hashes[60 + i] = senran_kurumi_hair_hashes[i];
		for (int i = 0; i < 67; i++) hair_skel[i] = 0xD0000000u + (uint32_t)i;
		for (int i = 0; i < 59; i++) hair_skel[67 + i] = senran_kurumi_hair_hashes[i];
		for (int i = 0; i < 245; i++) body_skel[i] = 0xB0000000u + (uint32_t)i;
		uint32_t body_obj = mk_obj(455, body_hashes);
		uint32_t hair_obj = mk_obj(150, hair_hashes);
		uint32_t body = mk_instance(&cpu, 245, 1);
		uint32_t hair = mk_instance(&cpu, 126, 1);
		call_settmo(&cpu, body, body_obj);
		call_settmo(&cpu, hair, hair_obj);
		/* mark body hair records distinctly */
		for (int i = 0; i < 90; i++)
			WR32(RD32(body + 8) + (uint32_t)(365 + i) * 44u, 0xAA100000u + (uint32_t)i);
		cpu.r[0] = body; cpu.r[1] = mk_list(body_skel, 245);
		recomp_hook_senran_jointmap_clamp(&cpu);
		cpu.r[0] = hair; cpu.r[1] = mk_list(hair_skel, 126);
		recomp_hook_senran_jointmap_clamp(&cpu);
		int copied = 0, bad = 0;
		for (int i = 0; i < 59; i++) {
			uint32_t r = RD32(hair + 8) + (uint32_t)(60 + i) * 44u;
			if (RD32(r) == 0xAA100000u + (uint32_t)i) copied++;
			if ((int16_t)RD16(r + 0x24u) != 67 + i) bad++;
			if ((int16_t)RD16(r + 0x26u) != 60 + i) bad++;
			if ((int16_t)RD16(r + 0x28u) != -1) bad++;
		}
		if (getenv("RECOMP_SENRAN_HAIR_DRIVE_OFF")) {
			CHECK(copied == 0, "hair-drive off but copied=%d", copied);
		} else {
			CHECK(copied == 59, "hair-drive copied=%d want 59", copied);
			CHECK(bad == 0, "hair-drive joint/physics fields bad=%d", bad);
			/* unmapped hair hashes (31) refused: slot untouched marker */
			CHECK(RD32(RD32(hair + 8) + 119u * 44u) != 0xAA100000u + 59u,
			      "hair-drive copied unmapped hash");
			/* non-hair hair records untouched (guest write pattern) */
			CHECK(RD32(RD32(hair + 8)) == 0x1000u,
			      "hair-drive touched non-hair record");
			/* append path: battle hair clip without hair hashes */
			static uint32_t battle_hashes[60];
			for (int i = 0; i < 60; i++) battle_hashes[i] = 0xC0000000u + (uint32_t)i;
			uint32_t battle_obj = mk_obj(60, battle_hashes);
			call_settmo(&cpu, hair, battle_obj);
			cpu.r[0] = hair; cpu.r[1] = mk_list(hair_skel, 126);
			recomp_hook_senran_jointmap_clamp(&cpu);
			int appended = 0;
			for (int i = 0; i < 59; i++) {
				uint32_t r = RD32(hair + 8) + (uint32_t)(60 + i) * 44u;
				if (RD32(r) == 0xAA100000u + (uint32_t)i &&
				    (int16_t)RD16(r + 0x24u) == 67 + i &&
				    (int16_t)RD16(r + 0x26u) == 60 + i)
					appended++;
			}
			CHECK(appended == 59, "hair-drive appended=%d want 59", appended);
			/* second character pairing: own body records only */
			uint32_t body2_obj = mk_obj(455, body_hashes);
			uint32_t hair2_obj = mk_obj(150, hair_hashes);
			uint32_t body2 = mk_instance(&cpu, 245, 1);
			uint32_t hair2 = mk_instance(&cpu, 126, 1);
			call_settmo(&cpu, body2, body2_obj);
			call_settmo(&cpu, hair2, hair2_obj);
			for (int i = 0; i < 90; i++)
				WR32(RD32(body2 + 8) + (uint32_t)(365 + i) * 44u,
				     0xBEEF0000u + (uint32_t)i);
			cpu.r[0] = hair2; cpu.r[1] = mk_list(hair_skel, 126);
			recomp_hook_senran_jointmap_clamp(&cpu);
			CHECK(RD32(RD32(hair2 + 8) + 60u * 44u) == 0xBEEF0000u,
			      "hair-drive pair2 got wrong body records %#x",
			      RD32(RD32(hair2 + 8) + 60u * 44u));
			CHECK(RD32(RD32(hair + 8) + 60u * 44u) == 0xAA100000u,
			      "hair-drive pair1 clobbered by pair2");
			/* blend slot transplant (slot0 = blend clip1 records) */
		{ uint32_t bb = mk_instance(&cpu, 245, 2);
		  uint32_t hh = mk_instance(&cpu, 126, 2);
		  uint32_t bo = mk_obj(455, body_hashes);
		  uint32_t ho = mk_obj(150, hair_hashes);
		  uint32_t blend_b[2] = { bo, bo }, blend_h[2] = { ho, ho };
		  call_settmo(&cpu, bb, bo);
		  call_settmo(&cpu, hh, ho);
		  senran_hair_register(bb, bo, blend_b, 2);
		  senran_hair_register(hh, ho, blend_h, 2);
		  /* grow slots like SetTmoBlend would, write slot records */
		  senran_grow_blend_slots(&cpu, bb, 455, 245, 245);
		  senran_grow_blend_slots(&cpu, hh, 150, 126, 126);
		  uint32_t bslot = RD32(RD32(bb + 0x50));
		  uint32_t hslot = RD32(RD32(hh + 0x50));
		  guest_settmo_write(bslot, 455);
		  guest_settmo_write(hslot, 150);
		  for (int i = 0; i < 90; i++) {
			WR32(RD32(bb + 8) + (uint32_t)(365 + i) * 44u, 0xAA200000u + (uint32_t)i);
			WR32(bslot + (uint32_t)(365 + i) * 44u, 0xAA300000u + (uint32_t)i);
		  }
		  WR16(hh + 0x4a, 2);  /* current blend count */
		  cpu.r[0] = hh; cpu.r[1] = mk_list(hair_skel, 126);
		  recomp_hook_senran_blend_jointmap_grow(&cpu);
		  CHECK(RD32(RD32(hh + 8) + 60u * 44u) == 0xAA200000u,
		        "hair-drive blend base %#x", RD32(RD32(hh + 8) + 60u * 44u));
		  CHECK(RD32(hslot + 60u * 44u) == 0xAA300000u,
		        "hair-drive blend slot %#x", RD32(hslot + 60u * 44u));
		  CHECK((int16_t)RD16(hslot + 60u * 44u + 0x26u) == 60,
		        "hair-drive blend slot physics gate");
		}
		/* stock instance never transplants */
			uint32_t stock_obj = mk_obj(141, NULL);
			uint32_t stock = mk_instance(&cpu, 141, 1);
			unsigned before = senran_hair_drive_count;
			call_settmo(&cpu, stock, stock_obj);
			cpu.r[0] = stock; cpu.r[1] = mk_list(body_skel, 141);
			recomp_hook_senran_jointmap_clamp(&cpu);
			CHECK(senran_hair_drive_count == before,
			      "hair-drive ran for stock instance");
		}
	}
	/* 19. v164 ptr-guard: exact phone fixture (body x2 cap455,
	 * hair cap455/need150 maxBlend1), tail-unmap, garbage
	 * descriptor/list/hash/stale pair refused without deref;
	 * update/DLC/base static pointers accepted */
	{
		CHECK(senran_ptr_ok(0x8190c010u) &&
		      senran_ptr_ok(0x813deb38u) &&
		      senran_ptr_ok(0x15ae3a90u) &&
		      !senran_ptr_ok(0x20u) && !senran_ptr_ok(0x1e70u) &&
		      !senran_ptr_ok(0x40000000u),
		      /* phone garbage 0x34c9e0/0x3f800000 is below the
		       * production heap min / float-like; test arena
		       * range starts lower, so not asserted here */
		      "v164 ptr range heap+static, garbage out");
		static uint32_t bh19[455], hh19[150], hs19[126], bs19[245];
		for (int i = 0; i < 365; i++) bh19[i] = 0xB0000000u + (uint32_t)i;
		for (int i = 0; i < 90; i++) bh19[365 + i] = senran_kurumi_hair_hashes[i];
		for (int i = 0; i < 60; i++) hh19[i] = 0xC0000000u + (uint32_t)i;
		for (int i = 0; i < 90; i++) hh19[60 + i] = senran_kurumi_hair_hashes[i];
		for (int i = 0; i < 67; i++) hs19[i] = 0xD0000000u + (uint32_t)i;
		for (int i = 0; i < 59; i++) hs19[67 + i] = senran_kurumi_hair_hashes[i];
		for (int i = 0; i < 245; i++) bs19[i] = 0xB0000000u + (uint32_t)i;
		uint32_t bobj = mk_obj(455, bh19), hobj = mk_obj(150, hh19);
		uint32_t bodyA = mk_instance(&cpu, 455, 3);
		uint32_t bodyB = mk_instance(&cpu, 455, 3);
		uint32_t hair = mk_instance(&cpu, 455, 1);
		WR32(hair, SENRAN_BLEND_VPTR); WR16(hair + 0x48, 1);
		call_settmo(&cpu, bodyA, bobj);
		call_settmo(&cpu, bodyB, bobj);
		call_settmo(&cpu, hair, hobj);
		/* tail unmapped at settmo, physics gate preserved */
		CHECK((int16_t)RD16(RD32(hair + 8) + 150u * 44u + 0x24u) == -1 &&
		      (int16_t)RD16(RD32(hair + 8) + 454u * 44u + 0x24u) == -1 &&
		      (int16_t)RD16(RD32(hair + 8) + 150u * 44u + 0x26u) == 150,
		      "v164 cap455/need150 tail-unmap");
		for (int i = 0; i < 90; i++) {
			WR32(RD32(bodyA + 8) + (uint32_t)(365 + i) * 44u,
			     0xAA400000u + (uint32_t)i);
			WR32(RD32(bodyB + 8) + (uint32_t)(365 + i) * 44u,
			     0xAA500000u + (uint32_t)i);
		}
		cpu.r[0] = bodyA; cpu.r[1] = mk_list(bs19, 245);
		recomp_hook_senran_jointmap_clamp(&cpu);
		cpu.r[0] = hair; cpu.r[1] = mk_list(hs19, 126);
		recomp_hook_senran_jointmap_clamp(&cpu);
		if (!getenv("RECOMP_SENRAN_HAIR_DRIVE_OFF")) {
			int copied = 0;
			for (int i = 0; i < 59; i++)
				if (RD32(RD32(hair + 8) +
				         (uint32_t)(60 + i) * 44u) ==
				    0xAA400000u + (uint32_t)i)
					copied++;
			CHECK(copied == 59,
			      "v164 phone fixture copied=%d want 59 (bodyA)",
			      copied);
			/* slot past actual hair cap refused, not written */
			int pi = -1;
			for (int i = 0; i < SENRAN_HAIR_PAIRS; i++)
				if (senran_hair_pairs[i].hair_self == hair)
					pi = i;
			int refused = 0, appended = 0;
			uint32_t before = RD32(RD32(hair + 8) + 110u * 44u);
			int c2 = senran_hair_copy_records(
				pi, RD32(bodyA + 8), bobj, 455,
				RD32(hair + 8), hobj, 100,
				&refused, &appended);
			CHECK(pi >= 0 && c2 == 40 && refused > 0 &&
			      RD32(RD32(hair + 8) + 110u * 44u) == before,
			      "v164 slot>=hair_cap c=%d refused=%d", c2, refused);
		}
		CHECK(canary_ok(RD32(hair + 8), 455),
		      "v164 hair canary after transplant");
		/* larger clip after tail-unmap: gate must not stay -1 */
		call_settmo(&cpu, hair, bobj);
		CHECK((int16_t)RD16(RD32(hair + 8) + 200u * 44u + 0x26u) == 200,
		      "v164 tail gate preserved for larger clip");
		/* garbage joint-map list: skip original, all unmapped */
		uint32_t stock = mk_instance(&cpu, 141, 1);
		call_settmo(&cpu, stock, mk_obj(141, NULL));
		cpu.r[0] = stock; cpu.r[1] = 0x20u;
		CHECK(recomp_hook_senran_jointmap_clamp(&cpu) == 1 &&
		      (int16_t)RD16(RD32(stock + 8) + 0x24u) == -1,
		      "v164 garbage jointmap list refused");
		uint32_t badlist = mk_list(NULL, 0);
		WR32(RD32(badlist) + 0xac, 0);
		cpu.r[0] = stock; cpu.r[1] = badlist;
		CHECK(recomp_hook_senran_jointmap_clamp(&cpu) == 1,
		      "v164 jointmap list vtbl+ac=0 refused");
		cpu.r[0] = 0x20u; cpu.r[1] = badlist;
		CHECK(recomp_hook_senran_jointmap_clamp(&cpu) == 1,
		      "v164 garbage jointmap owner refused");
		/* garbage hash array: no register, no deref */
		uint32_t gobj = mk_obj(150, hh19);
		WR32(RD32(gobj + 8) + 0x18, 0x40000000u);
		CHECK(senran_obj_hashes(gobj) == 0,
		      "v164 garbage hash array refused");
		uint32_t ghair = mk_instance(&cpu, 455, 1);
		call_settmo(&cpu, ghair, gobj);
		int registered = 0;
		for (int i = 0; i < SENRAN_HAIR_PAIRS; i++)
			if (senran_hair_pairs[i].hair_self == ghair)
				registered = 1;
		CHECK(!registered, "v164 garbage hair obj registered");
		/* descriptor garbage exactly as phone log */
		uint32_t desc = heap_next; heap_next += 0x100;
		memset(G(desc), 0, 0x100);
		WR32(desc, 0x20u); WR32(desc + 4, 0x1e70u);
		cpu.r[0] = desc; cpu.r[14] = 0x810ec361u;
		CHECK(recomp_hook_senran_part_size_guard(&cpu) == 1 &&
		      cpu.r[0] == 0,
		      "v165 descriptor garbage size0 no deref (was v164 zero-sub)");
		cpu.r[0] = 0x20u; cpu.r[1] = 0; cpu.r[2] = desc;
		CHECK(recomp_hook_senran_part_create_guard(&cpu) == 1,
		      "v164 garbage part-create owner refused");
		/* stale pair cleared, not dereferenced */
		if (!getenv("RECOMP_SENRAN_HAIR_DRIVE_OFF")) {
			uint32_t b3 = mk_instance(&cpu, 455, 1);
			uint32_t h3 = mk_instance(&cpu, 455, 1);
			call_settmo(&cpu, b3, bobj);
			call_settmo(&cpu, h3, hobj);
			int pi = -1;
			for (int i = 0; i < SENRAN_HAIR_PAIRS; i++)
				if (senran_hair_pairs[i].hair_self == h3)
					pi = i;
			WR32(h3, 0x3f800000u);   /* freed/reused instance */
			senran_hair_transplant(h3);
			CHECK(pi >= 0 &&
			      senran_hair_pairs[pi].hair_self == 0 &&
			      senran_hair_pairs[pi].body_self == 0,
			      "v164 stale pair cleared pi=%d", pi);
		}
	}
	/* 20. v165 heads-only/transform: plain-vptr hair register,
	 * CAT arena deploy (lender fail), getter/transform/unload
	 * guards, per-site ptr-guard counters, second Mulai/reopen */
	{
		/* plain vptr fixture is now the default (phone form) */
		uint32_t plain = mk_instance(&cpu, 141, 1);
		CHECK(RD32(plain) == SENRAN_PLAIN_VPTR &&
		      senran_hair_instance_ok(plain),
		      "v165 plain vptr %#x accepted", RD32(plain));
		/* per-site counters: many hair-register refusals must not
		 * hide a later site */
		unsigned before_total = senran_ptr_refused_count;
		for (int i = 0; i < 30; i++)
			senran_ptr_refused("hair-register", 0x20u, 0x813deb30u);
		senran_ptr_refused("v165-test-site", 0x1234u, 0x5678u);
		int site_ok = 0;
		for (int i = 0; i < 32; i++)
			if (senran_ptr_sites[i].what &&
			    !strcmp(senran_ptr_sites[i].what, "v165-test-site") &&
			    senran_ptr_sites[i].n == 1)
				site_ok = 1;
		CHECK(site_ok && senran_ptr_refused_count == before_total + 31,
		      "v165 per-site ptr-guard counters");
		/* chunk table fixture */
		uint32_t cbase = heap_next; heap_next += 8192 * 0x90;
		memset(G(cbase), 0, 8192 * 0x90);
		WR32(SENRAN_CHUNK_BASE_ADDR, cbase);
		WR32(SENRAN_CHUNK_COUNT_ADDR, 8192);
		memset(G(SENRAN_CHUNK_GLOBAL), 0, 0x600);
		/* Kurumi CAT file 0xc51: lender 1 placement fails like phone */
		const uint32_t file = 0xc51u;
		uint32_t e = cbase + file * 0x90u;
		WR32(e, file); WR32(e + 8u, 1); WR32(e + 0xcu, 0);
		WR32(e + 0x10u, 4u); WR32(e + 0x14u, 0x300000u);
		mock_cat_cpu_cap[file] = 0x400000u;   /* ~4 MB CPU arena */
		mock_cat_gpu_cap[file] = 0x800000u;
		mock_cat_place_fail = 1;
		int allocs_before = mock_pool_alloc_calls;
		cpu.r[0] = file; cpu.r[1] = 0x300000u;
		CHECK(recomp_hook_senran_cat_arena(&cpu) == 1,
		      "v165 cat-arena hook skips original");
		uint32_t cpu_base = RD32(e + 0x70u), gpu_base = RD32(e + 0x74u);
		CHECK(senran_ptr_ok(cpu_base) && senran_ptr_ok(gpu_base) &&
		      RD32(e + 0x60u) == 0 && RD32(e + 0x64u) == 0,
		      "v165 arena bases deployed cpu=%#x gpu=%#x",
		      cpu_base, gpu_base);
		CHECK(mock_pool_alloc_calls == allocs_before + 2 &&
		      mock_pool_last_type == 1 && mock_pool_last_align == 256,
		      "v165 pool alloc cpu type0/16 + gpu type1/256");
		CHECK(zero_ok(cpu_base, 0x1000) && zero_ok(gpu_base, 0x1000),
		      "v165 arena zeroed");
		/* unlinked from lender lists, heads cleared */
		CHECK(RD32(e + 0x78u) == e && RD32(e + 0x7cu) == e &&
		      RD32(e + 0x80u) == e && RD32(e + 0x84u) == e &&
		      (int32_t)RD32(SENRAN_CHUNK_GLOBAL + 0x8u + 4u) == -1 &&
		      (int32_t)RD32(SENRAN_CHUNK_GLOBAL + 0x144u + 4u) == -1,
		      "v165 compaction unlink + head clear");
		/* constructors now land ptr-ok: TMD at base+0x20 (phone
		 * tmd=0x20 was cursor with base 0), sub at base+offset */
		WR32(e + 0x38u, cpu_base + 0x20u); WR16(e + 0x50u, 4);
		WR32(e + 0x3cu, cpu_base + 0x34c9e0u); WR16(e + 0x52u, 4);
		cpu.r[0] = file; cpu.r[1] = 0;
		CHECK(recomp_hook_senran_get_tmd(&cpu) == 0,
		      "v165 getTmd deployed passes");
		cpu.r[0] = file; cpu.r[1] = 1;
		CHECK(recomp_hook_senran_get_sub(&cpu) == 0,
		      "v165 getSub deployed passes");
		/* transform lookup sub=1 fileId=0xc51 (phone crash):
		 * valid obj/vtable passes, garbage refused return 0 */
		uint32_t subarr = RD32(e + 0x3cu);
		uint32_t obj = heap_next; heap_next += 0x100;
		memset(G(obj), 0, 0x100);
		WR32(obj + 0x18u, 0x81053449u);
		WR32(obj + 0x10u, 0x81053048u);
		WR32(subarr + 20u, obj);
		cpu.r[0] = file; cpu.r[1] = 1;
		CHECK(recomp_hook_senran_sub_call18(&cpu) == 0,
		      "v165 transform sub=1 valid passes");
		CHECK(recomp_hook_senran_sub_call10(&cpu) == 0,
		      "v165 sub_call10 valid passes");
		WR32(obj + 0x18u, 0);   /* phone blx [obj+0x18]=0 */
		cpu.r[0] = file; cpu.r[1] = 1; cpu.r[0] = file;
		CHECK(recomp_hook_senran_sub_call18(&cpu) == 1 &&
		      cpu.r[0] == 0,
		      "v165 transform vtable 0 refused return 0");
		WR32(subarr + 20u, 0x99b0u);   /* phone garbage obj */
		cpu.r[0] = file; cpu.r[1] = 1;
		CHECK(recomp_hook_senran_sub_call18(&cpu) == 1 &&
		      cpu.r[0] == 0,
		      "v165 transform garbage obj refused");
		cpu.r[0] = file; cpu.r[1] = 99;   /* out of range: original */
		CHECK(recomp_hook_senran_sub_call18(&cpu) == 0,
		      "v165 transform out-of-range left to original");
		/* undeployed descriptor exactly as phone: getters refuse */
		const uint32_t file2 = 0xc52u;
		uint32_t e2 = cbase + file2 * 0x90u;
		WR32(e2, file2); WR32(e2 + 8u, 1); WR32(e2 + 0x10u, 4u);
		WR32(e2 + 0x38u, 0x20u); WR16(e2 + 0x50u, 4);
		WR32(e2 + 0x3cu, 0x1e70u); WR16(e2 + 0x52u, 4);   /* phone 0x34c9e0 is below production heap min; test arena starts lower */
		cpu.r[0] = file2; cpu.r[1] = 0;
		CHECK(recomp_hook_senran_get_tmd(&cpu) == 1 && cpu.r[0] == 0,
		      "v165 getTmd tmd=0x20 refused");
		cpu.r[0] = file2; cpu.r[1] = 1;
		CHECK(recomp_hook_senran_get_sub(&cpu) == 1 && cpu.r[0] == 0,
		      "v165 getSub offset-like refused");
		cpu.r[0] = file2; cpu.r[1] = 1;
		CHECK(recomp_hook_senran_sub_call18(&cpu) == 1 &&
		      cpu.r[0] == 0,
		      "v165 transform undeployed refused, never blx 0");
		/* unload guard clears undeployed descriptor */
		cpu.r[0] = file2;
		CHECK(recomp_hook_senran_cat_unload_guard(&cpu) == 1 &&
		      RD32(e2 + 0x38u) == 0 && RD32(e2 + 0x3cu) == 0 &&
		      !(RD32(e2 + 0x10u) & 4u),
		      "v165 unload undeployed cleared");
		/* part size from tmd=0x20: size 0, original skipped */
		uint32_t desc = heap_next; heap_next += 0x100;
		memset(G(desc), 0, 0x100);
		WR32(desc, 0x20u); WR32(desc + 4, 0x99b0u);
		cpu.r[0] = desc; cpu.r[14] = 0x810ec361u;
		CHECK(recomp_hook_senran_part_size_guard(&cpu) == 1 &&
		      cpu.r[0] == 0,
		      "v165 part-size tmd=0x20 size0");
		/* second Mulai/reopen: bases kept, no double alloc;
		 * cleared base reinstalls tracked arena */
		allocs_before = mock_pool_alloc_calls;
		cpu.r[0] = file; cpu.r[1] = 0x300000u;
		recomp_hook_senran_cat_arena(&cpu);
		CHECK(mock_pool_alloc_calls == allocs_before &&
		      RD32(e + 0x70u) == cpu_base,
		      "v165 second Mulai arena reuse, no double alloc");
		WR32(e + 0x70u, 0);
		recomp_hook_senran_cat_arena(&cpu);
		CHECK(mock_pool_alloc_calls == allocs_before &&
		      RD32(e + 0x70u) == cpu_base,
		      "v165 cleared base tracked reuse");
		/* alloc failure contained: base stays 0, guards refuse */
		const uint32_t file3 = 0xc53u;
		uint32_t e3 = cbase + file3 * 0x90u;
		WR32(e3, file3); WR32(e3 + 8u, 1); WR32(e3 + 0x10u, 4u);
		mock_cat_cpu_cap[file3] = 0x100000u;
		mock_cat_gpu_cap[file3] = 0;
		mock_pool_alloc_fail = 1;
		fail_next_alloc = 1;   /* v166: malloc fallback also fails */
		cpu.r[0] = file3; cpu.r[1] = 0x300000u;
		recomp_hook_senran_cat_arena(&cpu);
		mock_pool_alloc_fail = 0;
		WR32(e3 + 0x38u, 0x20u); WR16(e3 + 0x50u, 2);
		cpu.r[0] = file3; cpu.r[1] = 0;
		CHECK(RD32(e3 + 0x70u) == 0 &&
		      recomp_hook_senran_get_tmd(&cpu) == 1,
		      "v166 pool+malloc alloc-fail contained by getter guard");
		/* stock deployed entry untouched (Miyabi/Ryobi form):
		 * ptr-ok bases, no pool alloc */
		const uint32_t file4 = 0xc54u;
		uint32_t e4 = cbase + file4 * 0x90u;
		uint32_t stock_base = heap_next; heap_next += 0x100000;
		memset(G(stock_base), 0, 0x100000);
		WR32(e4, file4); WR32(e4 + 8u, 1); WR32(e4 + 0x10u, 4u);
		WR32(e4 + 0x70u, stock_base); WR32(e4 + 0x74u, stock_base);
		mock_cat_cpu_cap[file4] = 0x80000u;
		mock_cat_gpu_cap[file4] = 0x80000u;
		allocs_before = mock_pool_alloc_calls;
		cpu.r[0] = file4; cpu.r[1] = 0x300000u;
		recomp_hook_senran_cat_arena(&cpu);
		CHECK(mock_pool_alloc_calls == allocs_before &&
		      RD32(e4 + 0x70u) == stock_base,
		      "v165 stock deployed arena untouched");
		mock_cat_place_fail = 0;
	}
	/* 21. v166 phone replay 2026-12-20 07:43 importer165 patch ON:
	 * lender=1 placement fails AND type0 pool full (12/12 CPU caps
	 * 64..3967680 ALLOC FAILED, zero deploy, call to 0 lr
	 * 0x810ed3c1). Malloc fallback must deploy every arena,
	 * descriptors land ptr-ok, getters/transform pass, second
	 * Mulai reuses with no new alloc. */
	{
		uint32_t cbase = RD32(SENRAN_CHUNK_BASE_ADDR);
		static const struct { uint32_t file, cpu_cap; } phone[] = {
			{0x487u, 3459616u}, {0x407u, 3967680u},
			{0x4b5u, 3835760u}, {0xb59u, 64u}, {0x318u, 848224u},
			{0x37cu, 790080u},
		};
		mock_cat_place_fail = 1;
		mock_pool_alloc_fail = 1;   /* pool full, even cap=64 */
		for (unsigned i = 0; i < sizeof phone / sizeof *phone; i++) {
			uint32_t f = phone[i].file;
			uint32_t e = cbase + f * 0x90u;
			memset(G(e), 0, 0x90);
			WR32(e, f); WR32(e + 8u, 1); WR32(e + 0xcu, 0);
			WR32(e + 0x10u, 4u); WR32(e + 0x14u, 0x300000u);
			/* GPU base already lender-deployed on phone
			 * (arena74 ptr-ok in cat-guard lines) */
			uint32_t gpu_base = heap_next; heap_next += 0x10000;
			memset(G(gpu_base), 0, 0x10000);
			WR32(e + 0x74u, gpu_base);
			mock_cat_cpu_cap[f] = phone[i].cpu_cap;
			mock_cat_gpu_cap[f] = 0x80000u;
			int pool_before = mock_pool_alloc_calls;
			int guest_before = nallocs;
			cpu.r[0] = f; cpu.r[1] = 0x300000u;
			CHECK(recomp_hook_senran_cat_arena(&cpu) == 1,
			      "v166 phone file=%#x hook", f);
			uint32_t base = RD32(e + 0x70u);
			CHECK(senran_ptr_ok(base) && !(base & 15u) &&
			      RD32(e + 0x60u) == 0 &&
			      RD32(e + 0x74u) == gpu_base,
			      "v166 phone file=%#x cpu arena malloc-deployed base=%#x cap=%u",
			      f, base, phone[i].cpu_cap);
			CHECK(mock_pool_alloc_calls == pool_before + 1 &&
			      nallocs == guest_before + 1 &&
			      alloc_size_of(base) >= (int)phone[i].cpu_cap,
			      "v166 phone file=%#x pool tried once, malloc fallback sized",
			      f);
			CHECK(zero_ok(base, phone[i].cpu_cap < 0x1000 ?
			              phone[i].cpu_cap : 0x1000),
			      "v166 phone file=%#x arena zeroed", f);
			CHECK(RD32(e + 0x78u) == e && RD32(e + 0x7cu) == e,
			      "v166 phone file=%#x compaction unlinked", f);
			/* constructors land in arena: TMD base+0x20,
			 * sub base+offset (phone garbage was bare
			 * 0x20 / 0x34c9e0 with base 0) */
			if (phone[i].cpu_cap > 0x34d000u) {
				WR32(e + 0x38u, base + 0x20u);
				WR16(e + 0x50u, 2);
				WR32(e + 0x3cu, base + 0x34c9e0u);
				WR16(e + 0x52u, 2);
				uint32_t obj = heap_next; heap_next += 0x100;
				memset(G(obj), 0, 0x100);
				WR32(obj + 0x18u, 0x81053449u);
				WR32(base + 0x34c9e0u + 20u, obj);
				cpu.r[0] = f; cpu.r[1] = 0;
				CHECK(recomp_hook_senran_get_tmd(&cpu) == 0,
				      "v166 phone file=%#x getTmd deployed (no 0 deref lr 810ed3c1)", f);
				cpu.r[0] = f; cpu.r[1] = 1;
				CHECK(recomp_hook_senran_get_sub(&cpu) == 0 &&
				      recomp_hook_senran_sub_call18(&cpu) == 0,
				      "v166 phone file=%#x getSub+transform deployed", f);
			}
			/* second Mulai: base kept, no pool/malloc again */
			pool_before = mock_pool_alloc_calls;
			guest_before = nallocs;
			cpu.r[0] = f; cpu.r[1] = 0x300000u;
			recomp_hook_senran_cat_arena(&cpu);
			CHECK(mock_pool_alloc_calls == pool_before &&
			      nallocs == guest_before &&
			      RD32(e + 0x70u) == base,
			      "v166 phone file=%#x second Mulai reuse", f);
			/* cleared base: tracked malloc arena reinstalls */
			WR32(e + 0x70u, 0);
			recomp_hook_senran_cat_arena(&cpu);
			CHECK(nallocs == guest_before &&
			      RD32(e + 0x70u) == base,
			      "v166 phone file=%#x tracked reuse after clear", f);
		}
		/* GPU pool-full also malloc-falls-back, align 256 */
		const uint32_t gf = 0xc60u;
		uint32_t ge = cbase + gf * 0x90u;
		memset(G(ge), 0, 0x90);
		WR32(ge, gf); WR32(ge + 8u, 1); WR32(ge + 0x10u, 4u);
		mock_cat_cpu_cap[gf] = 0;
		mock_cat_gpu_cap[gf] = 0x100000u;
		cpu.r[0] = gf; cpu.r[1] = 0x300000u;
		recomp_hook_senran_cat_arena(&cpu);
		CHECK(senran_ptr_ok(RD32(ge + 0x74u)) &&
		      !(RD32(ge + 0x74u) & 255u),
		      "v166 gpu arena malloc fallback align256 base=%#x",
		      RD32(ge + 0x74u));
		mock_pool_alloc_fail = 0;
		mock_cat_place_fail = 0;
	}
	CHECK(double_frees == 0 && bad_frees == 0,
	      "double_frees=%d bad_frees=%d", double_frees, bad_frees);
	printf("joint_grow_test: %d checks, %d failed (grows=%u fails=%u "
	       "clamps=%u)\n", checks, fails, senran_grow_count,
	       senran_grow_fail_count, senran_grow_clamp_count);
	return fails ? 1 : 0;
}
