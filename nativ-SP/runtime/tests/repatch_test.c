/* REPATCH-01: a game's data mods over its app0 (runtime/core/repatch.h), the order the game's file reads see:
 * a mod's file > the update's > the game's. Synthetic: a fake game (app0), its fake update (patch0), layered by the
 * pipeline's own step (pipeline/packs.py layer, as vitarecomp import does) into fs/app0, and fake mods in fs/repatch.
 * A mod's eboot.bin / sce_module / .suprx is refused (the game's own is read); a mod switched off (<mod>.off) and
 * RECOMP_REPATCH=0 read no mod; paths outside app0 are left alone.
 * Build: cc -O1 -g -Wall -I ../core repatch_test.c -lpthread   (needs python3 on PATH: the layering step) */
/* v122 body options stub (settings.c in the runtime): defaults Normal Ikaruga, Transform Miyabi */
#include <string.h>
static int test_body_normal, test_body_transform = 1; static unsigned test_settings_gen = 1;
int settings_int(const char *key, int def) {
	if (!strcmp(key, "miyabi_body_normal")) return test_body_normal;
	if (!strcmp(key, "miyabi_body_transform")) return test_body_transform;
	return def;
}
unsigned settings_gen(void) { return test_settings_gen; }
#include "repatch.h"
#include "addcont.h"   /* v168: EVD id not installed (no alias) */
#include <assert.h>
#include <fcntl.h>
#include <unistd.h>

static char T[512];
static void put(const char *rel, const char *data) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	for (char *q = p + strlen(T) + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; }
	FILE *f = fopen(p, "wb"); assert(f); fputs(data, f); fclose(f);
}
/* what the game reads at app0:<rel>: io.c's host path (<fs>/app0/<rel>), then the mods over it */
static int got_rc;
static const char *game_reads(const char *rel) {
	static char buf[1024], fs[600], out[256];
	snprintf(fs, sizeof fs, "%s/fs", T); snprintf(buf, sizeof buf, "%s/app0/%s", fs, rel);
	got_rc = repatch_apply(buf, sizeof buf, fs, 0);
	const int fd = open(buf, O_RDONLY); if (fd < 0) return "(none)";
	const ssize_t n = read(fd, out, sizeof out - 1); close(fd);
	out[n > 0 ? n : 0] = 0; return out;
}
static int fails;
static void check(const char *what, const char *rel, const char *want, int want_rc) {
	const char *g = game_reads(rel);
	const int ok = !strcmp(g, want) && got_rc == want_rc;
	printf("%s %-46s app0:%-24s -> %-8s (rc %d)\n", ok ? "ok  " : "FAIL", what, rel, g, got_rc);
	if (!ok) { printf("      want %s (rc %d)\n", want, want_rc); fails++; }
}


/* ---- v118 per-entry Chunk overlay: synthetic filename.bin + ChunkXX.bin/.tpk + mods with
 * internal-path files. Layout: Chunk00 = H.cat[0,16) L.cat[16,32) Ninja[32,40) Motion[40,48),
 * Chunk01 = Ui/common.cat[0,8), pl01_01_H.cat points at Chunk16 (no bin: refused). */
static void putn(const char *rel, const void *data, size_t len) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	for (char *q = p + strlen(T) + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; }
	FILE *f = fopen(p, "wb"); assert(f); assert(fwrite(data, 1, len, f) == len); fclose(f);
}
static void putrep(const char *rel, char ch, int count) { char buf[256]; memset(buf, ch, sizeof buf); putn(rel, buf, (size_t)count); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }
static char chunk_fs[600];
static void chunk_fixture(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/chunkfs", T);
	static const struct { const char *name; int chunk, index; } names[] = {
		{"Model/Playable/pl01_00/pl01_00_H.cat", 0, 0},
		{"Model/Playable/pl01_00/pl01_00_L.cat", 0, 1},
		{"Model/Costume/Ninja/01_00_H.cat", 0, 2},
		{"Ui/common.cat", 1, 0},
		{"Model/Playable/pl01_01/pl01_01_H.cat", 16, 0},
		{"Motion/Player/pl01_act.cat", 0, 3},
	};
	uint8_t fn[2048] = {0}; const int nn = (int)(sizeof names / sizeof names[0]);
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16 | (uint32_t)names[i].chunk << 8);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("chunkfs/app0/Fnames/filename.bin", fn, at);
	static const struct { uint64_t size, off; } bin0[] = {{16, 0}, {16, 16}, {8, 32}, {8, 40}};
	uint8_t bin[16 + 4 * 16] = {0}; wr64(bin + 8, 4);
	for (int i = 0; i < 4; i++) { wr64(bin + 16 + (size_t)i * 16, bin0[i].size); wr64(bin + 24 + (size_t)i * 16, bin0[i].off); }
	putn("chunkfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	uint8_t bin1[32] = {0}; wr64(bin1 + 8, 1); wr64(bin1 + 16, 8); wr64(bin1 + 24, 0);
	putn("chunkfs/app0/tpk/Chunk01.bin", bin1, sizeof bin1);
	char tpk[48]; memset(tpk, 'A', 16); memset(tpk + 16, 'B', 16); memset(tpk + 32, 'C', 8); memset(tpk + 40, 'D', 8);
	putn("chunkfs/app0/tpk/Chunk00.tpk", tpk, sizeof tpk);
	putrep("chunkfs/app0/tpk/Chunk01.tpk", 'E', 8);
	/* 010-alpha wins H + Ui; its Ninja is smaller (anti-truncate slot = original 8, in place) */
	putrep("chunkfs/repatch/010-alpha/Model/Playable/pl01_00/pl01_00_H.cat", 'a', 16);
	putrep("chunkfs/repatch/010-alpha/Model/Costume/Ninja/01_00_H.cat", 'x', 7);
	putrep("chunkfs/repatch/010-alpha/Ui/common.cat", 'u', 8);
	put("chunkfs/repatch/010-alpha/mod.json", "{\"name\":\"alpha\"}");
	put("chunkfs/repatch/010-alpha/unrelated.txt", "ignored");
	/* 020-beta: H at a lowercase path (case-insensitive match, loses to alpha), Ninja fallback,
	 * L smaller (anti-truncate slot = original 16, in place), Motion larger (v119 virtual) */
	putrep("chunkfs/repatch/020-beta/model/playable/pl01_00/pl01_00_h.cat", 'b', 16);
	putrep("chunkfs/repatch/020-beta/Model/Costume/Ninja/01_00_H.cat", 'n', 8);
	putrep("chunkfs/repatch/020-beta/Model/Playable/pl01_00/pl01_00_L.cat", 'y', 15);
	putrep("chunkfs/repatch/020-beta/Motion/Player/pl01_act.cat", 'y', 20);   /* larger than its 8-byte entry */
	/* 030-off is switched off: its Ui/Motion never apply */
	putrep("chunkfs/repatch/030-off/Ui/common.cat", 'o', 8);
	putrep("chunkfs/repatch/030-off/Motion/Player/pl01_act.cat", 'm', 8);
	put("chunkfs/repatch/030-off.off", "");
	/* 00-update last: H/Ui lose to user mods, L wins after beta's refusal, Chunk16 has no bin */
	putrep("chunkfs/repatch/00-update/Model/Playable/pl01_00/pl01_00_H.cat", 'U', 16);
	putrep("chunkfs/repatch/00-update/Model/Playable/pl01_00/pl01_00_L.cat", 'l', 16);
	putrep("chunkfs/repatch/00-update/Ui/common.cat", 'U', 8);
	putrep("chunkfs/repatch/00-update/Model/Playable/pl01_01/pl01_01_H.cat", 'z', 16);
}
/* what the game reads from <chunkfs>/<rel> (a Chunk .tpk) at off: pread + overlay + v119 fill, as io.c */
static int chunk_read(const char *rel, uint64_t off, size_t len, char *out) {
	char hp[1024]; snprintf(hp, sizeof hp, "%s/%s", chunk_fs, rel);
	int src = -9; const int chunk = repatch_chunk_of_path(chunk_fs, hp, 0, &src);
	const int fd = open(hp, O_RDONLY); if (fd < 0) return -1;
	ssize_t n = pread(fd, out, len, (off_t)off); close(fd);
	if (n < 0) n = 0;
	if (chunk >= 0) {
		if (n > 0) repatch_chunk_overlay(chunk_fs, 0, chunk, src, off, out, (size_t)n);
		if ((size_t)n < len) n = (ssize_t)repatch_chunk_fill(chunk_fs, 0, chunk, src, off, out, (size_t)n, len);
	}
	out[n > 0 ? n : 0] = 0;
	return (int)n;
}
static void check_chunk(const char *what, const char *rel, uint64_t off, size_t len, const char *want) {
	char out[256]; const int n = chunk_read(rel, off, len, out);
	const int ok = n == (int)strlen(want) && !strcmp(out, want);
	printf("%s %-46s %s+%llu -> %s\n", ok ? "ok  " : "FAIL", what, rel, (unsigned long long)off, out);
	if (!ok) { printf("      want %s\n", want); fails++; }
}
static void chunk_test(void) {
	chunk_fixture();
	repatch_reload();
	/* Anti-truncate (log 2026-12-20 08:20 wpn12): slot = max(original, top candidate), so a
	 * smaller mod serves IN PLACE zero-padded to the original size and the bin table keeps the
	 * original size/offset; only a larger mod is v119 virtual-append. Chunk00.tpk is 48 bytes:
	 * H alpha 16 in place, L beta 15 of 16 in place +1 zero, Ninja alpha 7 of 8 in place +1 zero,
	 * Motion beta 20 of 8 virtual at +64. */
	check_chunk("in-place: alpha H", "app0/tpk/Chunk00.tpk", 0, 16, "aaaaaaaaaaaaaaaa");
	check_chunk("anti-truncate: smaller L in place", "app0/tpk/Chunk00.tpk", 16, 15, "yyyyyyyyyyyyyyy");
	check_chunk("anti-truncate: smaller Ninja in place", "app0/tpk/Chunk00.tpk", 32, 7, "xxxxxxx");
	check_chunk("in-place: original Motion range", "app0/tpk/Chunk00.tpk", 40, 8, "DDDDDDDD");
	{ char out[16]; const int n1 = chunk_read("app0/tpk/Chunk00.tpk", 31, 1, out);
	  const int n2 = chunk_read("app0/tpk/Chunk00.tpk", 39, 1, out + 1);
	  const int ok = n1 == 1 && n2 == 1 && out[0] == 0 && out[1] == 0;
	  printf("%s %-46s n %d/%d\n", ok ? "ok  " : "FAIL", "anti-truncate: smaller mods zero-padded to orig", n1, n2); fails += !ok; }
	check_chunk("Chunk01: alpha Ui wins over update, off mod is fallback only", "app0/tpk/Chunk01.tpk", 0, 8, "uuuuuuuu");
	{ const int ok = repatch_chunk_n == 11;   /* v169 candidates: Hx3 Lx2 Ninjax2 Motionx2 Uix2 (00-update Ui excluded); only Chunk16 refused */
	  printf("%s %-46s entries %d\n", ok ? "ok  " : "FAIL", "v119: diff-size accepted, missing bin refused", repatch_chunk_n);
	  fails += !ok; }
	check_chunk("v119 fill: larger Motion at virtual +64", "app0/tpk/Chunk00.tpk", 64, 20, "yyyyyyyyyyyyyyyyyyyy");
	{ char out[16]; const int n = chunk_read("app0/tpk/Chunk00.tpk", 60, 8, out);
	  const int ok = n == 8 && !memcmp(out, "\0\0\0\0yyyy", 8);
	  printf("%s %-46s n %d\n", ok ? "ok  " : "FAIL", "v119 fill: alignment gap reads as zeros", n); fails += !ok; }
	{ char hp[1024]; snprintf(hp, sizeof hp, "%s/app0/tpk/Chunk00.tpk", chunk_fs);
	  int src = -9; const int chunk = repatch_chunk_of_path(chunk_fs, hp, 0, &src);
	  const uint64_t vs = repatch_chunk_virtual_size(chunk_fs, 0, chunk, src, 48);
	  const int ok = chunk == 0 && vs == 84;
	  printf("%s %-46s virtual size %llu\n", ok ? "ok  " : "FAIL", "v119: virtual .tpk size", (unsigned long long)vs);
	  fails += !ok; }
	{ /* the Chunk00.bin table the game reads: H/L/Ninja unchanged (anti-truncate), Motion virtual */
	  char hp[1024]; snprintf(hp, sizeof hp, "%s/app0/tpk/Chunk00.bin", chunk_fs);
	  int src = -9; const int chunk = repatch_chunk_bin_of_path(chunk_fs, hp, 0, &src);
	  uint8_t bin[80]; const int fd = open(hp, O_RDONLY);
	  const ssize_t n = fd >= 0 ? pread(fd, bin, sizeof bin, 0) : -1; if (fd >= 0) close(fd);
	  if (n > 0 && chunk >= 0) repatch_chunk_bin_overlay(chunk_fs, 0, chunk, src, 0, bin, (size_t)n);
	  const int ok = chunk == 0 && n == 80
	      && repatch_rd64(bin + 16) == 16 && repatch_rd64(bin + 24) == 0
	      && repatch_rd64(bin + 32) == 16 && repatch_rd64(bin + 40) == 16
	      && repatch_rd64(bin + 48) == 8 && repatch_rd64(bin + 56) == 32
	      && repatch_rd64(bin + 64) == 20 && repatch_rd64(bin + 72) == 64;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "v119: Chunk00.bin size/offset fields patched"); fails += !ok; }
	check_chunk("partial: slice crossing H/L boundary", "app0/tpk/Chunk00.tpk", 8, 16, "aaaaaaaa" "yyyyyyyy");
	check_chunk("partial: short read at EOF, no virtual cover", "app0/tpk/Chunk00.tpk", 44, 16, "DDDD");
	check_chunk("partial: read at EOF stays empty", "app0/tpk/Chunk00.tpk", 48, 8, "");
	{ char hp[1024]; snprintf(hp, sizeof hp, "%s/app0/data/x.cpk", chunk_fs);
	  const int ok = repatch_chunk_of_path(chunk_fs, hp, 0, 0) == -1;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "non-Chunk path: no overlay"); fails += !ok; }
	/* v122 live toggle, NO reload: alpha .off written mid-run -> beta's lowercase H wins the
	 * same slot, Ui falls to 00-update; Ninja slot is the anti-truncate original-size 8, so
	 * beta's 8-byte fallback fits whole (before: 7-byte slot, original truncated to 7) */
	put("chunkfs/repatch/010-alpha.off", "");
	check_chunk("v122 live alpha off: beta H (case-insensitive)", "app0/tpk/Chunk00.tpk", 0, 16, "bbbbbbbbbbbbbbbb");
	check_chunk("anti-truncate live alpha off: beta Ninja whole", "app0/tpk/Chunk00.tpk", 32, 8, "nnnnnnnn");
	check_chunk("v169 live alpha off: Ui base ID, update excluded", "app0/tpk/Chunk01.tpk", 0, 8, "EEEEEEEE");
	{ char p[1024]; snprintf(p, sizeof p, "%s/chunkfs/repatch/010-alpha.off", T); unlink(p); }
	check_chunk("v122 live alpha back on: Ninja alpha again", "app0/tpk/Chunk00.tpk", 32, 7, "xxxxxxx");
	/* Anti-truncate, the wpn12 case: every candidate OFF (smaller top mod included) serves
	 * the ORIGINAL entry whole, never cut to the smaller mod's size; a larger mod's slot
	 * serves original + zero pad. No reload: live .off only. */
	put("chunkfs/repatch/010-alpha.off", ""); put("chunkfs/repatch/020-beta.off", "");
	put("chunkfs/repatch/00-update.off", "");
	check_chunk("anti-truncate all off: original H whole", "app0/tpk/Chunk00.tpk", 0, 16, "AAAAAAAAAAAAAAAA");
	check_chunk("anti-truncate all off: original L whole 16", "app0/tpk/Chunk00.tpk", 16, 16, "BBBBBBBBBBBBBBBB");
	check_chunk("anti-truncate all off: original Ninja whole 8", "app0/tpk/Chunk00.tpk", 32, 8, "CCCCCCCC");
	{ char out[32]; const int n = chunk_read("app0/tpk/Chunk00.tpk", 64, 20, out);
	  const int ok = n == 20 && !memcmp(out, "DDDDDDDD", 8) && !memcmp(out + 8, "\0\0\0\0\0\0\0\0\0\0\0\0", 12);
	  printf("%s %-46s n %d\n", ok ? "ok  " : "FAIL", "anti-truncate all off: Motion original+pad", n); fails += !ok; }
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/chunkfs/repatch/010-alpha.off", T); unlink(p);
	  snprintf(p, sizeof p, "%s/chunkfs/repatch/020-beta.off", T); unlink(p);
	  snprintf(p, sizeof p, "%s/chunkfs/repatch/00-update.off", T); unlink(p); }
	check_chunk("anti-truncate mods back on: smaller L again", "app0/tpk/Chunk00.tpk", 16, 15, "yyyyyyyyyyyyyyy");
	repatch_reload();
	check_chunk("alpha back on: H is alpha's again", "app0/tpk/Chunk00.tpk", 0, 16, "aaaaaaaaaaaaaaaa");
	check_chunk("alpha back on: virtual offsets restart at EOF", "app0/tpk/Chunk00.tpk", 64, 20, "yyyyyyyyyyyyyyyyyyyy");
	/* whole-file .tpk from 020-beta: whole-file overlay still resolves to it, and per-entry
	 * overlays apply only from alpha (higher) + beta itself, never from 00-update (lower) */
	putrep("chunkfs/repatch/020-beta/tpk/Chunk00.tpk", 'W', 48); repatch_reload();
	{ char buf[1024]; snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk00.tpk", chunk_fs);
	  const int rc = repatch_apply(buf, sizeof buf, chunk_fs, 0);
	  const int ok = rc == 1 && strstr(buf, "020-beta/tpk/Chunk00.tpk");
	  printf("%s %-46s -> %s\n", ok ? "ok  " : "FAIL", "whole-file Chunk00.tpk overlay unchanged", buf); fails += !ok; }
	check_chunk("whole-file beta .tpk: alpha H in place", "repatch/020-beta/tpk/Chunk00.tpk", 0, 16,
	            "aaaaaaaaaaaaaaaa");
	check_chunk("whole-file beta .tpk: beta L in place", "repatch/020-beta/tpk/Chunk00.tpk", 16, 15,
	            "yyyyyyyyyyyyyyy");
	check_chunk("whole-file beta .tpk: alpha Ninja in place", "repatch/020-beta/tpk/Chunk00.tpk", 32, 7,
	            "xxxxxxx");
	check_chunk("whole-file beta .tpk: Motion range stays W", "repatch/020-beta/tpk/Chunk00.tpk", 40, 8,
	            "WWWWWWWW");
	/* RECOMP_REPATCH=0 disables per-entry overlay too */
	setenv("RECOMP_REPATCH", "0", 1); repatch_reload();
	check_chunk("RECOMP_REPATCH=0: original Chunk bytes", "app0/tpk/Chunk00.tpk", 0, 48,
	            "AAAAAAAAAAAAAAAA" "BBBBBBBBBBBBBBBB" "CCCCCCCC" "DDDDDDDD");
	unsetenv("RECOMP_REPATCH"); repatch_reload();
	check_chunk("re-enabled: overlay back", "app0/tpk/Chunk00.tpk", 0, 16, "aaaaaaaaaaaaaaaa");
}

/* ---- v120/v121 context overlay: dressing_room serves original Uniform/FreeCos and (v121 auto)
 * Ninja+weapon of a ruled mod; face/hair stay mod.
 * Chunk00: Uniform_L[0,16)='I' Ninja_L[16,24)='C' dress_room[24,32)='R' beach[32,40)='E'
 * dress_bg000[40,48)='G' Field/bg00[48,56)='F' FreeCos_L[56,64)='J'. Mod 010-miyabi:
 * Uniform 24 'M' (virtual +64, rule original), Ninja 12 'N' (virtual +128, no rule),
 * FreeCos 8 'K' same-size (rule original). */
static void ctx_fixture(const char *root, int with_rule, int loser_rule) {
	char rel[512];
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/01_00_L.cat", 0}, {"Model/Costume/Ninja/01_00_L.cat", 1},
		{"Ui/dress_room.cat", 2}, {"Ui/beach_menu.cat", 3},
		{"Placement/bg/dress_bg000.cat", 4}, {"Model/Field/bg00.cat", 5},
		{"Model/Costume/FreeCos/01_00_L.cat", 6},
		{"Model/Playable/wpn01/wpn01_L.cat", 7},
		{"Model/Playable/pl01_00/pl01_00_L.cat", 8},
	};
	uint8_t fn[2048] = {0}; const int nn = 9;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	snprintf(rel, sizeof rel, "%s/app0/Fnames/filename.bin", root); putn(rel, fn, at);
	static const struct { uint64_t size, off; } bin0[] = {{16,0},{8,16},{8,24},{8,32},{8,40},{8,48},{8,56},{8,64},{8,72}};
	uint8_t bin[16 + 9 * 16] = {0}; wr64(bin + 8, 9);
	for (int i = 0; i < 9; i++) { wr64(bin + 16 + (size_t)i * 16, bin0[i].size); wr64(bin + 24 + (size_t)i * 16, bin0[i].off); }
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.bin", root); putn(rel, bin, sizeof bin);
	char tpk[80]; memset(tpk,'I',16); memset(tpk+16,'C',8); memset(tpk+24,'R',8); memset(tpk+32,'E',8);
	memset(tpk+40,'G',8); memset(tpk+48,'F',8); memset(tpk+56,'J',8); memset(tpk+64,'W',8); memset(tpk+72,'H',8);
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.tpk", root); putn(rel, tpk, sizeof tpk);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Uniform/01_00_L.cat", root); putrep(rel, 'M', 24);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Ninja/01_00_L.cat", root); putrep(rel, 'N', 12);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/FreeCos/01_00_L.cat", root); putrep(rel, 'K', 8);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Playable/wpn01/wpn01_L.cat", root); putrep(rel, 'V', 12);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Playable/pl01_00/pl01_00_L.cat", root); putrep(rel, 'Y', 12);
	if (with_rule) {
		snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/mod.json", root);
		put(rel, "{\"name\":\"Miyabi\",\"version\":\"0.9.7\",\"context_overlay\":{\"dressing_room\":{"
		         "\"Model/Costume/Uniform/01_00_L.cat\":\"original\","
		         "\"Model/Costume/FreeCos/01_00_L.cat\":\"original\"}}}");
	}
	if (loser_rule) {
		snprintf(rel, sizeof rel, "%s/repatch/020-loser/Model/Costume/Uniform/01_00_L.cat", root); putrep(rel, 'L', 24);
		snprintf(rel, sizeof rel, "%s/repatch/020-loser/mod.json", root);
		put(rel, "{\"name\":\"loser\",\"context_overlay\":{\"dressing_room\":{"
		         "\"Model/Costume/Uniform/01_00_L.cat\":\"original\"}}}");
	}
}
static void check_ctx_mem(const char *what, uint64_t off, size_t len, const char *want, size_t want_len) {
	char out[256]; memset(out, 0x5a, sizeof out);
	const int n = chunk_read("app0/tpk/Chunk00.tpk", off, len, out);
	const int ok = n == (int)want_len && !memcmp(out, want, want_len);
	printf("%s %-46s +%llu n %d\n", ok ? "ok  " : "FAIL", what, (unsigned long long)off, n);
	if (!ok) fails++;
}
static void context_test(void) {
	test_body_normal = 1; test_body_transform = 1; test_settings_gen++;   /* full Miyabi: v120/v121 gameplay */
	ctx_fixture("ctxfs", 1, 0);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/ctxfs", T);
	repatch_reload();
	check_chunk("v120 gameplay Uniform = mod (virtual +128)", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
	{ const int ok = repatch_ctx_watch_n == 4;   /* dress_room, beach, dress_bg, Field */
	  printf("%s %-46s watch %d\n", ok ? "ok  " : "FAIL", "v120: watchlist enter+exit ranges", repatch_ctx_watch_n);
	  fails += !ok; }
	check_chunk("v121 gameplay weapon = mod (virtual +256)", "app0/tpk/Chunk00.tpk", 256, 12, "VVVVVVVVVVVV");
	check_chunk("v121 gameplay face = mod (virtual +320)", "app0/tpk/Chunk00.tpk", 320, 12, "YYYYYYYYYYYY");
	check_chunk("v120 enter signal dress_room.cat", "app0/tpk/Chunk00.tpk", 24, 8, "RRRRRRRR");
	{ char want[24]; memset(want, 'I', 16); memset(want + 16, 0, 8);
	  check_ctx_mem("v120 dressing Uniform = original + zero pad", 128, 24, want, 24); }
	{ char want[12]; memset(want, 'I', 4); memset(want + 4, 0, 8);
	  check_ctx_mem("v120 dressing partial across orig/pad", 128 + 12, 12, want, 12); }
	check_chunk("v120 dressing FreeCos same-size = original", "app0/tpk/Chunk00.tpk", 56, 8, "JJJJJJJJ");
	{ char want[12]; memset(want, 'C', 8); memset(want + 8, 0, 4);
	  check_ctx_mem("v121 dressing Ninja (auto) = original + pad", 192, 12, want, 12); }
	{ char want[12]; memset(want, 'W', 8); memset(want + 8, 0, 4);
	  check_ctx_mem("v121 dressing weapon (auto) = original + pad", 256, 12, want, 12); }
	check_chunk("v121 dressing face (head) stays mod", "app0/tpk/Chunk00.tpk", 320, 12, "YYYYYYYYYYYY");
	check_chunk("v120 exit signal beach_menu.cat", "app0/tpk/Chunk00.tpk", 32, 8, "EEEEEEEE");
	check_chunk("v120 after exit Uniform = mod again", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
	check_chunk("v120 re-enter via dress_bg prefix", "app0/tpk/Chunk00.tpk", 40, 8, "GGGGGGGG");
	{ char want[16]; memset(want, 'I', 16);
	  check_ctx_mem("v120 re-entered Uniform = original", 128, 16, want, 16); }
	check_chunk("v120 exit via Model/Field prefix", "app0/tpk/Chunk00.tpk", 48, 8, "FFFFFFFF");
	check_chunk("v120 after Field exit Uniform = mod", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
	{ const int ok = repatch_ctx_enter_n == 2 && repatch_ctx_exit_n == 2
	      && repatch_ctx_orig_served == 6 && repatch_ctx_mod_served >= 4;
	  printf("%s %-46s enter %d exit %d orig %d mod %d seq %d\n", ok ? "ok  " : "FAIL",
	         "v121: counters exact", repatch_ctx_enter_n, repatch_ctx_exit_n,
	         repatch_ctx_orig_served, repatch_ctx_mod_served, repatch_ctx_seq);
	  fails += !ok; }
	/* kill switch = v119 behaviour */
	setenv("RECOMP_CONTEXT_OVERLAY", "0", 1); repatch_reload();
	check_chunk("v120 RECOMP_CONTEXT_OVERLAY=0 dress read", "app0/tpk/Chunk00.tpk", 24, 8, "RRRRRRRR");
	check_chunk("v120 RECOMP_CONTEXT_OVERLAY=0 Uniform = mod", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
	{ const int ok = repatch_ctx_watch_n == 0;
	  printf("%s %-46s watch %d\n", ok ? "ok  " : "FAIL", "v120: kill switch, no watchlist", repatch_ctx_watch_n);
	  fails += !ok; }
	unsetenv("RECOMP_CONTEXT_OVERLAY");
	/* no rules at all: no watchlist, zero-cost path */
	ctx_fixture("ctxfs2", 0, 0);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/ctxfs2", T);
	repatch_reload();
	check_chunk("v120 no-rule dress read", "app0/tpk/Chunk00.tpk", 24, 8, "RRRRRRRR");
	check_chunk("v120 no-rule Uniform stays mod", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
	{ const int ok = repatch_ctx_watch_n == 0;
	  printf("%s %-46s watch %d\n", ok ? "ok  " : "FAIL", "v120: no rules, no watchlist", repatch_ctx_watch_n);
	  fails += !ok; }
	/* rule only in the losing mod: winner unmarked, inactive */
	ctx_fixture("ctxfs3", 0, 1);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/ctxfs3", T);
	repatch_reload();
	check_chunk("v120 loser-rule dress read", "app0/tpk/Chunk00.tpk", 24, 8, "RRRRRRRR");
	check_chunk("v120 loser-rule Uniform stays winner mod", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
	{ const int ok = repatch_ctx_watch_n == 4;   /* v122: ruled fallback candidate needs the watchlist if winner toggles off */
	  printf("%s %-46s watch %d\n", ok ? "ok  " : "FAIL", "v122: loser rule watchlist, winner unmarked", repatch_ctx_watch_n);
	  fails += !ok; }
	/* malformed context_overlay: rules ignored, overlay itself still works */
	ctx_fixture("ctxfs4", 0, 0);
	put("ctxfs4/repatch/010-miyabi/mod.json",
	    "{\"name\":\"bad\",\"context_overlay\":{\"dressing_room\":{\"Model/Costume/Uniform/01_00_L.cat\":\"mod\"}}}");
	snprintf(chunk_fs, sizeof chunk_fs, "%s/ctxfs4", T);
	repatch_reload();
	check_chunk("v120 malformed-rule dress read", "app0/tpk/Chunk00.tpk", 24, 8, "RRRRRRRR");
	check_chunk("v120 malformed-rule Uniform stays mod", "app0/tpk/Chunk00.tpk", 128, 24,
	            "MMMMMMMMMMMMMMMMMMMMMMMM");
}

/* v122: body defaults + all four combinations + live mod off/on, same ctx fixture.
 * Slots: Uniform virtual +128 (24), Ninja +192 (12), FreeCos in place 56 (8),
 * weapon +256 (12), face +320 (12). Originals: Uniform 'I'x16, Ninja 'C'x8, FreeCos 'J'x8. */
static void body_test(void) {
	ctx_fixture("bodyfs", 1, 0);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/bodyfs", T);
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;   /* defaults */
	repatch_reload();
	{ char want[24]; memset(want, 'I', 16); memset(want + 16, 0, 8);
	  check_ctx_mem("v122 default Normal=Ikaruga original+pad", 128, 24, want, 24); }
	check_chunk("v122 default FreeCos=Ikaruga original", "app0/tpk/Chunk00.tpk", 56, 8, "JJJJJJJJ");
	check_chunk("v122 default Transform=Miyabi mod", "app0/tpk/Chunk00.tpk", 192, 12, "NNNNNNNNNNNN");
	check_chunk("v122 default weapon=Miyabi always", "app0/tpk/Chunk00.tpk", 256, 12, "VVVVVVVVVVVV");
	check_chunk("v122 default face=Miyabi always", "app0/tpk/Chunk00.tpk", 320, 12, "YYYYYYYYYYYY");
	test_body_normal = 1; test_body_transform = 0; test_settings_gen++;   /* normal-only Miyabi, live */
	check_chunk("v122 live Normal=Miyabi", "app0/tpk/Chunk00.tpk", 128, 24, "MMMMMMMMMMMMMMMMMMMMMMMM");
	{ char want[12]; memset(want, 'C', 8); memset(want + 8, 0, 4);
	  check_ctx_mem("v122 live Transform=Ikaruga original+pad", 192, 12, want, 12); }
	test_body_normal = 0; test_body_transform = 0; test_settings_gen++;   /* full Ikaruga */
	check_chunk("v122 full Ikaruga FreeCos original", "app0/tpk/Chunk00.tpk", 56, 8, "JJJJJJJJ");
	check_chunk("v122 full Ikaruga weapon still Miyabi", "app0/tpk/Chunk00.tpk", 256, 12, "VVVVVVVVVVVV");
	test_body_normal = 1; test_body_transform = 1; test_settings_gen++;   /* full Miyabi */
	check_chunk("v122 full Miyabi Uniform mod", "app0/tpk/Chunk00.tpk", 128, 24, "MMMMMMMMMMMMMMMMMMMMMMMM");
	check_chunk("v122 full Miyabi Ninja mod", "app0/tpk/Chunk00.tpk", 192, 12, "NNNNNNNNNNNN");
	/* dressing overrides body choice (v121 crash fix) even at full Miyabi */
	check_chunk("v122 enter dressing", "app0/tpk/Chunk00.tpk", 24, 8, "RRRRRRRR");
	{ char want[24]; memset(want, 'I', 16); memset(want + 16, 0, 8);
	  check_ctx_mem("v122 dressing Uniform original at full Miyabi", 128, 24, want, 24); }
	{ char want[12]; memset(want, 'C', 8); memset(want + 8, 0, 4);
	  check_ctx_mem("v122 dressing Ninja original at full Miyabi", 192, 12, want, 12); }
	check_chunk("v122 dressing face stays Miyabi", "app0/tpk/Chunk00.tpk", 320, 12, "YYYYYYYYYYYY");
	check_chunk("v122 exit dressing", "app0/tpk/Chunk00.tpk", 32, 8, "EEEEEEEE");
	/* live mod off: everything original incl. face/weapon; live on: mod again, same slots */
	put("bodyfs/repatch/010-miyabi.off", "");
	{ char want[12]; memset(want, 'H', 8); memset(want + 8, 0, 4);
	  check_ctx_mem("v122 live mod OFF face=original+pad", 320, 12, want, 12); }
	{ char want[12]; memset(want, 'W', 8); memset(want + 8, 0, 4);
	  check_ctx_mem("v122 live mod OFF weapon=original+pad", 256, 12, want, 12); }
	{ char p[1024]; snprintf(p, sizeof p, "%s/bodyfs/repatch/010-miyabi.off", T); unlink(p); }
	check_chunk("v122 live mod ON face=Miyabi again", "app0/tpk/Chunk00.tpk", 320, 12, "YYYYYYYYYYYY");
	/* mod OFF at start: slot still mapped, original served, toggle on mid-run works */
	put("bodyfs/repatch/010-miyabi.off", ""); repatch_reload();
	{ char want[24]; memset(want, 'I', 16); memset(want + 16, 0, 8);
	  check_ctx_mem("v122 off-at-start Uniform original in slot", 128, 24, want, 24); }
	{ char p[1024]; snprintf(p, sizeof p, "%s/bodyfs/repatch/010-miyabi.off", T); unlink(p); }
	check_chunk("v122 off-at-start toggled ON Uniform=Miyabi", "app0/tpk/Chunk00.tpk", 128, 24, "MMMMMMMMMMMMMMMMMMMMMMMM");
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;
}

/* v163 integration: the state_patch/Frantic runtime these tests exercise
 * (compose/brks/brk3/v132/v135/v136) was DELETED from repatch.h in v138;
 * this file was stale and no longer compiled against v162 either
 * (verified against the v163-src-backup-v162 copy).  Kept under #if 0 as
 * history, not revived: plain-overlay behaviour is covered by the chunk/
 * context/body/freebattle/marker tests below. */
#if 0
/* v125 state_patch composition: ruled Miyabi 010 vs clothes state_patch mod.
 * Chunk00: Uniform_L[0,16)='I' Ninja_L[16,24)='C' FreeCos_L[24,32)='J'
 * Swim_H[32,40)='W' dress_room[40,48)='R' beach[48,56)='E'.
 * Miyabi (ruled): Uniform 24'M' Ninja 12'N' FreeCos 8'K' Swim 8'Q'.
 * Clothes (state_patch): Uniform 28'S' (bigger than Miyabi slot: slot must
 * grow), Ninja 20'X', FreeCos 8'T', Swim 10'P'. */
static void compose_fixture(const char *root, const char *clothes, const char *state_json) {
	char rel[512];
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/01_00_L.cat", 0}, {"Model/Costume/Ninja/01_00_L.cat", 1},
		{"Model/Costume/FreeCos/01_00_L.cat", 2}, {"Model/Costume/Swim/01_00_H.cat", 3},
		{"Ui/dress_room.cat", 4}, {"Ui/beach_menu.cat", 5},
	};
	uint8_t fn[2048] = {0}; const int nn = 6;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	snprintf(rel, sizeof rel, "%s/app0/Fnames/filename.bin", root); putn(rel, fn, at);
	static const struct { uint64_t size, off; } bin0[] = {{16,0},{8,16},{8,24},{8,32},{8,40},{8,48}};
	uint8_t bin[16 + 6 * 16] = {0}; wr64(bin + 8, 6);
	for (int i = 0; i < 6; i++) { wr64(bin + 16 + (size_t)i * 16, bin0[i].size); wr64(bin + 24 + (size_t)i * 16, bin0[i].off); }
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.bin", root); putn(rel, bin, sizeof bin);
	char tpk[56]; memset(tpk,'I',16); memset(tpk+16,'C',8); memset(tpk+24,'J',8);
	memset(tpk+32,'W',8); memset(tpk+40,'R',8); memset(tpk+48,'E',8);
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.tpk", root); putn(rel, tpk, sizeof tpk);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Uniform/01_00_L.cat", root); putrep(rel, 'M', 24);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Ninja/01_00_L.cat", root); putrep(rel, 'N', 12);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/FreeCos/01_00_L.cat", root); putrep(rel, 'K', 8);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Swim/01_00_H.cat", root); putrep(rel, 'Q', 8);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/mod.json", root);
	put(rel, "{\"name\":\"Miyabi\",\"context_overlay\":{\"dressing_room\":{"
	         "\"Model/Costume/Uniform/01_00_L.cat\":\"original\","
	         "\"Model/Costume/FreeCos/01_00_L.cat\":\"original\"}}}");
	snprintf(rel, sizeof rel, "%s/repatch/%s/Model/Costume/Uniform/01_00_L.cat", root, clothes); putrep(rel, 'S', 28);
	snprintf(rel, sizeof rel, "%s/repatch/%s/Model/Costume/Ninja/01_00_L.cat", root, clothes); putrep(rel, 'X', 20);
	snprintf(rel, sizeof rel, "%s/repatch/%s/Model/Costume/FreeCos/01_00_L.cat", root, clothes); putrep(rel, 'T', 8);
	snprintf(rel, sizeof rel, "%s/repatch/%s/Model/Costume/Swim/01_00_H.cat", root, clothes); putrep(rel, 'P', 10);
	snprintf(rel, sizeof rel, "%s/repatch/%s/mod.json", root, clothes); put(rel, state_json);
}
static RepatchChunkEntry *slot_of(const char *internal) {
	RepatchChunkEntry *best = 0;
	for (int i = 0; i < repatch_chunk_n; i++)
		if (!strcasecmp(repatch_chunk_entries[i].internal, internal)
		    && (!best || repatch_chunk_entries[i].mod < best->mod)) best = &repatch_chunk_entries[i];
	return best;
}
static void check_slot(const char *what, const char *internal, char fill, size_t fill_len, uint64_t slot_size) {
	repatch_chunk_ensure(chunk_fs, 0);   /* entry map is lazy: build before looking the slot up */
	RepatchChunkEntry *e = slot_of(internal);
	char want[64]; memset(want, fill, fill_len); memset(want + fill_len, 0, sizeof want - fill_len);
	if (!e) { printf("FAIL %-46s no slot for %s\n", what, internal); fails++; return; }
	const int size_ok = e->size == slot_size;
	if (!size_ok) { printf("FAIL %-46s slot %llu want %llu\n", what,
	                        (unsigned long long)e->size, (unsigned long long)slot_size); fails++; }
	{ const size_t rd = slot_size < 64 ? (size_t)slot_size : 64;   /* v135 enlarged Ninja slot: head + size */
	  check_ctx_mem(what, e->off, rd, want, rd); }
}
static const char *STATE_JSON =
	"{\"name\":\"clothes\",\"state_patch\":{\"transform_brks_material\":\"plain\","
	"\"frantic_brk3_outfit\":\"same\",\"character\":\"pl01\",\"costume\":\"01_00\"}}";
static void compose_test(void) {
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;   /* defaults */
	/* clothes lower priority (025) than Miyabi (010): the t820-1501 layout */
	compose_fixture("compfs", "025-clothes", STATE_JSON);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/compfs", T);
	repatch_reload();
	/* v132: STATE_JSON is the "same" variant: no compose flip, the current
	 * normal outfit (body rule: original) is served and retagged at runtime */
	check_slot("v132 same held Uniform=original+pad (slot grew)", "Model/Costume/Uniform/01_00_L.cat", 'I', 16, 65564);
	check_slot("v132 same held FreeCos=original", "Model/Costume/FreeCos/01_00_L.cat", 'J', 8, 65544);
	check_slot("v132 same held Swim=ruled current+pad (slot grew)", "Model/Costume/Swim/01_00_H.cat", 'Q', 8, 65546);
	check_slot("v125 compose Ninja=ruled Miyabi+pad", "Model/Costume/Ninja/01_00_L.cat", 'N', 12, 2162696);
	/* dressing holds compose: original costume, as v121 */
	check_chunk("v125 enter dressing", "app0/tpk/Chunk00.tpk", 40, 8, "RRRRRRRR");
	check_slot("v125 dressing Uniform=original (held)", "Model/Costume/Uniform/01_00_L.cat", 'I', 16, 65564);
	check_slot("v125 dressing Ninja=original", "Model/Costume/Ninja/01_00_L.cat", 'C', 8, 2162696);
	check_chunk("v125 exit dressing", "app0/tpk/Chunk00.tpk", 48, 8, "EEEEEEEE");
	check_slot("v132 after exit Uniform=original again", "Model/Costume/Uniform/01_00_L.cat", 'I', 16, 65564);
	/* live clothes off: back to body rule (Normal=Ikaruga original, Ninja Miyabi) */
	put("compfs/repatch/025-clothes.off", "");
	check_slot("v125 clothes OFF Uniform=original body rule", "Model/Costume/Uniform/01_00_L.cat", 'I', 16, 65564);
	check_slot("v125 clothes OFF Ninja=Miyabi", "Model/Costume/Ninja/01_00_L.cat", 'N', 12, 2162696);
	{ char p[1024]; snprintf(p, sizeof p, "%s/compfs/repatch/025-clothes.off", T); unlink(p); }
	check_slot("v132 clothes ON Uniform=original held again", "Model/Costume/Uniform/01_00_L.cat", 'I', 16, 65564);
	/* live Miyabi off: state mod alone serves everything incl. Ninja */
	put("compfs/repatch/010-miyabi.off", "");
	check_slot("v125 Miyabi OFF Uniform=state", "Model/Costume/Uniform/01_00_L.cat", 'S', 28, 65564);
	check_slot("v125 Miyabi OFF Ninja=state clothes", "Model/Costume/Ninja/01_00_L.cat", 'X', 20, 2162696);
	{ char p[1024]; snprintf(p, sizeof p, "%s/compfs/repatch/010-miyabi.off", T); unlink(p); }
	check_slot("v125 Miyabi ON Ninja=ruled again", "Model/Costume/Ninja/01_00_L.cat", 'N', 12, 2162696);
	/* clothes higher priority (005) than Miyabi: Ninja ruled still wins */
	compose_fixture("compfs2", "005-clothes", STATE_JSON);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/compfs2", T);
	repatch_reload();
	check_slot("v132 clothes-first same held Uniform=original", "Model/Costume/Uniform/01_00_L.cat", 'I', 16, 65564);
	check_slot("v125 clothes-first Ninja=ruled Miyabi+pad", "Model/Costume/Ninja/01_00_L.cat", 'N', 12, 2162696);
	/* malformed state_patch (not an object): no compose, body rule as v122 */
	compose_fixture("compfs3", "025-clothes", "{\"name\":\"clothes\",\"state_patch\":\"plain\"}");
	snprintf(chunk_fs, sizeof chunk_fs, "%s/compfs3", T);
	test_body_normal = 1; test_settings_gen++;
	repatch_reload();
	check_slot("v125 malformed state_patch Uniform=Miyabi", "Model/Costume/Uniform/01_00_L.cat", 'M', 24, 24);
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;
	/* v132: a transplant variant (freecos) still compose-flips over ruled */
	compose_fixture("compfs4", "025-clothes",
	    "{\"name\":\"clothes\",\"state_patch\":{\"transform_brks_material\":\"plain\","
	    "\"frantic_brk3_outfit\":\"freecos\",\"character\":\"pl01\",\"costume\":\"01_00\"}}");
	snprintf(chunk_fs, sizeof chunk_fs, "%s/compfs4", T);
	repatch_reload();
	check_slot("v132 freecos compose Uniform=state 28", "Model/Costume/Uniform/01_00_L.cat", 'S', 28, 65564);
	check_slot("v132 freecos compose FreeCos=state", "Model/Costume/FreeCos/01_00_L.cat", 'T', 8, 65544);
	check_slot("v132 freecos compose Ninja=ruled Miyabi+pad", "Model/Costume/Ninja/01_00_L.cat", 'N', 12, 2162696);
}

/* v127 BRKS-plain any costume + compose generalize (Nelliel video 2026-12-18 16:11:
 * cream sweater, not 01_00, dissolved in the transform cutscene).
 * Chunk00: Uniform07[0,32) pattern FreeCos25[32,56)='J' Uniform08[56,72)='I'
 * Ninja01[72,80)='C' Swim03[80,96) pattern Ninja07[96,112) pattern
 * Uniform07_01[112,128) pattern dress[128,136)='R' beach[136,144)='E'.
 * 005-sweater plain wins FreeCos25 (CSBB/CSWB in its bytes), 010-miyabi ruled
 * Uniform08 16'M'/Ninja01 12'N', 025-clothes state Uniform08 20'S'/Ninja01 20'X'.
 * Uniform07/Swim03/Ninja07 have no candidate: synthetic slots. */
static void check_slot_bytes(const char *what, const char *internal, const char *want, size_t want_len) {
	repatch_chunk_ensure(chunk_fs, 0);
	RepatchChunkEntry *e = slot_of(internal);
	if (!e) { printf("FAIL %-46s no slot for %s\n", what, internal); fails++; return; }
	check_ctx_mem(what, e->off, want_len, want, want_len);
}
static void check_slot_slice(const char *what, const char *internal, uint64_t at,
                             const char *want, size_t want_len) {
	repatch_chunk_ensure(chunk_fs, 0);
	RepatchChunkEntry *e = slot_of(internal);
	if (!e) { printf("FAIL %-46s no slot for %s\n", what, internal); fails++; return; }
	check_ctx_mem(what, e->off + at, want_len, want, want_len);
}
static void brks_fixture(const char *root, int with_state) {
	char rel[512];
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/07_00_L.cat", 0}, {"Model/Costume/FreeCos/25_00_H.cat", 1},
		{"Model/Costume/Uniform/08_00_L.cat", 2}, {"Model/Costume/Ninja/01_00_L.cat", 3},
		{"Model/Costume/Swim/03_00_H.cat", 4}, {"Model/Costume/Ninja/07_00_L.cat", 5},
		{"Model/Costume/Uniform/07_01_L.cat", 6}, {"Ui/dress_room.cat", 7},
		{"Ui/beach_menu.cat", 8},
	};
	uint8_t fn[2048] = {0}; const int nn = 9;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	snprintf(rel, sizeof rel, "%s/app0/Fnames/filename.bin", root); putn(rel, fn, at);
	static const struct { uint64_t size, off; } bin0[] = {{32,0},{24,32},{16,56},{8,72},{16,80},{16,96},{16,112},{8,128},{8,136}};
	uint8_t bin[16 + 9 * 16] = {0}; wr64(bin + 8, 9);
	for (int i = 0; i < 9; i++) { wr64(bin + 16 + (size_t)i * 16, bin0[i].size); wr64(bin + 24 + (size_t)i * 16, bin0[i].off); }
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.bin", root); putn(rel, bin, sizeof bin);
	char tpk[144]; memset(tpk, '.', sizeof tpk);
	memcpy(tpk + 4, "CSBB", 4); memcpy(tpk + 16, "CSWB", 4); memcpy(tpk + 28, "CSBB", 4);
	memset(tpk + 32, 'J', 24); memset(tpk + 56, 'I', 16); memset(tpk + 72, 'C', 8);
	memcpy(tpk + 82, "CSBB", 4); memcpy(tpk + 90, "CSWB", 4);
	memcpy(tpk + 96, "CSBB", 4); memcpy(tpk + 104, "CSWB", 4);
	memcpy(tpk + 116, "CSBB", 4);
	memset(tpk + 128, 'R', 8); memset(tpk + 136, 'E', 8);
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.tpk", root); putn(rel, tpk, sizeof tpk);
	char sweater[24]; memset(sweater, 's', sizeof sweater);
	memcpy(sweater, "CSBB", 4); memcpy(sweater + 12, "CSWB", 4);
	snprintf(rel, sizeof rel, "%s/repatch/005-sweater/Model/Costume/FreeCos/25_00_H.cat", root);
	putn(rel, sweater, sizeof sweater);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Uniform/08_00_L.cat", root); putrep(rel, 'M', 16);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/Model/Costume/Ninja/01_00_L.cat", root); putrep(rel, 'N', 12);
	snprintf(rel, sizeof rel, "%s/repatch/010-miyabi/mod.json", root);
	put(rel, "{\"name\":\"Miyabi\",\"context_overlay\":{\"dressing_room\":{"
	         "\"Model/Costume/Uniform/08_00_L.cat\":\"original\"}}}");
	if (with_state) {   /* v130 ruled-only fixture omits the state_patch mod entirely */
		snprintf(rel, sizeof rel, "%s/repatch/025-clothes/Model/Costume/Uniform/08_00_L.cat", root); putrep(rel, 'S', 20);
		snprintf(rel, sizeof rel, "%s/repatch/025-clothes/Model/Costume/Ninja/01_00_L.cat", root); putrep(rel, 'X', 20);
		snprintf(rel, sizeof rel, "%s/repatch/025-clothes/mod.json", root); put(rel, STATE_JSON);
	}
}
static void brks_test(void) {
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;   /* defaults */
	{ const int ok = repatch_compose_class_of("Model/Costume/Uniform/07_00_H.cat") == 1
	      && repatch_compose_class_of("Model/Costume/FreeCos/25_00_L.cat") == 1
	      && repatch_compose_class_of("Model/Costume/Swim/03_00_H.cat") == 1
	      && repatch_compose_class_of("Model/Costume/Ninja/01_00_H.cat") == 2
	      && repatch_compose_class_of("Model/Costume/Ninja/07_00_H.cat") == 0
	      && repatch_compose_class_of("Model/Costume/Uniform/07_01_H.cat") == 0
	      && repatch_brks_of("Model/Costume/Ninja/07_00_L.cat") == 1
	      && repatch_brks_of("Model/Costume/Uniform/07_01_L.cat") == 0;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "v127 compose/brks classes NN_00"); fails += !ok; }
	brks_fixture("brksfs", 1);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/brksfs", T);
	repatch_reload();
	char uni07[32], uni07_orig[32], swim03[16], ninja07[16], freecos[24], freecos_orig[24];
	memset(uni07_orig, '.', 32); memcpy(uni07_orig + 4, "CSBB", 4);
	memcpy(uni07_orig + 16, "CSWB", 4); memcpy(uni07_orig + 28, "CSBB", 4);
	memcpy(uni07, uni07_orig, 32); uni07[7] = '0'; uni07[19] = '0'; uni07[31] = '0';
	memset(swim03, '.', 16); memcpy(swim03 + 2, "CSB0", 4); memcpy(swim03 + 10, "CSW0", 4);
	memset(ninja07, '.', 16); memcpy(ninja07, "CSB0", 4); memcpy(ninja07 + 8, "CSW0", 4);
	memset(freecos_orig, 's', 24); memcpy(freecos_orig, "CSBB", 4); memcpy(freecos_orig + 12, "CSWB", 4);
	memcpy(freecos, freecos_orig, 24); freecos[3] = '0'; freecos[15] = '0';
	check_slot_bytes("v127 synthetic Uniform07 original patched", "Model/Costume/Uniform/07_00_L.cat", uni07, 32);
	check_slot_slice("v127 partial slice inside CSBB patched", "Model/Costume/Uniform/07_00_L.cat", 7, "0", 1);
	check_slot_bytes("v127 synthetic Swim03 original patched", "Model/Costume/Swim/03_00_H.cat", swim03, 16);
	check_slot_bytes("v127 synthetic Ninja07 original patched", "Model/Costume/Ninja/07_00_L.cat", ninja07, 16);
	{ repatch_chunk_ensure(chunk_fs, 0);
	  const int ok = slot_of("Model/Costume/Uniform/07_01_L.cat") == 0;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "v127 NN_01 costume: no synthetic slot"); fails += !ok; }
	{ char want[16]; memset(want, '.', 16); memcpy(want + 4, "CSBB", 4);
	  check_ctx_mem("v127 NN_01 costume unpatched", 112, 16, want, 16); }
	check_slot_bytes("v127 plain sweater winner patched", "Model/Costume/FreeCos/25_00_H.cat", freecos, 24);
	check_slot("v132 same held Uniform08=original+pad", "Model/Costume/Uniform/08_00_L.cat", 'I', 16, 65556);
	check_slot("v127 compose Ninja01=ruled Miyabi+pad", "Model/Costume/Ninja/01_00_L.cat", 'N', 12, 2162696);
	/* dressing held: original/winner served unpatched while context known */
	check_chunk("v127 enter dressing", "app0/tpk/Chunk00.tpk", 128, 8, "RRRRRRRR");
	check_slot_bytes("v127 dressing synthetic Uniform07 unpatched", "Model/Costume/Uniform/07_00_L.cat", uni07_orig, 32);
	check_slot_bytes("v127 dressing sweater winner unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
	check_chunk("v127 exit dressing", "app0/tpk/Chunk00.tpk", 136, 8, "EEEEEEEE");
	check_slot_bytes("v127 after exit synthetic patched again", "Model/Costume/Uniform/07_00_L.cat", uni07, 32);
	/* v134 (Nelliel 19:10): Frantic OFF = exactly pre-mod, even with ruled
	 * Miyabi ON; no BRKS patch/transplant from ruled body alone */
	put("brksfs/repatch/025-clothes.off", "");
	check_slot_bytes("v134 Frantic OFF ruled ON synthetic unpatched", "Model/Costume/Uniform/07_00_L.cat", uni07_orig, 32);
	check_slot_slice("v134 Frantic OFF ruled ON slice unpatched", "Model/Costume/Uniform/07_00_L.cat", 7, "B", 1);
	check_slot_bytes("v134 Frantic OFF ruled ON sweater unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
	check_slot("v130 state OFF Uniform08=original body rule", "Model/Costume/Uniform/08_00_L.cat", 'I', 16, 65556);
	/* both gate kinds OFF: vanilla dissolve preserved, not always-on */
	put("brksfs/repatch/010-miyabi.off", "");
	check_slot_bytes("v130 both OFF synthetic unpatched", "Model/Costume/Uniform/07_00_L.cat", uni07_orig, 32);
	check_slot_slice("v130 both OFF partial slice unpatched", "Model/Costume/Uniform/07_00_L.cat", 7, "B", 1);
	check_slot_bytes("v130 both OFF sweater winner unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
	/* ruled back ON alone (Frantic still off): still pre-mod bytes */
	{ char p[1024]; snprintf(p, sizeof p, "%s/brksfs/repatch/010-miyabi.off", T); unlink(p); }
	check_slot_bytes("v134 ruled ON alone synthetic unpatched", "Model/Costume/Uniform/07_00_L.cat", uni07_orig, 32);
	check_slot_bytes("v134 ruled ON alone sweater unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
	{ char p[1024]; snprintf(p, sizeof p, "%s/brksfs/repatch/025-clothes.off", T); unlink(p); }
	check_slot_bytes("v127 state ON synthetic patched again", "Model/Costume/Uniform/07_00_L.cat", uni07, 32);
	check_slot_bytes("v127 state ON sweater winner patched again", "Model/Costume/FreeCos/25_00_H.cat", freecos, 24);
	/* v134 ruled-only install (no Frantic mod at all): no synthetic slots,
	 * sweater winner served exactly as its own mod bytes, unpatched */
	brks_fixture("brksfs2", 0);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/brksfs2", T);
	repatch_reload();
	{ repatch_chunk_ensure(chunk_fs, 0);
	  const int ok = slot_of("Model/Costume/Uniform/07_00_L.cat") == 0;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "v134 ruled-only: no synthetic slot"); fails += !ok; }
	check_slot_bytes("v134 ruled-only sweater unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
	put("brksfs2/repatch/010-miyabi.off", "");
	check_slot_bytes("v134 ruled-only ruled OFF sweater unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
	{ char p[1024]; snprintf(p, sizeof p, "%s/brksfs2/repatch/010-miyabi.off", T); unlink(p); }
	check_slot_bytes("v134 ruled-only ruled ON sweater unpatched", "Model/Costume/FreeCos/25_00_H.cat", freecos_orig, 24);
}

/* v131 BRK3-clothes: enemy/other-costume Frantic retag. Synthetic costume CAT:
 * root plain node -> tmd0 leaf; models 0 NTRL BAKU clothes(CSB0), 1 NTRL skin(SKC0),
 * 2 NTRL BAKU clothes, 3 BRK3 BAKU skin, 4 NTRL INF4 clothes. Swim: one pants model
 * "NTRL BRK0 BRK1 BRK2" (names 20, capacity 32: retag grows names_size into padding). */
static size_t make_costume_cat(uint8_t *out, int swim) {
	static const char *tags[] = {"NTRL BAKU", "NTRL", "NTRL BAKU", "BRK3 BAKU", "NTRL INF4"};
	static const int mats[] = {0, 1, 0, 1, 0};   /* 0 CSB0 clothes, 1 SKC0 skin */
	const int n_models = swim ? 1 : 5;
	const uint32_t models_off = 192, entries_off = models_off + 44 * (uint32_t)n_models;
	const uint32_t mats_off = entries_off + 2 * 3 * (uint32_t)n_models;
	const uint32_t names_off = mats_off + 20 * 2;
	uint32_t names_size = 0;
	if (swim) names_size = 20;
	else for (int i = 0; i < n_models; i++) names_size += (uint32_t)strlen(tags[i]) + 1;
	const uint32_t names_cap = swim ? 32 : (names_size + 128) & ~15u;   /* v135 all-states pool */
	const uint32_t tmd_size = names_off + names_cap + 16;
	memset(out, 0, 64 + tmd_size);
	wr32(out + 0, 0); wr32(out + 4, 1); wr32(out + 8, 0);       /* plain root, 1 child */
	wr32(out + 12, 64); wr32(out + 16, 0); wr32(out + 20, 64); wr32(out + 24, tmd_size);
	uint8_t *t = out + 64;
	memcpy(t, "tmd0", 4);
	wr32(t + 40, models_off); wr32(t + 52, entries_off); wr32(t + 56, mats_off);
	wr32(t + 64, names_off); wr32(t + 72, names_off + names_cap);   /* submeshes after names */
	wr32(t + 104, (uint32_t)n_models); wr32(t + 116, 3 * (uint32_t)n_models);
	wr32(t + 120, 2); wr32(t + 128, names_size);
	memcpy(t + mats_off + 4, swim ? "CSW0" : "CSB0", 4);
	memcpy(t + mats_off + 20 + 4, "SKC0", 4);
	uint32_t at = 0;
	for (int i = 0; i < n_models; i++) {
		uint8_t *m = t + models_off + 44 * i;
		const char *s = swim ? "NTRL BRK0 BRK1 BRK2" : tags[i];
		m[24] = 3; wr32(m + 28, 3 * (uint32_t)i); wr32(m + 32, at);
		memcpy(t + names_off + at, s, strlen(s) + 1);
		at += (uint32_t)strlen(s) + 1;
		uint8_t *e = t + entries_off + 2 * 3 * i;
		e[0] = (uint8_t)(swim ? 0 : mats[i]); e[1] = 96;   /* set material */
		e[2] = 0; e[3] = 64; e[4] = 0; e[5] = 48;         /* table, draw */
	}
	return 64 + tmd_size;
}
static int slot_model_is(const char *what, const char *internal, int model, const char *want) {
	repatch_chunk_ensure(chunk_fs, 0);
	RepatchChunkEntry *e = slot_of(internal);
	static uint8_t buf[2048];
	if (!e) { printf("FAIL %-46s no slot\n", what); fails++; return 0; }
	const size_t read_len = e->size < sizeof buf ? (size_t)e->size : sizeof buf;
	const int n = chunk_read("app0/tpk/Chunk00.tpk", e->off, read_len, (char *)buf);
	const uint8_t *t = buf + 64;
	const uint32_t models_off = repatch_rd32(t + 40), names_off = repatch_rd32(t + 64);
	const int32_t name_off = (int32_t)repatch_rd32(t + models_off + 44 * model + 32);
	const char *got = (n == (int)read_len && name_off >= 0) ? (const char *)(t + names_off + name_off) : "(bad)";
	const int ok = !strcmp(got, want);
	printf("%s %-46s model%d -> %s\n", ok ? "ok  " : "FAIL", what, model, got);
	if (!ok) { printf("      want %s\n", want); fails++; }
	return ok;
}
static void brk3_test(void) {
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;
	static uint8_t cat[2048], swim[2048];
	const size_t cat_len = make_costume_cat(cat, 0), swim_len = make_costume_cat(swim, 1);
	char rel[512];
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/07_00_H.cat", 0}, {"Model/Costume/Ninja/07_00_H.cat", 1},
		{"Model/Costume/Uniform/01_00_H.cat", 2}, {"Model/Costume/FreeCos/25_00_H.cat", 3},
		{"Model/Costume/Swim/03_00_H.cat", 4}, {"Model/Costume/Uniform/08_00_L.cat", 5},
		{"Ui/dress_room.cat", 6}, {"Ui/beach_menu.cat", 7},
	};
	uint8_t fn[2048] = {0}; const int nn = 8;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("brk3fs/app0/Fnames/filename.bin", fn, at);
	const uint64_t sizes[8] = {cat_len, cat_len, cat_len, cat_len, swim_len, 16, 8, 8};
	uint64_t offs[8]; uint64_t pos = 0;
	for (int i = 0; i < 8; i++) { offs[i] = pos; pos += sizes[i]; }
	uint8_t bin[16 + 8 * 16] = {0}; wr64(bin + 8, 8);
	for (int i = 0; i < 8; i++) { wr64(bin + 16 + (size_t)i * 16, sizes[i]); wr64(bin + 24 + (size_t)i * 16, offs[i]); }
	putn("brk3fs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	static uint8_t tpk[8192];
	for (int i = 0; i < 4; i++) memcpy(tpk + offs[i], cat, cat_len);
	memcpy(tpk + offs[4], swim, swim_len);
	memset(tpk + offs[5], 'I', 16); memset(tpk + offs[6], 'R', 8); memset(tpk + offs[7], 'E', 8);
	putn("brk3fs/app0/tpk/Chunk00.tpk", tpk, (size_t)pos);
	/* plain sweater winner, ruled Miyabi (dressing watchlist), clothes uniform variant */
	putn("brk3fs/repatch/005-sweater/Model/Costume/FreeCos/25_00_H.cat", cat, cat_len);
	putrep("brk3fs/repatch/010-miyabi/Model/Costume/Uniform/08_00_L.cat", 'M', 16);
	put("brk3fs/repatch/010-miyabi/mod.json",
	    "{\"name\":\"Miyabi\",\"context_overlay\":{\"dressing_room\":"
	    "{\"Model/Costume/Uniform/08_00_L.cat\":\"original\"}}}");
	putn("brk3fs/repatch/025-clothes/Model/Costume/Uniform/01_00_H.cat", cat, cat_len);
	put("brk3fs/repatch/025-clothes/mod.json",
	    "{\"name\":\"clothes\",\"state_patch\":{\"transform_brks_material\":\"plain\","
	    "\"frantic_brk3_outfit\":\"uniform\",\"character\":\"pl01\",\"costume\":\"01_00\"}}");
	snprintf(chunk_fs, sizeof chunk_fs, "%s/brk3fs", T);
	repatch_reload();
	/* enemy Uniform07/Ninja07: synthetic original retagged, skin untouched */
	slot_model_is("v131 enemy Uniform07 clothes +all-states", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	slot_model_is("v131 enemy Uniform07 skin untouched", "Model/Costume/Uniform/07_00_H.cat", 1, "NTRL");
	slot_model_is("v131 enemy Uniform07 skirt +all-states", "Model/Costume/Uniform/07_00_H.cat", 4, "NTRL BRK0 BRK1 BRK2 BRK3 INF4");
	slot_model_is("v131 enemy Ninja07 current-form +all-states", "Model/Costume/Ninja/07_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	slot_model_is("v131 Swim03 pants +BRK3 (padding)", "Model/Costume/Swim/03_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3");
	{ /* names_size grew 20 -> 25 into the zero padding */
		repatch_chunk_ensure(chunk_fs, 0);
		RepatchChunkEntry *e = slot_of("Model/Costume/Swim/03_00_H.cat");
		static uint8_t buf[2048];
		chunk_read("app0/tpk/Chunk00.tpk", e->off, (size_t)e->size, (char *)buf);
		const int ok = repatch_rd32(buf + 64 + 128) == 25;
		printf("%s %-46s names_size %u\n", ok ? "ok  " : "FAIL",
		       "v131 Swim03 names_size patched", repatch_rd32(buf + 64 + 128));
		fails += !ok;
	}
	/* v132 state_patch winner retagged too (idempotent; transplant variants
	 * shipped unretagged CATs, the v131 skip broke Frantic default outfit) */
	slot_model_is("v132 state winner Uniform01 retagged", "Model/Costume/Uniform/01_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	/* plain costume-mod winner retagged like the original */
	slot_model_is("v131 plain sweater winner +all-states", "Model/Costume/FreeCos/25_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	{ /* partial slice over the names region patches too */
		repatch_chunk_ensure(chunk_fs, 0);
		RepatchChunkEntry *e = slot_of("Model/Costume/Uniform/07_00_H.cat");
		char out[64];
		const int n = chunk_read("app0/tpk/Chunk00.tpk", e->off + 64 + 482, 35, out);
		const int ok = n == 35 && strstr(out, "BRK3") != 0;
		printf("%s %-46s slice %s\n", ok ? "ok  " : "FAIL", "v131 names slice patched", out);
		fails += !ok;
	}
	/* dressing held, exit restores */
	snprintf(rel, sizeof rel, "app0/tpk/Chunk00.tpk");
	check_ctx_mem("v131 enter dressing", offs[6], 8, "RRRRRRRR", 8);
	slot_model_is("v131 dressing Uniform07 unretagged", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BAKU");
	slot_model_is("v131 dressing sweater unretagged", "Model/Costume/FreeCos/25_00_H.cat", 0, "NTRL BAKU");
	check_ctx_mem("v131 exit dressing", offs[7], 8, "EEEEEEEE", 8);
	slot_model_is("v131 after exit retagged again", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	/* clothes OFF (ruled still ON): no retag -- state_patch gate only */
	put("brk3fs/repatch/025-clothes.off", "");
	slot_model_is("v131 clothes OFF enemy unretagged", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BAKU");
	slot_model_is("v131 clothes OFF sweater unretagged", "Model/Costume/FreeCos/25_00_H.cat", 0, "NTRL BAKU");
	{ char p[1024]; snprintf(p, sizeof p, "%s/brk3fs/repatch/025-clothes.off", T); unlink(p); }
	slot_model_is("v131 clothes ON enemy retagged again", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	/* unknown outfit value: state_patch still composes, brk3 gate stays off */
	put("brk3fs/repatch/025-clothes/mod.json",
	    "{\"name\":\"clothes\",\"state_patch\":{\"frantic_brk3_outfit\":\"bogus\"}}");
	repatch_reload();
	slot_model_is("v131 unknown outfit: no retag", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BAKU");
	(void)rel;
}

/* v132 direct plan counts + enlarged Ninja H slot fallback (synthetic CAT
 * has no GXT pairs, so transplant must fall back to original padded) */
static void v132_test(void) {
	test_body_normal = 0; test_body_transform = 1; test_settings_gen++;
	static uint8_t cat[2048];
	const size_t cat_len = make_costume_cat(cat, 0);
	RepatchPatchSpan *spans = 0; int n_spans = 0;
	uint8_t *blob = 0; size_t blob_len = 0;
	RepatchBrk3Counts counts;
	int changes = repatch_brk3_plan(cat, cat_len, &spans, &n_spans, &counts, &blob, &blob_len);
	{ const int ok = changes == 3 && counts.retagged == 3 && counts.already == 0
	      && counts.parse_ok == 1;
	  printf("%s %-46s retagged %d already %d\n", ok ? "ok  " : "FAIL",
	         "v132 plan retags NTRL clothes only", counts.retagged, counts.already);
	  fails += !ok; }
	for (int i = 0; i < n_spans; i++) {
		memcpy(cat + spans[i].off, spans[i].bytes, spans[i].len);
		free(spans[i].bytes);
	}
	free(spans); spans = 0; n_spans = 0;
	changes = repatch_brk3_plan(cat, cat_len, &spans, &n_spans, &counts, &blob, &blob_len);
	{ const int ok = changes == 0 && counts.retagged == 0 && counts.already == 3
	      && counts.parse_ok == 1;
	  printf("%s %-46s retagged %d already %d\n", ok ? "ok  " : "FAIL",
	         "v132 plan idempotent (already verified)", counts.retagged, counts.already);
	  fails += !ok; }
	for (int i = 0; i < n_spans; i++) free(spans[i].bytes);
	free(spans); spans = 0; n_spans = 0;
	changes = repatch_brk3_plan((const uint8_t *)"xxxx", 4, &spans, &n_spans, &counts, &blob, &blob_len);
	{ const int ok = changes == 0 && counts.parse_ok == 0;
	  printf("%s %-46s parse_ok %d\n", ok ? "ok  " : "FAIL",
	         "v132 plan unparseable CAT", counts.parse_ok);
	  fails += !ok; }
	/* enlarged Ninja H synthetic slot: donor captured, transplant falls
	 * back (no GXT), original served padded to orig+2MiB */
	static uint8_t orig_cat[2048];
	const size_t orig_len = make_costume_cat(orig_cat, 0);
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/07_00_H.cat", 0},
		{"Model/Costume/Ninja/07_00_H.cat", 1},
	};
	uint8_t fn[1024] = {0};
	wr32(fn + 4, 2);
	size_t at = 8 + 2 * 8;
	for (int i = 0; i < 2; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1;
		memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("v132fs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + 2 * 16] = {0}; wr64(bin + 8, 2);
	wr64(bin + 16, orig_len); wr64(bin + 24, 0);
	wr64(bin + 32, orig_len); wr64(bin + 40, orig_len);
	putn("v132fs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	static uint8_t tpk[4096];
	memcpy(tpk, orig_cat, orig_len);
	memcpy(tpk + orig_len, orig_cat, orig_len);
	putn("v132fs/app0/tpk/Chunk00.tpk", tpk, 2 * orig_len);
	put("v132fs/repatch/025-clothes/mod.json", STATE_JSON);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/v132fs", T);
	repatch_reload();
	slot_model_is("v132 donor Uniform07 retagged", "Model/Costume/Uniform/07_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	repatch_chunk_ensure(chunk_fs, 0);
	RepatchChunkEntry *e = slot_of("Model/Costume/Ninja/07_00_H.cat");
	{ const int ok = e && e->size == orig_len + (2u << 20) && e->orig_size == orig_len;
	  printf("%s %-46s slot %llu orig %llu\n", ok ? "ok  " : "FAIL",
	         "v132 Ninja H slot enlarged +2MiB",
	         e ? (unsigned long long)e->size : 0,
	         e ? (unsigned long long)e->orig_size : 0);
	  fails += !ok; }
	slot_model_is("v132 Ninja07 fallback original retagged", "Model/Costume/Ninja/07_00_H.cat", 0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU");
	{ /* tail of enlarged slot is zero padding */
		static char tail[64];
		const int n = chunk_read("app0/tpk/Chunk00.tpk",
		                         e->off + orig_len + 4096, sizeof tail, tail);
		int ok = n == (int)sizeof tail;
		for (size_t i = 0; i < sizeof tail; i++) if (tail[i]) ok = 0;
		printf("%s %-46s n %d\n", ok ? "ok  " : "FAIL",
		       "v132 Ninja H enlarged tail zero", n);
		fails += !ok;
	}
}

#endif /* deleted state_patch runtime tests (v138) */

/* ---- Free Battle in-game: dynamic 005-freebattle slots synthesized before the
 * overlay exists; panel writes mid-run apply at the next read (mission load),
 * character switch (placement path change) included; wireless lobby watch. */
static void freebattle_test(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/fbfs", T);
	static const struct { const char *name; int index; } names[] = {
		{"Binary/Mission/arcade.bin", 0},
		{"Placement/pl01/ac000.cat", 1},
		{"Placement/pl15/ac000.cat", 2},
		{"Ui/net_lobby.cat", 3},
	};
	uint8_t fn[1024] = {0}; const int nn = 4;
	wr32(fn + 4, nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("fbfs/app0/Fnames/filename.bin", fn, at);
	static const struct { uint64_t size, off; } bin0[] = {{16, 0}, {8, 16}, {8, 24}, {8, 32}};
	uint8_t bin[16 + 4 * 16] = {0}; wr64(bin + 8, 4);
	for (int i = 0; i < 4; i++) { wr64(bin + 16 + i * 16, bin0[i].size); wr64(bin + 24 + i * 16, bin0[i].off); }
	putn("fbfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	putrep("fbfs/app0/tpk/Chunk00.tpk", 'A', 16);
	{ char p[1024]; snprintf(p, sizeof p, "%s/fbfs/app0/tpk/Chunk00.tpk", T);
	  FILE *f = fopen(p, "ab"); assert(f); fputs("PPPPPPPPQQQQQQQQNNNNNNNN", f); fclose(f); }
	repatch_reload();   /* no repatch dir, no mods: 005 synthesized from filename.bin alone */
	check_chunk("fb absent: arcade original", "app0/tpk/Chunk00.tpk", 0, 16, "AAAAAAAAAAAAAAAA");
	check_chunk("fb absent: placement original", "app0/tpk/Chunk00.tpk", 16, 8, "PPPPPPPP");
	{ const int ok = repatch_chunk_n == 3 && repatch_net_lobby_chunk == 0;
	  printf("%s %-46s entries %d lobby_chunk %d\n", ok ? "ok  " : "FAIL",
	         "fb dynamic slots synthesized (arcade+pl01+pl15)", repatch_chunk_n, repatch_net_lobby_chunk);
	  fails += !ok; }
	/* panel Terapkan mid-run, NO reload and NO Mulai yet: v153 session-only
	 * serve means the overlay must NOT serve (this test predated v153 and
	 * expected serve-on-Terapkan).  v168 rollback v157: no audit
	 * snapshot-match gate; session-active is the only gate. */
	fb_session_test_reset();
	putrep("fbfs/repatch/005-freebattle/Binary/Mission/arcade.bin", 'f', 16);
	putrep("fbfs/repatch/005-freebattle/Placement/pl01/ac000.cat", 'e', 8);
	put("fbfs/repatch/005-freebattle/freebattle.json",
	    "{\"player\":0,\"enemy\":1,\"stage\":10,\"mission\":25}\n");
	check_chunk("fb Terapkan tanpa Mulai: arcade original", "app0/tpk/Chunk00.tpk", 0, 16, "AAAAAAAAAAAAAAAA");
	check_chunk("fb Terapkan tanpa Mulai: placement original", "app0/tpk/Chunk00.tpk", 16, 8, "PPPPPPPP");
	/* Mulai: snapshot player0/enemy1/stage10, json matches -> serve */
	{ const int ok = fb_session_begin(0, 1, 10, 2, 0, 0, 2) > 0;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "fb Mulai session begin"); fails += !ok; }
	check_chunk("fb applied mid-run: arcade fb", "app0/tpk/Chunk00.tpk", 0, 16, "ffffffffffffffff");
	check_chunk("fb applied mid-run: pl01 enemy fb", "app0/tpk/Chunk00.tpk", 16, 8, "eeeeeeee");
	/* content change by rename (panel write): fresh bytes, not the cached fd */
	putrep("fbfs/repatch/005-freebattle/Placement/pl01/ac000.cat.fb-tmp", 'g', 8);
	{ char a[1024], b[1024];
	  snprintf(a, sizeof a, "%s/fbfs/repatch/005-freebattle/Placement/pl01/ac000.cat.fb-tmp", T);
	  snprintf(b, sizeof b, "%s/fbfs/repatch/005-freebattle/Placement/pl01/ac000.cat", T);
	  assert(!rename(a, b)); }
	check_chunk("fb enemy changed by rename: new bytes", "app0/tpk/Chunk00.tpk", 16, 8, "gggggggg");
	/* character switch panel mid-battle: pl01 file removed, pl15 + new
	 * json written.  v175 snapshot gate: sesi berjalan tetap pilihan
	 * Mulai; file baru tidak serve sampai Mulai berikutnya. */
	{ char p[1024]; snprintf(p, sizeof p, "%s/fbfs/repatch/005-freebattle/Placement/pl01/ac000.cat", T); unlink(p); }
	putrep("fbfs/repatch/005-freebattle/Placement/pl15/ac000.cat", 'h', 8);
	put("fbfs/repatch/005-freebattle/freebattle.json",
	    "{\"player\":0,\"enemy\":15,\"stage\":10,\"mission\":25}\n");
	check_chunk("fb switch: pl01 original again", "app0/tpk/Chunk00.tpk", 16, 8, "PPPPPPPP");
	check_chunk("fb panel tengah battle: pl15 original snapshot", "app0/tpk/Chunk00.tpk", 24, 8, "QQQQQQQQ");
	check_chunk("fb panel tengah battle: arcade original snapshot", "app0/tpk/Chunk00.tpk", 0, 16, "AAAAAAAAAAAAAAAA");
	/* exit + Mulai lagi dengan pilihan baru: serve pilihan baru */
	fb_session_end("repatch_test switch");
	{ const int ok = fb_session_begin(0, 15, 10, 2, 0, 0, 2) > 0;
	  printf("%s %-46s\n", ok ? "ok  " : "FAIL", "fb second Mulai session begin"); fails += !ok; }
	check_chunk("fb switch: pl15 enemy fb", "app0/tpk/Chunk00.tpk", 24, 8, "hhhhhhhh");
	check_chunk("fb second Mulai: arcade fb lagi", "app0/tpk/Chunk00.tpk", 0, 16, "ffffffffffffffff");
	/* live .off toggle */
	put("fbfs/repatch/005-freebattle.off", "");
	check_chunk("fb off: arcade original", "app0/tpk/Chunk00.tpk", 0, 16, "AAAAAAAAAAAAAAAA");
	{ char p[1024]; snprintf(p, sizeof p, "%s/fbfs/repatch/005-freebattle.off", T); unlink(p); }
	check_chunk("fb back on: arcade fb", "app0/tpk/Chunk00.tpk", 0, 16, "ffffffffffffffff");
	/* wireless lobby: since v149 a net_lobby.cat READ must not bump the seq
	 * (the file is preloaded at Dojo open); the panel signal is the
	 * sceNetCheckDialog intercept, repatch_wireless_cpu_signal. */
	repatch_net_lobby_seq_shared = 0; repatch_net_lobby_last_ms_shared = 0;
	check_chunk("fb lobby read: original bytes", "app0/tpk/Chunk00.tpk", 32, 8, "NNNNNNNN");
	{ const int ok = repatch_net_lobby_seq() == 0;
	  printf("%s %-46s seq %d\n", ok ? "ok  " : "FAIL", "fb lobby read tidak bump seq (v149)", repatch_net_lobby_seq());
	  fails += !ok; }
	repatch_wireless_cpu_signal();
	{ const int ok = repatch_net_lobby_seq() == 1;
	  printf("%s %-46s seq %d\n", ok ? "ok  " : "FAIL", "fb wireless signal bump seq", repatch_net_lobby_seq());
	  fails += !ok; }
	/* a larger user mod for arcade: slot grows, fb pads, user wins while fb off */
	putrep("fbfs/repatch/010-user/Binary/Mission/arcade.bin", 'u', 20);
	repatch_reload();
	{ char out[32]; const int n = chunk_read("app0/tpk/Chunk00.tpk", 64, 20, out);
	  const int ok = n == 20 && !memcmp(out, "ffffffffffffffff\0\0\0\0", 20);
	  printf("%s %-46s n %d\n", ok ? "ok  " : "FAIL", "fb on over larger user mod: fb padded to slot", n);
	  fails += !ok; }
	put("fbfs/repatch/005-freebattle.off", "");
	check_chunk("fb off: larger user mod served whole", "app0/tpk/Chunk00.tpk", 64, 20, "uuuuuuuuuuuuuuuuuuuu");
	{ char p[1024]; snprintf(p, sizeof p, "%s/fbfs/repatch/005-freebattle.off", T); unlink(p); }
	/* kill switch: no synthesis/watch; a real 005 folder is a plain mod again */
	setenv("RECOMP_FREEBATTLE", "0", 1); repatch_reload();
	{ const int ok = repatch_net_lobby_chunk == -1;
	  printf("%s %-46s lobby_chunk %d\n", ok ? "ok  " : "FAIL", "RECOMP_FREEBATTLE=0: no lobby watch", repatch_net_lobby_chunk);
	  fails += !ok; }
	unsetenv("RECOMP_FREEBATTLE"); repatch_reload();
	fb_session_end("repatch_test done");
}


#if 0 /* deleted state_patch runtime tests (v138), see above */
/* v135 all-states + degenerate + donor registry. Synthetic CAT: model0 NTRL
 * clothes, 1 NTRL skin, 2 BRK0 torn clothes, 3 BRK2 bura, 4 BRK3+BRKS skin
 * (kept), 5 NTRL+BRK0+BRK1 skirt. Plan must tag 0+5 with every break state
 * and index-degenerate only models 2+3, in any context (no battle/H gate). */
static size_t make_v135_cat(uint8_t *out, int tight_names) {
	static const char *tags[] = {"NTRL BAKU", "NTRL", "BRK0 BAKU",
	                             "BRK2 BAKU", "BRK3 BRKS BAKU", "NTRL BRK0 BRK1"};
	static const int mats[] = {0, 1, 0, 0, 1, 0};
	const int n_models = 6;
	const uint32_t models_off = 192, entries_off = models_off + 44 * n_models;
	const uint32_t mats_off = entries_off + 2 * 3 * n_models;
	const uint32_t names_off = mats_off + 20 * 2;
	uint32_t names_size = 0;
	for (int i = 0; i < n_models; i++) names_size += (uint32_t)strlen(tags[i]) + 1;
	const uint32_t names_cap = tight_names ? names_size : ((names_size + 191) & ~63u);
	const uint32_t sub_off = names_off + names_cap;
	const uint32_t tri_off = sub_off + 8 * n_models;
	const uint32_t tmd_size = tri_off + 6 * n_models;
	memset(out, 0, 64 + tmd_size);
	wr32(out + 0, 0); wr32(out + 4, 1); wr32(out + 8, 0);
	wr32(out + 12, 64); wr32(out + 16, 0); wr32(out + 20, 64); wr32(out + 24, tmd_size);
	uint8_t *t = out + 64;
	memcpy(t, "tmd0", 4);
	wr32(t + 40, models_off); wr32(t + 52, entries_off); wr32(t + 56, mats_off);
	wr32(t + 64, names_off); wr32(t + 72, sub_off); wr32(t + 76, tri_off);
	wr32(t + 104, n_models); wr32(t + 116, 3 * n_models);
	wr32(t + 120, 2); wr32(t + 128, names_size);
	wr32(t + 136, n_models); wr32(t + 140, n_models);
	memcpy(t + mats_off + 4, "CSB0", 4);
	memcpy(t + mats_off + 20 + 4, "SKC0", 4);
	uint32_t at = 0;
	for (int i = 0; i < n_models; i++) {
		uint8_t *m = t + models_off + 44 * i;
		m[24] = 3; wr32(m + 28, 3 * (uint32_t)i); wr32(m + 32, at);
		memcpy(t + names_off + at, tags[i], strlen(tags[i]) + 1);
		at += (uint32_t)strlen(tags[i]) + 1;
		uint8_t *e = t + entries_off + 2 * 3 * i;
		e[0] = (uint8_t)mats[i]; e[1] = 96;
		e[2] = (uint8_t)i; e[3] = 64; e[4] = (uint8_t)i; e[5] = 48;
		wr32(t + sub_off + 8 * i, 1); wr32(t + sub_off + 8 * i + 4, (uint32_t)i);
		uint8_t *tri = t + tri_off + 6 * i;
		tri[0] = (uint8_t)(3 * i); tri[2] = (uint8_t)(3 * i + 1); tri[4] = (uint8_t)(3 * i + 2);
	}
	return 64 + tmd_size;
}
static void v135_test(void) {
	static uint8_t cat[4096];
	const size_t cat_len = make_v135_cat(cat, 0);
	RepatchPatchSpan *spans = 0; int n_spans = 0;
	uint8_t *blob = 0; size_t blob_len = 0;
	RepatchBrk3Counts counts;
	int changes = repatch_brk3_plan(cat, cat_len, &spans, &n_spans, &counts, &blob, &blob_len);
	{ const int ok = changes == 4 && counts.retagged == 2 && counts.already == 0
	      && counts.degenerated == 2 && counts.skipped == 0 && !counts.pool_grown;
	  printf("%s %-46s retagged %d degenerated %d skipped %d\n", ok ? "ok  " : "FAIL",
	         "v135 all-states retag + break degenerate", counts.retagged,
	         counts.degenerated, counts.skipped);
	  fails += !ok; }
	for (int i = 0; i < n_spans; i++) {
		memcpy(cat + spans[i].off, spans[i].bytes, spans[i].len);
		free(spans[i].bytes);
	}
	free(spans); spans = 0; n_spans = 0;
	{ /* tags all-states; torn/bura triangles degenerate; kept models intact */
		const uint8_t *t = cat + 64;
		const uint32_t models_off = repatch_rd32(t + 40), names_off = repatch_rd32(t + 64);
		const uint32_t tri_off = repatch_rd32(t + 76);
		const char *tag0 = (const char *)(t + names_off
			+ repatch_rd32(t + models_off + 32));
		const char *tag5 = (const char *)(t + names_off
			+ repatch_rd32(t + models_off + 44 * 5 + 32));
		const int ok = !strcmp(tag0, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU")
			&& !strcmp(tag5, "NTRL BRK0 BRK1 BRK2 BRK3")
			&& t[tri_off + 6 * 2] == 6 && t[tri_off + 6 * 2 + 2] == 6
			&& t[tri_off + 6 * 3] == 9 && t[tri_off + 6 * 3 + 4] == 9
			&& t[tri_off + 2] == 1 && t[tri_off + 6 * 4 + 2] == 13;
		printf("%s %-46s tag0=%s tag5=%s\n", ok ? "ok  " : "FAIL",
		       "v135 tags + degenerate indices only", tag0, tag5);
		fails += !ok;
	}
	changes = repatch_brk3_plan(cat, cat_len, &spans, &n_spans, &counts, &blob, &blob_len);
	{ const int ok = counts.retagged == 0 && counts.already == 2
	      && counts.degenerated == 2;
	  printf("%s %-46s retagged %d already %d degenerated %d\n",
	         ok ? "ok  " : "FAIL", "v135 plan idempotent all-states",
	         counts.retagged, counts.already, counts.degenerated);
	  fails += !ok; }
	for (int i = 0; i < n_spans; i++) free(spans[i].bytes);
	free(spans);
	{ /* tight names pool: plan must rebuild a grown CAT, not fall back */
		static uint8_t tight[4096];
		const size_t tight_len = make_v135_cat(tight, 1);
		uint8_t *grown = 0; size_t grown_len = 0;
		RepatchPatchSpan *gspans = 0; int gn = 0;
		RepatchBrk3Counts gc;
		const int gchanges = repatch_brk3_plan(tight, tight_len, &gspans, &gn, &gc,
		                                       &grown, &grown_len);
		int tag_ok = 0, degen_ok = 0;
		if (grown) {
			int budget = 512;
			RepatchCatNode *root = repatch_cat_parse(grown, grown_len, 0, grown_len, 0, &budget);
			RepatchCatNode **leaves = 0; int nl = 0, capl = 0;
			if (root) repatch_cat_leaves(root, &leaves, &nl, &capl);
			for (int i = 0; i < nl; i++) if (leaves[i]->leaf_kind == 1) {
				RepatchTmd t;
				if (repatch_tmd_parse(grown + leaves[i]->off, (size_t)leaves[i]->size, 0, 0, &t)) {
					tag_ok = t.n_models == 6
						&& !strcmp(t.models[0].tags, "NTRL BRK0 BRK1 BRK2 BRK3 BAKU")
						&& !strcmp(t.models[5].tags, "NTRL BRK0 BRK1 BRK2 BRK3");
					const uint8_t *tri = grown + leaves[i]->off + t.off[RP_SEC_TRIANGLES];
					degen_ok = tri[6 * 2] == 6 && tri[6 * 2 + 2] == 6
						&& tri[6 * 3] == 9 && tri[6 * 3 + 4] == 9 && tri[2] == 1;
					repatch_tmd_free(&t);
				}
			}
			free(leaves); repatch_cat_free(root);
		}
		const int ok = gchanges == 4 && gc.retagged == 2 && gc.degenerated == 2
			&& gc.pool_grown == 1 && grown && grown_len > tight_len
			&& grown_len <= tight_len + (64u << 10) && gn == 0 && tag_ok && degen_ok;
		printf("%s %-46s grown %zu->%zu pool_grown %d\n", ok ? "ok  " : "FAIL",
		       "v135 tight names pool grown blob", tight_len, grown_len, gc.pool_grown);
		fails += !ok;
		for (int i = 0; i < gn; i++) free(gspans[i].bytes);
		free(gspans); free(grown);
	}
	{ const int ok = repatch_ctx_signal_of("Ui/beach_menu.cat") == -1
	      && repatch_ctx_signal_of("Ui/title.cat") == -1
	      && repatch_ctx_signal_of("Model/Field/bg00.cat") == 2
	      && repatch_ctx_signal_of("Placement/pl00/ac000.cat") == 2
	      && repatch_ctx_signal_of("Binary/Mission/arcade.bin") == 2
	      && repatch_ctx_signal_of("Ui/action.cat") == 2
	      && repatch_ctx_signal_of("Placement/bg/dress_bg00.cat") == 1
	      && repatch_ctx_signal_of("Ui/dress_room.cat") == 1;
	  printf("%s %-46s menu=-1 battle=2 dress=1\n", ok ? "ok  " : "FAIL",
	         "v135 context signals menu/battle/dressing");
	  fails += !ok; }
	/* donor registry: capture H+L, replace per NN+H, clear on gate OFF */
	repatch_donors_reset();
	putn("v135fs/donor.cat", cat, cat_len);
	{ char p[1024]; snprintf(p, sizeof p, "%s/v135fs/donor.cat", T);
	  const int fd = open(p, O_RDONLY); assert(fd >= 0);
	  repatch_donor_capture("Model/Costume/Uniform/01_00_H.cat", "original",
	                        -1, fd, 0, cat_len, 1, 0, 0, 0);
	  repatch_donor_capture("Model/Costume/Uniform/01_00_L.cat", "original",
	                        -1, fd, 0, cat_len, 2, 0, 0, 0);
	  repatch_donor_capture("Model/Costume/Swim/01_00_H.cat", "original",
	                        -1, fd, 0, cat_len, 3, 0, 0, 0);
	  const int ok = repatch_donor_count() == 2;
	  printf("%s %-46s donors %d (NN01 H replaced, L kept)\n",
	         ok ? "ok  " : "FAIL", "v135 donor replace per NN+H/L",
	         repatch_donor_count());
	  fails += !ok;
	  const int cleared = repatch_keep_clear_gate_off();
	  const int ok2 = cleared == 2 && repatch_donor_count() == 0;
	  printf("%s %-46s cleared %d\n", ok2 ? "ok  " : "FAIL",
	         "v135 gate OFF clears donors", cleared);
	  fails += !ok2;
	  close(fd);
	}
	(void)changes;
}

/* v136: unique names-pool offsets (torso/tie), degenerate only with a
 * retagged counterpart + triangle-overlap protection, donor identity/
 * snapshot/seq/state-winner/slice/menu-over-battle rules. */
static size_t make_v136_cat(uint8_t *out) {
	static const char *tags[] = {"NTRL BAKU", "BRK0 HIN", "BRK0 BAKU",
	                             "BRK1 BAKU", "NTRL"};
	static const int mats[] = {0, 1, 1, 0, 1};
	const int n_models = 5;
	const uint32_t models_off = 192, entries_off = models_off + 44 * n_models;
	const uint32_t mats_off = entries_off + 2 * 3 * n_models;
	const uint32_t names_off = mats_off + 20 * 2;
	uint32_t names_size = 0;
	for (int i = 0; i < n_models; i++) names_size += (uint32_t)strlen(tags[i]) + 1;
	const uint32_t names_cap = (names_size + 255) & ~63u;
	const uint32_t sub_off = names_off + names_cap;
	const uint32_t tri_off = sub_off + 8 * n_models;
	const uint32_t tmd_size = tri_off + 6 * n_models;
	memset(out, 0, 64 + tmd_size);
	wr32(out + 0, 0); wr32(out + 4, 1); wr32(out + 8, 0);
	wr32(out + 12, 64); wr32(out + 16, 0); wr32(out + 20, 64); wr32(out + 24, tmd_size);
	uint8_t *t = out + 64;
	memcpy(t, "tmd0", 4);
	wr32(t + 40, models_off); wr32(t + 52, entries_off); wr32(t + 56, mats_off);
	wr32(t + 64, names_off); wr32(t + 72, sub_off); wr32(t + 76, tri_off);
	wr32(t + 104, n_models); wr32(t + 116, 3 * n_models);
	wr32(t + 120, 2); wr32(t + 128, names_size);
	wr32(t + 136, n_models); wr32(t + 140, n_models);
	memcpy(t + mats_off + 4, "CSB0", 4);
	memcpy(t + mats_off + 20 + 4, "SKC0", 4);
	uint32_t at = 0;
	for (int i = 0; i < n_models; i++) {
		uint8_t *m = t + models_off + 44 * i;
		m[24] = 3; wr32(m + 28, 3 * (uint32_t)i); wr32(m + 32, at);
		memcpy(t + names_off + at, tags[i], strlen(tags[i]) + 1);
		at += (uint32_t)strlen(tags[i]) + 1;
		uint8_t *e = t + entries_off + 2 * 3 * i;
		e[0] = (uint8_t)mats[i]; e[1] = 96;
		e[2] = (uint8_t)i; e[3] = 64; e[4] = (uint8_t)i; e[5] = 48;
		/* submesh 3 triangle range overlaps kept model 0's range */
		wr32(t + sub_off + 8 * i, 1);
		wr32(t + sub_off + 8 * i + 4, i == 3 ? 0 : (uint32_t)i);
		uint8_t *tri = t + tri_off + 6 * i;
		tri[0] = (uint8_t)(3 * i); tri[2] = (uint8_t)(3 * i + 1);
		tri[4] = (uint8_t)(3 * i + 2);
	}
	return 64 + tmd_size;
}
static void v136_test(void) {
	/* unique pool offsets: models 0 and 2 of make_costume_cat share the
	 * tag "NTRL BAKU" (torso/tie analogue) and must not share an offset */
	{
		static uint8_t cat[4096];
		const size_t cat_len = make_costume_cat(cat, 0);
		RepatchPatchSpan *spans = 0; int n_spans = 0;
		uint8_t *blob = 0; size_t blob_len = 0;
		RepatchBrk3Counts counts;
		repatch_brk3_plan(cat, cat_len, &spans, &n_spans, &counts,
		                  &blob, &blob_len);
		uint8_t *planned = blob ? blob : cat;
		if (!blob) for (int i = 0; i < n_spans; i++)
			memcpy(cat + spans[i].off, spans[i].bytes, spans[i].len);
		const uint8_t *t = planned + 64;
		const uint32_t models_off = repatch_rd32(t + 40);
		int unique = 1;
		for (int a = 0; a < 5; a++) for (int b = a + 1; b < 5; b++)
			if (repatch_rd32(t + models_off + 44 * a + 32)
			    == repatch_rd32(t + models_off + 44 * b + 32)) unique = 0;
		const int ok = unique && counts.names_models == 5;
		printf("%s %-46s names_models %d bytes %llu pool_grown %d\n",
		       ok ? "ok  " : "FAIL", "v136 names pool unique offsets",
		       counts.names_models,
		       (unsigned long long)counts.names_bytes, counts.pool_grown);
		fails += !ok;
		for (int i = 0; i < n_spans; i++) free(spans[i].bytes);
		free(spans); free(blob);
	}
	/* degenerate gating: HIN break kept (no HIN counterpart), BAKU break
	 * degenerated, overlapping-range break skipped */
	{
		static uint8_t cat[4096];
		const size_t cat_len = make_v136_cat(cat);
		RepatchPatchSpan *spans = 0; int n_spans = 0;
		uint8_t *blob = 0; size_t blob_len = 0;
		RepatchBrk3Counts counts;
		repatch_brk3_plan(cat, cat_len, &spans, &n_spans, &counts,
		                  &blob, &blob_len);
		uint8_t *planned = blob ? blob : cat;
		if (!blob) for (int i = 0; i < n_spans; i++)
			memcpy(cat + spans[i].off, spans[i].bytes, spans[i].len);
		const uint8_t *t = planned + 64;
		const uint32_t tri_off = repatch_rd32(t + 76);
		const int ok = counts.retagged == 1 && counts.degenerated == 1
			&& counts.skipped == 1 && counts.no_counterpart == 1
			&& t[tri_off + 6 * 1 + 2] == 4        /* HIN kept intact */
			&& t[tri_off + 6 * 2 + 2] == 6        /* BAKU degenerated */
			&& t[tri_off + 2] == 1;               /* overlap range intact */
		printf("%s %-46s retagged %d degen %d skipped %d no_cp %d\n",
		       ok ? "ok  " : "FAIL",
		       "v136 degen counterpart+overlap only",
		       counts.retagged, counts.degenerated, counts.skipped,
		       counts.no_counterpart);
		fails += !ok;
		for (int i = 0; i < n_spans; i++) free(spans[i].bytes);
		free(spans); free(blob);
	}
	/* donor identity/snapshot/seq + capture restrictions */
	{
		static uint8_t cat[4096], cat2[4096];
		const size_t cat_len = make_v135_cat(cat, 0);
		memcpy(cat2, cat, cat_len); cat2[100] ^= 0x5a;
		repatch_donors_reset();
		putn("v136fs/donor.cat", cat, cat_len);
		putn("v136fs/donor2.cat", cat2, cat_len);
		char p[1024]; snprintf(p, sizeof p, "%s/v136fs/donor.cat", T);
		const int fd = open(p, O_RDONLY); assert(fd >= 0);
		snprintf(p, sizeof p, "%s/v136fs/donor2.cat", T);
		const int fd2 = open(p, O_RDONLY); assert(fd2 >= 0);
		__atomic_store_n(&repatch_ctx_battle_epoch, 7, __ATOMIC_RELEASE);
		repatch_donor_capture("Model/Costume/Uniform/01_00_H.cat",
		                      "original", -1, fd, 0, cat_len, 10, 0, 0, 0);
		repatch_donor_capture("Model/Costume/Uniform/01_00_H.cat",
		                      "original", -1, fd, 0, cat_len, 99, 0, 0, 0);
		int seq_ok = 0, snap_ok = 0;
		pthread_mutex_lock(&repatch_keep_lock);
		for (int i = 0; i < REPATCH_DONOR_MAX; i++)
			if (repatch_donors[i].used) {
				seq_ok = repatch_donors[i].seq == 10;
				snap_ok = repatch_donors[i].snapshot
					&& !memcmp(repatch_donors[i].snapshot, cat, cat_len)
					&& repatch_donors[i].identity_hash
					   == repatch_fnv1a64(cat, cat_len);
			}
		pthread_mutex_unlock(&repatch_keep_lock);
		/* state_patch winner + non-load-start slice: both rejected */
		repatch_donor_capture("Model/Costume/FreeCos/01_00_H.cat",
		                      "clothes", 3, fd2, 0, cat_len, 100, 0, 1, 0);
		repatch_donor_capture("Model/Costume/FreeCos/01_00_L.cat",
		                      "original", -1, fd2, 0, cat_len, 101, 0, 0, 64);
		const int reject_ok = repatch_donor_count() == 1;
		/* battle capture replaces; menu in same epoch cannot */
		repatch_donor_capture("Model/Costume/Uniform/01_00_H.cat",
		                      "original", -1, fd2, 0, cat_len, 20, 1, 0, 0);
		repatch_donor_capture("Model/Costume/Swim/01_00_H.cat",
		                      "original", -1, fd, 0, cat_len, 21, 0, 0, 0);
		int battle_kept = 0;
		pthread_mutex_lock(&repatch_keep_lock);
		for (int i = 0; i < REPATCH_DONOR_MAX; i++)
			if (repatch_donors[i].used)
				battle_kept = repatch_donors[i].ctx_battle
					&& !strcasecmp(repatch_donors[i].internal,
					               "Model/Costume/Uniform/01_00_H.cat")
					&& repatch_donors[i].seq == 20;
		pthread_mutex_unlock(&repatch_keep_lock);
		/* after battle EXIT epoch bump, menu capture replaces again */
		__atomic_store_n(&repatch_ctx_battle_epoch, 8, __ATOMIC_RELEASE);
		repatch_donor_capture("Model/Costume/Swim/01_00_H.cat",
		                      "original", -1, fd, 0, cat_len, 22, 0, 0, 0);
		int menu_after = 0;
		pthread_mutex_lock(&repatch_keep_lock);
		for (int i = 0; i < REPATCH_DONOR_MAX; i++)
			if (repatch_donors[i].used)
				menu_after = !strcasecmp(repatch_donors[i].internal,
				                         "Model/Costume/Swim/01_00_H.cat");
		pthread_mutex_unlock(&repatch_keep_lock);
		const int stem_ok =
			repatch_costume_same_stem("Model/Costume/Uniform/01_00_H.cat",
			                          "Model/Costume/Uniform/01_00_L.cat")
			&& !repatch_costume_same_stem("Model/Costume/Uniform/01_00_H.cat",
			                              "Model/Costume/FreeCos/01_00_L.cat");
		const int ok = seq_ok && snap_ok && reject_ok && battle_kept
		               && menu_after && stem_ok;
		printf("%s %-46s seq %d snap %d reject %d battle %d menu %d stem %d\n",
		       ok ? "ok  " : "FAIL",
		       "v136 donor identity/snapshot/restrictions",
		       seq_ok, snap_ok, reject_ok, battle_kept, menu_after, stem_ok);
		fails += !ok;
		repatch_keep_clear_gate_off();
		close(fd); close(fd2);
	}
}

#endif /* deleted state_patch runtime tests (v138) */

/* v168 patch-as-overlay (core v165, no DLC registration): base
 * Chunk00 only, patch Chunk22/24/26. Patch filename/chunk must never
 * serve whole-file; patch entries overlay base slots (src_off), user
 * mod wins, patch OFF = original, patch-only unavailable, invalid
 * range + size0 skipped, ALL sound/ files from 00-update excluded
 * (whole-file + per-entry + patch candidate), malformed patch index
 * = base continues. */
static void patch_test(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/patchfs", T);
	static const struct { const char *name; int chunk, index; } base[] = {
		{"Model/Playable/pl01_00/pl01_00_H.cat", 0, 0},
		{"Ui/title.cat", 0, 1},
		{"Model/Costume/Ninja/01_00_H.cat", 0, 2},
		{"sound/pl01.acb", 0, 3},
		{"Ui/zero.cat", 0, 4},
	};
	uint8_t fn[2048] = {0}; const int nn = 5;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8,
		     (uint32_t)base[i].index << 16 | (uint32_t)base[i].chunk << 8);
		const size_t l = strlen(base[i].name) + 1;
		memcpy(fn + at, base[i].name, l); at += l;
	}
	putn("patchfs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + 5 * 16] = {0}; wr64(bin + 8, 5);
	static const struct { uint64_t size, off; } b0[] = {{16,0},{8,16},{8,24},{8,32},{0,40}};
	for (int i = 0; i < 5; i++) {
		wr64(bin + 16 + (size_t)i * 16, b0[i].size);
		wr64(bin + 24 + (size_t)i * 16, b0[i].off);
	}
	putn("patchfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	char tpk[40]; memset(tpk, 'A', 16); memset(tpk + 16, 'T', 8);
	memset(tpk + 24, 'C', 8); memset(tpk + 32, 'S', 8);
	putn("patchfs/app0/tpk/Chunk00.tpk", tpk, sizeof tpk);
	/* v170 table-base fixture (Chunk01 base / Chunk23 patch, terpisah
	 * dari layout Chunk00): tabel Binary/Param + Binary/Mission +
	 * Placement harus base, aset effect/ + Model/Obj tetap overlay
	 * patch. Filename base dibangun ulang dengan 5 entri tambahan. */
	{
		static const struct { const char *name; int chunk, index; } all[] = {
			{"Model/Playable/pl01_00/pl01_00_H.cat", 0, 0},
			{"Ui/title.cat", 0, 1},
			{"Model/Costume/Ninja/01_00_H.cat", 0, 2},
			{"sound/pl01.acb", 0, 3},
			{"Ui/zero.cat", 0, 4},
			{"Binary/Param/Player/cosinfo.bin", 1, 0},
			{"Binary/Mission/special.bin", 1, 1},
			{"Placement/perfpoint.bin", 1, 2},
			{"effect/com_tu.cat", 1, 3},
			{"Model/Obj/obj00.cat", 1, 4},
		};
		uint8_t fn2[4096] = {0}; const int n2 = 10;
		wr32(fn2 + 4, (uint32_t)n2);
		size_t at2 = 8 + (size_t)n2 * 8;
		for (int i = 0; i < n2; i++) {
			wr32(fn2 + 8 + (size_t)i * 8, (uint32_t)at2);
			wr32(fn2 + 12 + (size_t)i * 8,
			     (uint32_t)all[i].index << 16 | (uint32_t)all[i].chunk << 8);
			const size_t l = strlen(all[i].name) + 1;
			memcpy(fn2 + at2, all[i].name, l); at2 += l;
		}
		putn("patchfs/app0/Fnames/filename.bin", fn2, at2);
		uint8_t bin1[16 + 5 * 16] = {0}; wr64(bin1 + 8, 5);
		for (int i = 0; i < 5; i++) {
			wr64(bin1 + 16 + (size_t)i * 16, 8);
			wr64(bin1 + 24 + (size_t)i * 16, (uint64_t)i * 8);
		}
		putn("patchfs/app0/tpk/Chunk01.bin", bin1, sizeof bin1);
		char tpk1[40];
		memset(tpk1, 'b', 8); memset(tpk1 + 8, 'm', 8);
		memset(tpk1 + 16, 'f', 8); memset(tpk1 + 24, 'e', 8);
		memset(tpk1 + 32, 'o', 8);
		putn("patchfs/app0/tpk/Chunk01.tpk", tpk1, sizeof tpk1);
	}
	/* patch index: H/title in Chunk22, Ninja Chunk24, DLC-only
	 * Chunk26, one invalid range, one base-chunk entry (no patch
	 * Chunk00 shipped: base serves it) */
	static const struct { const char *name; int chunk, index; } pat[] = {
		{"Model/Playable/pl01_00/pl01_00_H.cat", 22, 0},
		{"Ui/title.cat", 22, 1},
		{"Model/Costume/Ninja/01_00_H.cat", 24, 0},
		{"Model/Costume/FreeCos/99_00_H.cat", 26, 0},
		{"Ui/title.cat", 22, 2},
		{"Ui/common.cat", 0, 0},
		{"sound/pl01.acb", 22, 3},
		{"Ui/zero.cat", 22, 4},
		{"sound/sysvoice.acb", 22, 3},
		{"Binary/Param/Player/cosinfo.bin", 23, 0},
		{"Binary/Mission/special.bin", 23, 1},
		{"Placement/perfpoint.bin", 23, 2},
		{"effect/com_tu.cat", 23, 3},
		{"Model/Obj/obj00.cat", 23, 4},
	};
	uint8_t pfn[4096] = {0}; const int pn = 14;
	wr32(pfn + 4, (uint32_t)pn);
	at = 8 + (size_t)pn * 8;
	for (int i = 0; i < pn; i++) {
		wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(pfn + 12 + (size_t)i * 8,
		     (uint32_t)pat[i].index << 16 | (uint32_t)pat[i].chunk << 8);
		const size_t l = strlen(pat[i].name) + 1;
		memcpy(pfn + at, pat[i].name, l); at += l;
	}
	putn("patchfs/repatch/00-update/Fnames/filename.bin", pfn, at);
	/* Chunk22: H 20 'P' at 0, title 8 'p' at 20, invalid 999 at 28,
	 * sound 8 'x' at 28, zero-target 8 'z' at 36 */
	uint8_t pbin[16 + 5 * 16] = {0}; wr64(pbin + 8, 5);
	static const struct { uint64_t size, off; } pb[] = {{20,0},{8,20},{999,28},{8,28},{8,36}};
	for (int i = 0; i < 5; i++) {
		wr64(pbin + 16 + (size_t)i * 16, pb[i].size);
		wr64(pbin + 24 + (size_t)i * 16, pb[i].off);
	}
	putn("patchfs/repatch/00-update/tpk/Chunk22.bin", pbin, sizeof pbin);
	char ptpk[44]; memset(ptpk, 'P', 20); memset(ptpk + 20, 'p', 8);
	memset(ptpk + 28, 'x', 8); memset(ptpk + 36, 'z', 8);
	putn("patchfs/repatch/00-update/tpk/Chunk22.tpk", ptpk, sizeof ptpk);
	uint8_t pbin24[32] = {0}; wr64(pbin24 + 8, 1);
	wr64(pbin24 + 16, 8); wr64(pbin24 + 24, 0);
	putn("patchfs/repatch/00-update/tpk/Chunk24.bin", pbin24, sizeof pbin24);
	putrep("patchfs/repatch/00-update/tpk/Chunk24.tpk", 'n', 8);
	putn("patchfs/repatch/00-update/tpk/Chunk26.bin", pbin24, sizeof pbin24);
	putrep("patchfs/repatch/00-update/tpk/Chunk26.tpk", 'd', 8);
	/* v170 Chunk23 patch: cosinfo 'P' special 'S' perfpoint 'F'
	 * com_tu 'E' obj 'O' (8 byte tiap entri) */
	{
		uint8_t pbin23[16 + 5 * 16] = {0}; wr64(pbin23 + 8, 5);
		for (int i = 0; i < 5; i++) {
			wr64(pbin23 + 16 + (size_t)i * 16, 8);
			wr64(pbin23 + 24 + (size_t)i * 16, (uint64_t)i * 8);
		}
		putn("patchfs/repatch/00-update/tpk/Chunk23.bin", pbin23, sizeof pbin23);
		char ptpk23[40];
		memset(ptpk23, 'P', 8); memset(ptpk23 + 8, 'S', 8);
		memset(ptpk23 + 16, 'F', 8); memset(ptpk23 + 24, 'E', 8);
		memset(ptpk23 + 32, 'O', 8);
		putn("patchfs/repatch/00-update/tpk/Chunk23.tpk", ptpk23, sizeof ptpk23);
	}
	put("patchfs/repatch/00-update/Binary/Param/Player/cosinfo.bin", "PATCHCOS");
	put("patchfs/repatch/00-update/Placement/perfpoint.bin", "PATCHPRF");
	put("patchfs/repatch/00-update/Motion/Room/Dress_Motion.cat", "PATCHMOT");
	put("patchfs/repatch/010-user/Binary/Param/Player/cosinfo.bin", "USERCOS!");
	put("patchfs/repatch/010-user/Motion/Player/pl01_act.cat", "USERMOT!");
	put("patchfs/repatch/00-update/font/font.bin", "PATCHFONT");
	put("patchfs/app0/sound/sysvoice.acb", "BASEVOICE");
	put("patchfs/repatch/00-update/sound/sysvoice.acb", "PATCHVOICE");
	put("patchfs/repatch/00-update/sound/pl01.acb", "PATCHACB!");
	put("patchfs/repatch/00-update/sound/ps4_ev.acf", "PATCHACF");
	put("patchfs/app0/sound/ps4_ev.acf", "BASEACF");
	put("patchfs/repatch/00-update/Binary/Action/pl19_anim.bin", "PATCH452");
	put("patchfs/repatch/00-update/Binary/Text/JP.cat", "PATCHEN!");
	put("patchfs/repatch/00-update/Ui/common.cat", "PATCHUI!");
	put("patchfs/repatch/00-update/system/font/font.bin", "PATCHFNT");
	put("patchfs/repatch/010-user/Ui/common.cat", "USERUI!!");
	put("patchfs/repatch/010-user/Binary/Action/pl19_anim.bin", "USER397!");
	putrep("patchfs/repatch/010-user/Model/Playable/pl01_00/pl01_00_H.cat",
	       'u', 16);
	repatch_reload();
	/* whole-file: patch index/chunks blocked, loose patch served */
	{
		char buf[1024]; int ok = 1;
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
		     strstr(buf, "/app0/Fnames/filename.bin");
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk22.tpk", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk00.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/font/font.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "00-update");
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk16.tpk", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/sound/sysvoice.acb", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
		     strstr(buf, "/app0/sound/sysvoice.acb");
		snprintf(buf, sizeof buf, "%s/app0/sound/pl01.acb", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/sound/ps4_ev.acf", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		/* v169 base-coherent exclusions; user mod still wins */
		snprintf(buf, sizeof buf, "%s/app0/Binary/Text/JP.cat", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/system/font/font.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/Ui/common.cat", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "010-user");
		snprintf(buf, sizeof buf, "%s/app0/Binary/Action/pl19_anim.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "010-user");
		/* v170 table-base whole-file: Binary/Param user menang,
		 * Placement patch tidak pernah whole-file */
		snprintf(buf, sizeof buf, "%s/app0/Binary/Param/Player/cosinfo.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "010-user");
		snprintf(buf, sizeof buf, "%s/app0/Placement/perfpoint.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/Motion/Room/Dress_Motion.cat", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		snprintf(buf, sizeof buf, "%s/app0/Motion/Player/pl01_act.cat", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "010-user");
		printf("%s v170 patch index/chunk+sound/action/id-ui/table not whole-file, user wins, loose served\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* v170 table-base per-entry: special/perfpoint base, cosinfo
	 * mod pengguna tetap menang atas base+patch, aset effect/com_tu
	 * + Model/Obj tetap overlay patch */
	check_chunk("v170 patch ON cosinfo user mod wins", "app0/tpk/Chunk01.tpk", 0, 8,
	            "USERCOS!");
	check_chunk("v170 patch ON special base table", "app0/tpk/Chunk01.tpk", 8, 8,
	            "mmmmmmmm");
	check_chunk("v170 patch ON perfpoint base table", "app0/tpk/Chunk01.tpk", 16, 8,
	            "ffffffff");
	/* v171 asset-base: effect/ + Model/Obj patch ditahan base
	 * (aset era patch leaf bertambah), bukan overlay lagi */
	check_chunk("v171 patch ON com_tu effect base", "app0/tpk/Chunk01.tpk", 24, 8,
	            "eeeeeeee");
	check_chunk("v171 patch ON obj model base", "app0/tpk/Chunk01.tpk", 32, 8,
	            "oooooooo");
	/* v169: Ui/title patch excluded (base ID/UI), battle patch bytes
	 * still overlay; user wins H */
	check_chunk("v169 patch ON Ui/title base ID", "app0/tpk/Chunk00.tpk", 16, 8,
	            "TTTTTTTT");
	/* candidates: H user+patch, Ninja patch, cosinfo user = 4;
	 * com_tu/obj asset-base v171, title Ui + tabel Binary/Placement
	 * patch excluded, patch-only FreeCos unavailable, sound skipped,
	 * zero size0 refused, invalid + base-chunk skipped */
	{
		const int ok = repatch_chunk_n == 4;
		printf("%s v171 patch candidates %d (want 4, Ui/action/id/table/asset excluded, patch-only unavailable, sound/size0 refused)\n",
		       ok ? "ok  " : "FAIL", repatch_chunk_n); fails += !ok;
	}
	check_chunk("v168 sound base entry original (patch sound excluded)",
	            "app0/tpk/Chunk00.tpk", 32, 8, "SSSSSSSS");
	check_chunk("v165 patch ON battle Ninja", "app0/tpk/Chunk00.tpk", 24, 8,
	            "nnnnnnnn");
	check_chunk("v165 user mod wins over patch H (virtual slot)",
	            "app0/tpk/Chunk00.tpk", 64, 16, "uuuuuuuuuuuuuuuu");
	/* user off: larger patch H fits slot (max candidate) */
	put("patchfs/repatch/010-user.off", "");
	check_chunk("v165 patch H larger entry src_off", "app0/tpk/Chunk00.tpk",
	            64, 20, "PPPPPPPPPPPPPPPPPPPP");
	/* patch OFF: original title/battle/H, no crash */
	put("patchfs/repatch/00-update.off", "");
	check_chunk("v165 patch OFF title original", "app0/tpk/Chunk00.tpk",
	            16, 8, "TTTTTTTT");
	check_chunk("v165 patch OFF battle original", "app0/tpk/Chunk00.tpk",
	            24, 8, "CCCCCCCC");
	{
		char out[32]; const int n = chunk_read("app0/tpk/Chunk00.tpk",
		                                       64, 20, out);
		const int ok = n == 20 && !memcmp(out, "AAAAAAAAAAAAAAAA\0\0\0\0", 20);
		printf("%s v165 patch OFF H original padded to slot n=%d\n",
		       ok ? "ok  " : "FAIL", n); fails += !ok;
	}
	/* patch ON again live */
	{
		char p[1024];
		snprintf(p, sizeof p, "%s/repatch/00-update.off", chunk_fs);
		unlink(p);
	}
	check_chunk("v169 patch ON again Ui/title base ID", "app0/tpk/Chunk00.tpk", 16, 8,
	            "TTTTTTTT");
	/* malformed patch filename: candidates skipped, base continues */
	put("patchfs/repatch/00-update/Fnames/filename.bin", "GARBAGE!");
	repatch_reload();
	check_chunk("v165 malformed patch title base", "app0/tpk/Chunk00.tpk",
	            16, 8, "TTTTTTTT");
	{
		const int ok = repatch_chunk_n == 2;   /* user H + user cosinfo (off) */
		printf("%s v165 malformed patch candidates %d (want 2 user)\n",
		       ok ? "ok  " : "FAIL", repatch_chunk_n); fails += !ok;
	}
}


/* v168 rollback: no DLC registration / EVD alias. Licence folders +
 * update ON do not make an EVD id installed; patch-only entries stay
 * unavailable (patch_test). */
static void evd_test(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/evdfs", T);
	put("evdfs/addcont0/CA0001AX00000000/data.bin", "x");
	put("evdfs/addcont0/CD0001SISTER0000/data.bin", "x");
	put("evdfs/addcont0/CH0001TOPEND0000/data.bin", "x");
	put("evdfs/repatch/00-update/Fnames/filename.bin", "12345678");
	put("evdfs/repatch/00-update/tpk/Chunk22.tpk", "data");
	const int ok = !addcont_installed(chunk_fs, "EVDCST0000000000", 16) &&
	               !addcont_path_installed(chunk_fs, "addcont0:EVDCST0000000001/data.bin") &&
	               addcont_installed(chunk_fs, "CA0001AX00000000", 16);
	printf("%s v168 EVD not installed (no alias/registration), licence folder installed\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
}

/* v182 delta runtime_patch (synthetic): a break_off declaration synthesizes
 * costume slots with +4 KiB slack even with no CAT files in the mod; a
 * transform that cannot parse the (fake) CAT serves winner/original bytes
 * padded to the slot, never a crash/truncation. Real-CAT byte equivalence
 * is proven by mod-uzaki-shirt/simulate_delta.py +
 * mod-break-off-universal/simulate_delta.py (runtime_patch_harness.c). */
static void delta_test(void) {
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/00_00_H.cat", 0},
		{"Model/Costume/Uniform/01_00_H.cat", 1},
		{"Model/Costume/Swim/00_00_H.cat", 2},   /* not a delta category: no slot */
	};
	uint8_t fn[1024] = {0}; const int nn = 3;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("deltafs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + 3 * 16] = {0}; wr64(bin + 8, 3);
	for (int i = 0; i < 3; i++) { wr64(bin + 16 + (size_t)i * 16, 16); wr64(bin + 24 + (size_t)i * 16, (uint64_t)(16 * i)); }
	putn("deltafs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	char tpk[48]; memset(tpk, 'A', 16); memset(tpk + 16, 'B', 16); memset(tpk + 32, 'S', 16);
	putn("deltafs/app0/tpk/Chunk00.tpk", tpk, sizeof tpk);
	put("deltafs/repatch/010-breakoff/mod.json",
	    "{\"name\":\"Break Off\",\"runtime_patch\":{\"kind\":\"break_off\"}}");
	putrep("deltafs/repatch/020-plain/Model/Costume/Uniform/01_00_H.cat", 'm', 16);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/deltafs", T);
	repatch_reload();
	/* bin table: costume slots virtual with slack, Swim untouched */
	{
		char hp[1024]; snprintf(hp, sizeof hp, "%s/app0/tpk/Chunk00.bin", chunk_fs);
		int src = -9; const int chunk = repatch_chunk_bin_of_path(chunk_fs, hp, 0, &src);
		uint8_t buf[16 + 3 * 16]; memcpy(buf, bin, sizeof buf);
		repatch_chunk_bin_overlay(chunk_fs, 0, chunk, src, 0, buf, sizeof buf);
		uint64_t size0, off0, size1, off1, size2, off2;
		memcpy(&size0, buf + 16, 8); memcpy(&off0, buf + 24, 8);
		memcpy(&size1, buf + 32, 8); memcpy(&off1, buf + 40, 8);
		memcpy(&size2, buf + 48, 8); memcpy(&off2, buf + 56, 8);
		const int ok = chunk == 0 && size0 == 16 + 4096 && size1 == 16 + 4096
			&& size2 == 16 && off2 == 32 && off0 >= 48 && off1 > off0;
		printf("%s %-46s sizes %llu/%llu/%llu offs %llu/%llu/%llu\n", ok ? "ok  " : "FAIL",
		       "v182 delta slots synthesized with slack, Swim none",
		       (unsigned long long)size0, (unsigned long long)size1, (unsigned long long)size2,
		       (unsigned long long)off0, (unsigned long long)off1, (unsigned long long)off2);
		fails += !ok;
		/* fake CAT cannot retag: original/winner bytes padded, no crash */
		char out[4200];
		int n = chunk_read("app0/tpk/Chunk00.tpk", off0, 4112, out);
		int ok0 = n == 4112 && !memcmp(out, "AAAAAAAAAAAAAAAA", 16);
		for (int i = 16; i < 4112; i++) if (out[i]) ok0 = 0;
		printf("%s %-46s n %d\n", ok0 ? "ok  " : "FAIL",
		       "v182 break retag fail -> original padded", n);
		fails += !ok0;
		n = chunk_read("app0/tpk/Chunk00.tpk", off1, 4112, out);
		int ok1 = n == 4112 && !memcmp(out, "mmmmmmmmmmmmmmmm", 16);
		for (int i = 16; i < 4112; i++) if (out[i]) ok1 = 0;
		printf("%s %-46s n %d\n", ok1 ? "ok  " : "FAIL",
		       "v182 break retag fail -> winner padded", n);
		fails += !ok1;
	}
	/* malformed declaration: ignored, plain files still serve, no slots */
	put("deltafs/repatch/010-breakoff/mod.json",
	    "{\"name\":\"Break Off\",\"runtime_patch\":{\"kind\":\"terbang\"}}");
	repatch_reload();
	check_chunk("v182 malformed declaration: winner plain", "app0/tpk/Chunk00.tpk", 16, 16,
	            "mmmmmmmmmmmmmmmm");
	check_chunk("v182 malformed declaration: original plain", "app0/tpk/Chunk00.tpk", 0, 16,
	            "AAAAAAAAAAAAAAAA");
}

int main(void) {
	snprintf(T, sizeof T, "%s/repatch_test.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp"); assert(mkdtemp(T));
	/* the game and its update; layered by the pipeline's own step */
	put("app0/eboot.bin", "GAME-EBOOT"); put("app0/sce_module/libx.suprx", "GAME-MOD");
	put("app0/data/only_game.cpk", "G1"); put("app0/data/game_upd.cpk", "G2"); put("app0/data/all3.cpk", "G3");
	put("patch0/data/game_upd.cpk", "U2"); put("patch0/data/all3.cpk", "U3"); put("patch0/data/upd_mod_off.cpk", "U4");
	char cmd[2048]; snprintf(cmd, sizeof cmd, "python3 ../../pipeline/packs.py layer %s/app0 %s/patch0 %s/fs/app0 >/dev/null", T, T, T);
	if (system(cmd)) { printf("FAIL the layering step (%s)\n", cmd); return 1; }
	/* the mods: "a-english" (on), "b-other" (on, later by name), "c-off" (switched off) */
	put("fs/repatch/a-english/data/all3.cpk", "M3"); put("fs/repatch/a-english/data/new_in_mod.cpk", "M5");
	put("fs/repatch/a-english/eboot.bin", "MOD-EBOOT"); put("fs/repatch/a-english/sce_module/libx.suprx", "MOD-MOD");
	put("fs/repatch/b-other/data/all3.cpk", "B3"); put("fs/repatch/b-other/data/only_game.cpk", "B1");
	put("fs/repatch/c-off/data/upd_mod_off.cpk", "OFF"); put("fs/repatch/c-off.off", "");
	/* v117 Senran layout: update data as fs/repatch/00-update, user mods NNN-<slug> */
	put("fs/repatch/00-update/data/all3.cpk", "UU3"); put("fs/repatch/00-update/data/only_update.cpk", "UU6");
	put("fs/repatch/010-user/data/only_update.cpk", "MU6");

	check("game only", "data/only_game.cpk", "B1", 1);   /* (b-other has it: a mod over the game) */
	check("game + update: the update's", "data/game_upd.cpk", "U2", 0);
	check("game + update + mod: the mod's", "data/all3.cpk", "M3", 1);
	check("two mods: the first by name", "data/all3.cpk", "M3", 1);
	check("a file only the mod has", "data/new_in_mod.cpk", "M5", 1);
	check("a mod switched off: the update's", "data/upd_mod_off.cpk", "U4", 0);
	check("user mod > 00-update", "data/only_update.cpk", "MU6", 1);
	check("user mod > 00-update > game", "data/all3.cpk", "M3", 1);
	check("a mod's eboot.bin: refused, the game's", "eboot.bin", "GAME-EBOOT", -1);
	check("a mod's sce_module/*.suprx: refused", "sce_module/libx.suprx", "GAME-MOD", -1);
	check("nowhere: not found", "data/missing.cpk", "(none)", 0);
	{	/* outside app0: left alone */
		char buf[1024], fs[600]; snprintf(fs, sizeof fs, "%s/fs", T); snprintf(buf, sizeof buf, "%s/ux0/data/all3.cpk", fs);
		const int rc = repatch_apply(buf, sizeof buf, fs, 0); char want[1024]; snprintf(want, sizeof want, "%s/ux0/data/all3.cpk", fs);
		const int ok = rc == 0 && !strcmp(buf, want); printf("%s outside app0: untouched\n", ok ? "ok  " : "FAIL"); fails += !ok;
	}
	setenv("RECOMP_REPATCH", "0", 1); repatch_reload();
	check("RECOMP_REPATCH=0: no mod", "data/all3.cpk", "U3", 0);
	unsetenv("RECOMP_REPATCH"); repatch_reload();
	put("fs/repatch/a-english.off", "");   /* v122: live, no reload -- next open sees it */
	check("a-english off: b-other's", "data/all3.cpk", "B3", 1);
	put("fs/repatch/b-other.off", ""); put("fs/repatch/010-user.off", ""); repatch_reload();
	check("all user mods off: 00-update's", "data/all3.cpk", "UU3", 1);
	check("00-update over game alone", "data/only_update.cpk", "UU6", 1);
	/* sound-acf: 00-update never overlays sound/<name>.acf (base ACF effective --
	 * patch ACF drops bgm/se/voice category AISACs, sliders/voice broke);
	 * a user mod's ACF still wins */
	put("fs/app0/sound/ps4_ev.acf", "BASEACF");
	put("fs/repatch/00-update/sound/ps4_ev.acf", "PATCHACF");
	check("00-update ACF excluded: base ACF", "sound/ps4_ev.acf", "BASEACF", 0);
	put("fs/app0/sound/pl01.acb", "BASEACB");
	put("fs/repatch/00-update/sound/pl01.acb", "PATCHACB");
	check("00-update ACB excluded: base ACB", "sound/pl01.acb", "BASEACB", 0);
	put("fs/app0/sound/pl01.awb", "BASEAWB");
	put("fs/repatch/00-update/sound/pl01.awb", "PATCHAWB");
	check("00-update AWB excluded: base AWB", "sound/pl01.awb", "BASEAWB", 0);
	put("fs/app0/sound/sysvoice.acb", "BASESYS");
	put("fs/repatch/00-update/sound/sysvoice.acb", "PATCHSYS");
	check("00-update sysvoice excluded: base", "sound/sysvoice.acb", "BASESYS", 0);
	put("fs/repatch/010-user/sound/ps4_ev.acf", "USERACF");
	snprintf(cmd, sizeof cmd, "rm %s/fs/repatch/010-user.off", T); if (system(cmd)) {}
	repatch_reload();
	check("user mod ACF still wins", "sound/ps4_ev.acf", "USERACF", 1);
	chunk_test();
	context_test();
	body_test();
	/* compose/brks/brk3/v132/v135/v136: deleted state_patch runtime (v138), #if 0 above */
	freebattle_test();
	patch_test();
	delta_test();
	evd_test();
	snprintf(cmd, sizeof cmd, "rm -rf %s", T); if (system(cmd)) {}
	if (fails) { printf("%d check(s) failed\n", fails); return 1; }
	printf("repatch_test: all checks passed (mod > update > game; a mod's program refused; per-entry Chunk overlay; v120 context overlay)\n");
	return 0;
}
