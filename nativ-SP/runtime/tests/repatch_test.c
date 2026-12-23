/* REPATCH-01: a game's data mods over its app0 (runtime/core/repatch.h), the order the game's file reads see:
 * a mod's file > the update's > the game's. Synthetic: a fake game (app0), its fake update (patch0), layered by the
 * pipeline's own step (pipeline/packs.py layer, as vitarecomp import does) into fs/app0, and fake mods in fs/repatch.
 * A mod's eboot.bin / sce_module / .suprx is refused (the game's own is read); a mod switched off (<mod>.off) and
 * RECOMP_REPATCH=0 read no mod; paths outside app0 are left alone.
 * Build: cc -O1 -g -Wall -I ../core repatch_test.c -lpthread   (needs python3 on PATH: the layering step) */
/* v122 body options stub (settings.c in the runtime): defaults Normal Ikaruga, Transform Miyabi */
#include <string.h>
static int test_body_normal, test_body_transform = 1; static unsigned test_settings_gen = 1;
static int test_dlc_patch_costume;
int settings_int(const char *key, int def) {
	if (!strcmp(key, "miyabi_body_normal")) return test_body_normal;
	if (!strcmp(key, "miyabi_body_transform")) return test_body_transform;
	if (!strcmp(key, "dlc_patch_costume")) return test_dlc_patch_costume;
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
/* binary fixture (AFS2 AWB): exact bytes + rc */
static void check_bin(const char *what, const char *rel,
                      const unsigned char *want, size_t want_len,
                      int want_rc) {
	char buf[1024], fs[600];
	snprintf(fs, sizeof fs, "%s/fs", T);
	snprintf(buf, sizeof buf, "%s/app0/%s", fs, rel);
	const int rc = repatch_apply(buf, sizeof buf, fs, 0);
	unsigned char out[256]; ssize_t n = -1;
	const int fd = open(buf, O_RDONLY);
	if (fd >= 0) { n = read(fd, out, sizeof out); close(fd); }
	const int ok = rc == want_rc &&
		(want ? n == (ssize_t)want_len &&
		        !memcmp(out, want, want_len)
		      : n < 0);
	printf("%s %-46s app0:%-24s -> %zdB (rc %d)\n",
	       ok ? "ok  " : "FAIL", what, rel, n, rc);
	if (!ok) fails++;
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
	{ const int ok = repatch_chunk_n == 9;   /* v194 candidates: Hx2 Lx1 Ninjax2 Motionx2 Uix2 (00-update Ui+Playable asset-base excluded); Chunk16 refused */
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
	      && repatch_ctx_orig_served == 1 && repatch_ctx_mod_served == 0;
	  printf("%s %-46s enter %d exit %d orig %d mod %d seq %d\n", ok ? "ok  " : "FAIL",
	         "dressing counters per-ENTER reset", repatch_ctx_enter_n, repatch_ctx_exit_n,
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
	{ const int ok = repatch_ctx_watch_n == 4;
	  printf("%s %-46s watch %d\n", ok ? "ok  " : "FAIL", "dressing watchlist log-only tanpa rules", repatch_ctx_watch_n);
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
	       'u', 20);   /* v194: user Playable lebih besar, patch Playable asset-base */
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
	/* candidates: H user, Ninja patch, cosinfo user = 3;
	 * com_tu/obj asset-base v171, Playable asset-base v194,
	 * title Ui + tabel Binary/Placement patch excluded,
	 * patch-only FreeCos unavailable, sound skipped, zero
	 * size0 refused, invalid + base-chunk skipped */
	{
		const int ok = repatch_chunk_n == 3;
		printf("%s v194 patch candidates %d (want 3, Ui/action/id/table/asset+Playable excluded, patch-only unavailable, sound/size0 refused)\n",
		       ok ? "ok  " : "FAIL", repatch_chunk_n); fails += !ok;
	}
	check_chunk("v168 sound base entry original (patch sound excluded)",
	            "app0/tpk/Chunk00.tpk", 32, 8, "SSSSSSSS");
	check_chunk("v165 patch ON battle Ninja", "app0/tpk/Chunk00.tpk", 24, 8,
	            "nnnnnnnn");
	check_chunk("v194 user Playable wins, patch Playable base",
	            "app0/tpk/Chunk00.tpk", 64, 20, "uuuuuuuuuuuuuuuuuuuu");
	/* user off: H original (patch Playable asset-base v194,
	 * bukan kandidat), slot tetap max grup user 20 */
	put("patchfs/repatch/010-user.off", "");
	{
		char out[32]; const int n = chunk_read("app0/tpk/Chunk00.tpk",
		                                       64, 20, out);
		const int ok = n == 20 && !memcmp(out, "AAAAAAAAAAAAAAAA\0\0\0\0", 20);
		printf("%s v194 user off H original, patch Playable excluded n=%d\n",
		       ok ? "ok  " : "FAIL", n); fails += !ok;
	}
	/* patch OFF + rescan: kandidat patch nol (identik tanpa
	 * 00-update), Ninja original, H slot user tetap */
	put("patchfs/repatch/00-update.off", "");
	repatch_reload();
	check_chunk("v194 patch OFF title original", "app0/tpk/Chunk00.tpk",
	            16, 8, "TTTTTTTT");
	{
		int patch_cand = 0;
		for (int i = 0; i < repatch_chunk_n; i++)
			if (strstr(repatch_chunk_entries[i].path, "00-update"))
				patch_cand++;
		const int ok = patch_cand == 0 && repatch_chunk_n == 2;
		printf("%s v194 patch OFF rescan: kandidat patch %d total %d (want 0/2, identik tanpa 00-update)\n",
		       ok ? "ok  " : "FAIL", patch_cand, repatch_chunk_n);
		fails += !ok;
	}
	check_chunk("v194 patch OFF battle original", "app0/tpk/Chunk00.tpk",
	            24, 8, "CCCCCCCC");
	/* patch ON lagi + rescan: kandidat patch kembali */
	{
		char p[1024];
		snprintf(p, sizeof p, "%s/repatch/00-update.off", chunk_fs);
		unlink(p);
	}
	repatch_reload();
	check_chunk("v194 patch ON rescan Ninja patch lagi", "app0/tpk/Chunk00.tpk",
	            24, 8, "nnnnnnnn");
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
 * mod-break-off-universal/simulate_delta.py (runtime_patch_harness.c).
 * v192: every character-01 slot (Uniform/FreeCos/Ninja 01[a]_0[0-4]_[HL])
 * is excluded from Break Off completely -- no synthetic slot/slack/retag,
 * winner/original bytes untouched (Miyabi/Ikaruga built-in break-off);
 * other characters keep the v182 behaviour. */
static void delta_test(void) {
	/* direct pattern checks: break_excluded only for id 01, all colours */
	{
		static const struct { const char *path; int costume, shirt_ex, break_ex; } pat[] = {
			{"Model/Costume/Uniform/01_00_H.cat", 1, 1, 0},   /* v195 Hanzo 2 eligible */
			{"Model/Costume/Uniform/01_01_L.cat", 1, 0, 0},
			{"Model/Costume/FreeCos/01_02_H.cat", 1, 0, 0},   /* School Bloomers */
			{"Model/Costume/Ninja/01_04_L.cat", 1, 0, 1},
			{"Model/Costume/Ninja/01a_03_H.cat", 1, 0, 1},
			{"Model/Costume/Uniform/00_00_H.cat", 1, 0, 0},
			{"Model/Costume/FreeCos/02_00_H.cat", 1, 0, 0},
			{"Model/Costume/Uniform/07_00_H.cat", 1, 1, 0},
			{"Model/Costume/Swim/01_00_H.cat", 0, 0, 0},
			{"Model/Playable/pl01_00/pl01_00_H.cat", 0, 0, 0},
		};
		int ok = 1;
		for (size_t i = 0; i < sizeof pat / sizeof pat[0]; i++) {
			int is_h = -1, shirt_ex = -1, break_ex = -1;
			const int got = repatch_rt_costume_path(pat[i].path, &is_h,
			                                        &shirt_ex, &break_ex);
			if (got != pat[i].costume || shirt_ex != pat[i].shirt_ex
			    || break_ex != pat[i].break_ex) ok = 0;
		}
		printf("%s %-46s\n", ok ? "ok  " : "FAIL",
		       "v195 break-excluded Ninja01 only");
		fails += !ok;
	}
	static const struct { const char *name; int index; } names[] = {
		{"Model/Costume/Uniform/00_00_H.cat", 0},   /* break-eligible */
		{"Model/Costume/Uniform/01_00_H.cat", 1},   /* v192 skip-01 */
		{"Model/Costume/Swim/00_00_H.cat", 2},      /* not a delta category */
		{"Model/Costume/Uniform/01_01_L.cat", 3},   /* v192 skip-01 */
		{"Model/Costume/FreeCos/01_02_H.cat", 4},   /* v192 skip-01 */
		{"Model/Costume/Ninja/01_04_L.cat", 5},     /* v192 skip-01 */
		{"Model/Costume/FreeCos/02_00_H.cat", 6},   /* break-eligible */
		{"Model/Costume/Ninja/01a_03_H.cat", 7},    /* v192 skip-01 */
	};
	uint8_t fn[1024] = {0}; const int nn = 8;
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)names[i].index << 16);
		const size_t l = strlen(names[i].name) + 1; memcpy(fn + at, names[i].name, l); at += l;
	}
	putn("deltafs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + 8 * 16] = {0}; wr64(bin + 8, 8);
	for (int i = 0; i < 8; i++) { wr64(bin + 16 + (size_t)i * 16, 16); wr64(bin + 24 + (size_t)i * 16, (uint64_t)(16 * i)); }
	putn("deltafs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	char tpk[128];
	for (int i = 0; i < 8; i++) memset(tpk + 16 * i, 'A' + i, 16);
	putn("deltafs/app0/tpk/Chunk00.tpk", tpk, sizeof tpk);
	put("deltafs/repatch/010-breakoff/mod.json",
	    "{\"name\":\"Break Off\",\"runtime_patch\":{\"kind\":\"break_off\"}}");
	/* plain winners below the Break Off mod on two 01 slots (Miyabi stand-ins) */
	putrep("deltafs/repatch/020-plain/Model/Costume/Uniform/01_00_H.cat", 'm', 16);
	putrep("deltafs/repatch/020-plain/Model/Costume/FreeCos/01_02_H.cat", 'k', 16);
	snprintf(chunk_fs, sizeof chunk_fs, "%s/deltafs", T);
	repatch_reload();
	/* bin table: non-01 costume slots virtual with slack; 01_xx + Swim untouched */
	{
		char hp[1024]; snprintf(hp, sizeof hp, "%s/app0/tpk/Chunk00.bin", chunk_fs);
		int src = -9; const int chunk = repatch_chunk_bin_of_path(chunk_fs, hp, 0, &src);
		uint8_t buf[16 + 8 * 16]; memcpy(buf, bin, sizeof buf);
		repatch_chunk_bin_overlay(chunk_fs, 0, chunk, src, 0, buf, sizeof buf);
		uint64_t sz[8], off[8];
		for (int i = 0; i < 8; i++) {
			memcpy(&sz[i], buf + 16 + (size_t)i * 16, 8);
			memcpy(&off[i], buf + 24 + (size_t)i * 16, 8);
		}
		const int ok = chunk == 0
			&& sz[0] == 16 + 4096 && off[0] >= 128
			&& sz[6] == 16 + 4096
			&& sz[1] == 16 + 4096 && sz[3] == 16 + 4096 && sz[4] == 16 + 4096
			&& sz[2] == 16 && off[2] == 32
			&& sz[5] == 16 && off[5] == 80
			&& sz[7] == 16 && off[7] == 112;   /* v195: Uniform/FreeCos01 slack, Ninja01 untouched */
		printf("%s %-46s sizes %llu/%llu/%llu/%llu offs %llu/%llu/%llu/%llu\n",
		       ok ? "ok  " : "FAIL",
		       "v195 delta slack Hanzo2 eligible Ninja01 untouched",
		       (unsigned long long)sz[0], (unsigned long long)sz[1],
		       (unsigned long long)sz[4], (unsigned long long)sz[6],
		       (unsigned long long)off[0], (unsigned long long)off[1],
		       (unsigned long long)off[4], (unsigned long long)off[6]);
		fails += !ok;
		/* fake CAT cannot retag: original bytes padded, no crash */
		char out[4200];
		int n = chunk_read("app0/tpk/Chunk00.tpk", off[0], 4112, out);
		int ok0 = n == 4112 && !memcmp(out, "AAAAAAAAAAAAAAAA", 16);
		for (int i = 16; i < 4112; i++) if (out[i]) ok0 = 0;
		printf("%s %-46s n %d\n", ok0 ? "ok  " : "FAIL",
		       "v182 break retag fail -> original padded", n);
		fails += !ok0;
		/* v192: 01 winners serve exactly, no retag/padding over them */
		n = chunk_read("app0/tpk/Chunk00.tpk", off[1], 4112, out);
		const int ok1 = n == 4112 && !memcmp(out, "mmmmmmmmmmmmmmmm", 16);
		printf("%s %-46s n %d\n", ok1 ? "ok  " : "FAIL",
		       "v195 Hanzo2 plain winner retag-attempt padded", n);
		fails += !ok1;
		n = chunk_read("app0/tpk/Chunk00.tpk", off[4], 4112, out);
		const int ok4 = n == 4112 && !memcmp(out, "kkkkkkkkkkkkkkkk", 16);
		printf("%s %-46s n %d\n", ok4 ? "ok  " : "FAIL",
		       "v195 Bloomers plain winner padded", n);
		fails += !ok4;
		n = chunk_read("app0/tpk/Chunk00.tpk", off[3], 4112, out);
		const int ok3 = n == 4112 && !memcmp(out, "DDDDDDDDDDDDDDDD", 16);
		printf("%s %-46s n %d\n", ok3 ? "ok  " : "FAIL",
		       "v195 Hanzo2 colour01 original padded", n);
		fails += !ok3;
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


/* v194: slot grup max+slack, deklarasi first-ON, cakupan
 * Break Off 974/30, botak Playable/Acc asset-base, patch OFF
 * identik tanpa 00-update, log skip file>slot sekali. */
static void v194_fixture(const char *fs, const char *const *names,
                         const uint64_t *sizes, int nn, char fill) {
	char rel[512];
	uint8_t *fn = calloc(1, 8 + (size_t)nn * 8 + (size_t)nn * 64);
	wr32(fn + 4, (uint32_t)nn);
	size_t at = 8 + (size_t)nn * 8;
	for (int i = 0; i < nn; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)i << 16);
		const size_t l = strlen(names[i]) + 1;
		memcpy(fn + at, names[i], l); at += l;
	}
	snprintf(rel, sizeof rel, "%s/app0/Fnames/filename.bin", fs);
	putn(rel, fn, at); free(fn);
	uint8_t *bin = calloc(1, 16 + (size_t)nn * 16);
	wr64(bin + 8, (uint64_t)nn);
	uint64_t off = 0;
	for (int i = 0; i < nn; i++) {
		wr64(bin + 16 + (size_t)i * 16, sizes[i]);
		wr64(bin + 24 + (size_t)i * 16, off);
		off += sizes[i];
	}
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.bin", fs);
	putn(rel, bin, 16 + (size_t)nn * 16); free(bin);
	char *tpk = malloc(off ? off : 1);
	for (int i = 0, o = 0; i < nn; i++) {
		memset(tpk + o, fill + i, (size_t)sizes[i]); o += (int)sizes[i];
	}
	snprintf(rel, sizeof rel, "%s/app0/tpk/Chunk00.tpk", fs);
	putn(rel, tpk, off); free(tpk);
}
static void v194_test(void) {
	/* pilihan deklarasi murni (kaos + Break Off sama): first
	 * ON, semua OFF = pertama, kosong = -1; posisi kaos =
	 * indeks mod terpilih */
	{
		const int on1[] = {0, 0, 1, 1}, decl[] = {1, 2, 3};
		const int on2[] = {0, 0, 0, 0};
		const int on3[] = {0, 1, 0, 1};
		const int ok = repatch_rt_choose_decl(on1, decl, 3) == 2 &&
		               repatch_rt_choose_decl(on2, decl, 3) == 1 &&
		               repatch_rt_choose_decl(on3, decl, 3) == 1 &&
		               repatch_rt_choose_decl(on1, decl, 0) == -1;
		printf("%s %-46s\n", ok ? "ok  " : "FAIL",
		       "v194 deklarasi first-ON / all-OFF pertama / kosong");
		fails += !ok;
	}
	/* slot: top OFF kecil, lower ON besar (kasus kaos OFF di
	 * atas Miyabi ON) + dinamis tumbuh >slot log sekali */
	{
		const char *names[] = {"Model/Costume/Uniform/02_00_H.cat",
		                       "Binary/Mission/arcade.bin"};
		const uint64_t sizes[] = {16, 8};
		v194_fixture("slotfs", names, sizes, 2, 'A');
		putrep("slotfs/repatch/010-top-off/Model/Costume/Uniform/02_00_H.cat", 't', 8);
		put("slotfs/repatch/010-top-off.off", "");
		putrep("slotfs/repatch/020-lower/Model/Costume/Uniform/02_00_H.cat", 'M', 24);
		snprintf(chunk_fs, sizeof chunk_fs, "%s/slotfs", T);
		repatch_reload();
		check_chunk("v194 slot max grup: lower ON besar serve utuh",
		            "app0/tpk/Chunk00.tpk", 64, 24,
		            "MMMMMMMMMMMMMMMMMMMMMMMM");
		{ char p[1024];
		  snprintf(p, sizeof p, "%s/repatch/010-top-off.off", chunk_fs);
		  unlink(p); }
		check_chunk("v194 top ON lagi: file kecil pad slot grup",
		            "app0/tpk/Chunk00.tpk", 64, 8, "tttttttt");
		putrep("slotfs/repatch/005-freebattle/Binary/Mission/arcade.bin", 'X', 32);
		check_chunk("v194 dinamis >slot: original, tidak terpotong",
		            "app0/tpk/Chunk00.tpk", 16, 8, "BBBBBBBB");
		int logged = -1;
		for (int i = 0; i < repatch_chunk_n; i++)
			if (repatch_chunk_entries[i].dynamic)
				logged = repatch_chunk_entries[i].slot_skip_logged;
		check_chunk("v194 dinamis >slot lagi: original lagi",
		            "app0/tpk/Chunk00.tpk", 16, 8, "BBBBBBBB");
		int logged2 = -1;
		for (int i = 0; i < repatch_chunk_n; i++)
			if (repatch_chunk_entries[i].dynamic)
				logged2 = repatch_chunk_entries[i].slot_skip_logged;
		const int ok = logged == 1 && logged2 == 1;
		printf("%s %-46s logged %d/%d\n", ok ? "ok  " : "FAIL",
		       "v194 log skip file>slot sekali per entry", logged, logged2);
		fails += !ok;
	}
	/* deklarasi Break Off first-ON integrasi */
	{
		const char *names[] = {"Model/Costume/Uniform/02_00_H.cat",
		                       "Model/Costume/Uniform/03_00_H.cat"};
		const uint64_t sizes[] = {16, 16};
		v194_fixture("declfs", names, sizes, 2, 'A');
		put("declfs/repatch/010-break-off/mod.json",
		    "{\"runtime_patch\":{\"kind\":\"break_off\"}}");
		put("declfs/repatch/010-break-off.off", "");
		put("declfs/repatch/020-break-on/mod.json",
		    "{\"runtime_patch\":{\"kind\":\"break_off\"}}");
		snprintf(chunk_fs, sizeof chunk_fs, "%s/declfs", T);
		repatch_reload();
		{ static char o[8192]; chunk_read("app0/tpk/Chunk00.tpk", 0, 16, o); }
		/* urutan mod: 005-synth,010,020 */
		int ok = repatch_rt_break_mod == 2;
		printf("%s %-46s break_mod %d\n", ok ? "ok  " : "FAIL",
		       "v194 Break Off deklarasi pertama ON dipilih",
		       repatch_rt_break_mod);
		fails += !ok;
		put("declfs/repatch/020-break-on.off", "");
		repatch_reload();
		{ static char o[8192]; chunk_read("app0/tpk/Chunk00.tpk", 0, 16, o); }
		ok = repatch_rt_break_mod == 1;
		printf("%s %-46s break_mod %d\n", ok ? "ok  " : "FAIL",
		       "v194 Break Off semua OFF fallback deklarasi pertama",
		       repatch_rt_break_mod);
		fails += !ok;
		{ char p[1024];
		  snprintf(p, sizeof p, "%s/repatch/010-break-off.off", chunk_fs);
		  unlink(p); }
		repatch_reload();
		{ static char o[8192]; chunk_read("app0/tpk/Chunk00.tpk", 0, 16, o); }
		ok = repatch_rt_break_mod == 1;
		printf("%s %-46s break_mod %d\n", ok ? "ok  " : "FAIL",
		       "v194 Break Off pertama ON menang atas bawah OFF",
		       repatch_rt_break_mod);
		fails += !ok;
	}
	/* cakupan otomatis semua slot pola base: 974 eligible +
	 * 30 skip01 (sim data base asli: Uniform234+FreeCos370+
	 * Ninja370 eligible, 01_xx present 30) */
	{
		static char cov_names[1004][64];
		const char *ptrs[1004];
		uint64_t sizes[1004];
		int nn = 0;
		const char *cats[] = {"Uniform", "FreeCos", "Ninja"};
		for (int c = 0; c < 3; c++)
			for (int col = 0; col < 5; col++)
				for (int hl = 0; hl < 2; hl++) {
					snprintf(cov_names[nn], 64,
					         "Model/Costume/%s/01_0%d_%c.cat",
					         cats[c], col, hl ? 'L' : 'H');
					ptrs[nn] = cov_names[nn]; sizes[nn] = 16; nn++;
				}
		for (int id = 2; id <= 33; id++)
			for (int c = 0; c < 3; c++)
				for (int col = 0; col < 5; col++)
					for (int hl = 0; hl < 2; hl++) {
						snprintf(cov_names[nn], 64,
						         "Model/Costume/%s/%02d_0%d_%c.cat",
						         cats[c], id, col, hl ? 'L' : 'H');
						ptrs[nn] = cov_names[nn]; sizes[nn] = 16; nn++;
					}
		for (int col = 0; col < 5; col++)
			for (int hl = 0; hl < 2; hl++) {
				snprintf(cov_names[nn], 64,
				         "Model/Costume/Uniform/34a_0%d_%c.cat",
				         col, hl ? 'L' : 'H');
				ptrs[nn] = cov_names[nn]; sizes[nn] = 16; nn++;
			}
		for (int col = 0; col < 2; col++)
			for (int hl = 0; hl < 2; hl++) {
				snprintf(cov_names[nn], 64,
				         "Model/Costume/FreeCos/34a_0%d_%c.cat",
				         col, hl ? 'L' : 'H');
				ptrs[nn] = cov_names[nn]; sizes[nn] = 16; nn++;
			}
		v194_fixture("covfs", ptrs, sizes, nn, 'A');
		put("covfs/repatch/010-breakoff/mod.json",
		    "{\"runtime_patch\":{\"kind\":\"break_off\"}}");
		snprintf(chunk_fs, sizeof chunk_fs, "%s/covfs", T);
		repatch_reload();
		check_chunk("v195 Ninja01 original exact tanpa slack",
		            "app0/tpk/Chunk00.tpk", 320, 16, "UUUUUUUUUUUUUUUU");
		int delta = 0, elig = 0, delta01 = 0, shirt = 0;
		for (int i = 0; i < repatch_chunk_n; i++) {
			RepatchChunkEntry *e = &repatch_chunk_entries[i];
			if (!e->delta_synth) continue;
			delta++; elig += e->break_eligible; shirt += e->shirt_eligible;
			if (strstr(e->internal, "/01_") || strstr(e->internal, "/01a_"))
				delta01++;
		}
		const int ok = nn == 1004 && delta == 994 && elig == 994 &&
		               delta01 == 20 && shirt == 0 && nn - elig == 10;
		printf("%s %-46s pola %d delta %d eligible %d skip01 %d delta01 %d\n",
		       ok ? "ok  " : "FAIL",
		       "v195 cakupan Break Off semua slot 994/10",
		       nn, delta, elig, nn - elig, delta01);
		fails += !ok;
	}
	/* botak: Playable/Acc patch asset-base, user menang,
	 * patch OFF identik tanpa 00-update, ON rescan */
	{
		const char *names[] = {"Model/Playable/pl01_00/pl01_00_H.cat",
		                       "Model/Acc/acc00.cat",
		                       "Model/Costume/Ninja/02_00_H.cat"};
		const uint64_t sizes[] = {16, 16, 8};
		v194_fixture("baldfs", names, sizes, 3, 'A');
		uint8_t pfn[1024] = {0}; wr32(pfn + 4, 3);
		size_t at = 8 + 3 * 8;
		for (int i = 0; i < 3; i++) {
			wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(pfn + 12 + (size_t)i * 8, (uint32_t)i << 16 | 26u << 8);
			const size_t l = strlen(names[i]) + 1;
			memcpy(pfn + at, names[i], l); at += l;
		}
		putn("baldfs/repatch/00-update/Fnames/filename.bin", pfn, at);
		uint8_t pbin[16 + 3 * 16] = {0}; wr64(pbin + 8, 3);
		wr64(pbin + 16, 20); wr64(pbin + 24, 0);
		wr64(pbin + 32, 20); wr64(pbin + 40, 20);
		wr64(pbin + 48, 8); wr64(pbin + 56, 40);
		putn("baldfs/repatch/00-update/tpk/Chunk26.bin", pbin, sizeof pbin);
		char ptpk[48]; memset(ptpk, 'P', 20); memset(ptpk + 20, 'Q', 20);
		memset(ptpk + 40, 'n', 8);
		putn("baldfs/repatch/00-update/tpk/Chunk26.tpk", ptpk, sizeof ptpk);
		putrep("baldfs/repatch/00-update/Model/Playable/pl01_00/pl01_00_H.cat", 'P', 20);
		putrep("baldfs/repatch/00-update/Model/Acc/acc00.cat", 'Q', 20);
		putrep("baldfs/repatch/030-user/Model/Acc/acc00.cat", 'u', 16);
		snprintf(chunk_fs, sizeof chunk_fs, "%s/baldfs", T);
		repatch_reload();
		check_chunk("v194 botak Playable patch asset-base original",
		            "app0/tpk/Chunk00.tpk", 0, 16, "AAAAAAAAAAAAAAAA");
		check_chunk("v194 botak Acc user menang atas patch",
		            "app0/tpk/Chunk00.tpk", 16, 16, "uuuuuuuuuuuuuuuu");
		check_chunk("v194 patch Ninja tetap overlay",
		            "app0/tpk/Chunk00.tpk", 32, 8, "nnnnnnnn");
		{ char buf[1024];
		  snprintf(buf, sizeof buf, "%s/app0/Model/Playable/pl01_00/pl01_00_H.cat", chunk_fs);
		  const int ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
		  printf("%s %-46s\n", ok ? "ok  " : "FAIL",
		         "v194 botak Playable loose patch tidak whole-file");
		  fails += !ok; }
		put("baldfs/repatch/00-update.off", "");
		repatch_reload();
		check_chunk("v194 patch OFF Ninja original",
		            "app0/tpk/Chunk00.tpk", 32, 8, "CCCCCCCC");
		{
			int patch_cand = 0;
			for (int i = 0; i < repatch_chunk_n; i++)
				if (strstr(repatch_chunk_entries[i].path, "00-update"))
					patch_cand++;
			const int ok = patch_cand == 0 && repatch_chunk_n == 1;
			printf("%s %-46s kandidat patch %d total %d\n",
			       ok ? "ok  " : "FAIL",
			       "v194 patch OFF identik tanpa 00-update",
			       patch_cand, repatch_chunk_n);
			fails += !ok;
		}
		{ char p[1024];
		  snprintf(p, sizeof p, "%s/repatch/00-update.off", chunk_fs);
		  unlink(p); }
		repatch_reload();
		check_chunk("v194 patch ON rescan Ninja patch kembali",
		            "app0/tpk/Chunk00.tpk", 32, 8, "nnnnnnnn");
	}
	/* aksesori DLC fill: Model/Acc/ patch hanya lewat
	 * asset-base bila descriptor base size0 + toggle DLC ON;
	 * slot present tetap base, OFF fresh nol kandidat Acc */
	{
		const char *names[] = {"Model/Acc/acce_head16_00.cat",
		                       "Model/Acc/acce_head31_00.cat",
		                       "Model/Costume/Ninja/02_00_H.cat"};
		const uint64_t sizes[] = {16, 0, 8};
		v194_fixture("accfs", names, sizes, 3, 'A');
		uint8_t pfn[1024] = {0}; wr32(pfn + 4, 3);
		size_t at = 8 + 3 * 8;
		for (int i = 0; i < 3; i++) {
			wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(pfn + 12 + (size_t)i * 8,
			     (uint32_t)i << 16 | 26u << 8);
			const size_t l = strlen(names[i]) + 1;
			memcpy(pfn + at, names[i], l); at += l;
		}
		putn("accfs/repatch/00-update/Fnames/filename.bin", pfn, at);
		uint8_t pbin[16 + 3 * 16] = {0}; wr64(pbin + 8, 3);
		wr64(pbin + 16, 20); wr64(pbin + 24, 0);
		wr64(pbin + 32, 20); wr64(pbin + 40, 20);
		wr64(pbin + 48, 8); wr64(pbin + 56, 40);
		putn("accfs/repatch/00-update/tpk/Chunk26.bin", pbin, sizeof pbin);
		char ptpk[48]; memset(ptpk, 'Q', 20); memset(ptpk + 20, 'P', 20);
		memset(ptpk + 40, 'n', 8);
		putn("accfs/repatch/00-update/tpk/Chunk26.tpk", ptpk, sizeof ptpk);
		snprintf(chunk_fs, sizeof chunk_fs, "%s/accfs", T);
		test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
		repatch_reload();
		int fill_off = 0, present_off = 0;
		for (int i = 0; i < repatch_chunk_n; i++) {
			if (strstr(repatch_chunk_entries[i].internal, "acce_head31") &&
			    strstr(repatch_chunk_entries[i].path, "00-update"))
				fill_off++;
			if (strstr(repatch_chunk_entries[i].internal, "acce_head16") &&
			    strstr(repatch_chunk_entries[i].path, "00-update"))
				present_off++;
		}
		test_dlc_patch_costume = 1;
		repatch_reload();
		{ char buf[1024];
		  snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
		  repatch_apply(buf, sizeof buf, chunk_fs, 0); }
		int fill_on = 0, present_on = 0;
		for (int i = 0; i < repatch_chunk_n; i++) {
			if (strstr(repatch_chunk_entries[i].internal, "acce_head31") &&
			    strstr(repatch_chunk_entries[i].path, "00-update"))
				fill_on++;
			if (strstr(repatch_chunk_entries[i].internal, "acce_head16") &&
			    strstr(repatch_chunk_entries[i].path, "00-update"))
				present_on++;
		}
		test_dlc_patch_costume = 0;
		const int ok = fill_off == 0 && present_off == 0 &&
		               fill_on == 1 && present_on == 0;
		printf("%s %-46s fill OFF/ON %d/%d present OFF/ON %d/%d\n",
		       ok ? "ok  " : "FAIL",
		       "acc-fill size0 ON saja, present asset-base",
		       fill_off, fill_on, present_off, present_on);
		fails += !ok;
	}
}

/* Update/patch belum terpasang (vc227 polosan): toggle
 * tersimpan ON tidak boleh menghidupkan jalur DLC/patch
 * sama sekali -- present Chunk06-21, stagec, roster, EVD
 * alias semua lewat gate ini. Folder kosong/setengah impor
 * juga bukan patch terpasang. Update lengkap = ON seperti
 * sebelumnya; kill switch tetap menang. */
static void update_absent_gate_test(void) {
	char fs[600];
	snprintf(fs, sizeof fs, "%s/noupdfs", T);
	test_dlc_patch_costume = 1;
	unsetenv("RECOMP_DLC_PATCH_COSTUME");
	int ok = repatch_dlc_toggle_raw(fs) == 1 &&
	         repatch_update_data_installed(fs) == 0 &&
	         repatch_dlc_stagea_enabled(fs) == 0 &&
	         repatch_dlc_toggle_enabled(fs) == 0;
	/* folder 00-update kosong: belum terpasang */
	put("noupdfs/repatch/00-update/.keep", "x");
	ok = ok && repatch_update_data_installed(fs) == 0 &&
	     repatch_dlc_stagea_enabled(fs) == 0;
	/* filename saja tanpa pasangan chunk: setengah impor */
	putrep("noupdfs/repatch/00-update/Fnames/filename.bin", 'f', 16);
	ok = ok && repatch_update_data_installed(fs) == 0 &&
	     repatch_dlc_stagea_enabled(fs) == 0;
	/* Chunk22.bin saja tanpa .tpk: tetap belum lengkap */
	putrep("noupdfs/repatch/00-update/tpk/Chunk22.bin", 'b', 16);
	ok = ok && repatch_update_data_installed(fs) == 0 &&
	     repatch_dlc_stagea_enabled(fs) == 0;
	/* pasangan lengkap: update terpasang, gate ON */
	putrep("noupdfs/repatch/00-update/tpk/Chunk22.tpk", 't', 16);
	ok = ok && repatch_update_data_installed(fs) == 1 &&
	     repatch_dlc_stagea_enabled(fs) == 1 &&
	     repatch_dlc_toggle_enabled(fs) == 1;
	/* kill switch 00-update.off tetap menang atas data ada */
	put("noupdfs/repatch/00-update.off", "");
	ok = ok && repatch_dlc_stagea_enabled(fs) == 0;
	/* toggle OFF + update terpasang: tetap OFF persis */
	{ char cmd[800];
	  snprintf(cmd, sizeof cmd, "rm %s/repatch/00-update.off", fs);
	  if (system(cmd)) {} }
	test_dlc_patch_costume = 0;
	ok = ok && repatch_update_data_installed(fs) == 1 &&
	     repatch_dlc_stagea_enabled(fs) == 0;
	printf("%s %-46s absen/kosong/setengah=OFF lengkap=ON killswitch/OFF=OFF\n",
	       ok ? "ok  " : "FAIL",
	       "update-absent gate toggle ON base-only");
	fails += !ok;
}

/* DLC tahap A: toggle default OFF=v188; ON hanya allowlist
 * FreeCos/Swim/Bura/canbadge/hr85-94 patch-only CAT valid +
 * pasangan H/L; sound/action/Ui/Binary/cosinfo base, karakter
 * ekstra ditunda, kill switch .off, filename mod pengguna menang. */
static void dlc_stagea_test(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/dlcfs", T);
	static const struct { const char *name; int chunk, index; } base[] = {
		{"Model/Playable/pl01_00/pl01_00_H.cat", 0, 0},
		{"Ui/title.cat", 0, 1},
		{"Model/Costume/FreeCos/70_00_H.cat", 16, 371},  /* Chunk16 absen */
		{"Model/Costume/FreeCos/70_00_L.cat", 16, 372},
	};
	uint8_t fn[1024] = {0};
	wr32(fn, 0x60001); wr32(fn + 4, 4);
	size_t at = 8 + 4 * 8;
	for (int i = 0; i < 4; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8,
		     (uint32_t)base[i].index << 16 | (uint32_t)base[i].chunk << 8);
		const size_t l = strlen(base[i].name) + 1;
		memcpy(fn + at, base[i].name, l); at += l;
	}
	putn("dlcfs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + 2 * 16] = {0}; wr64(bin + 8, 2);
	wr64(bin + 16, 16); wr64(bin + 24, 0);
	wr64(bin + 32, 8); wr64(bin + 40, 16);
	putn("dlcfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	putrep("dlcfs/app0/tpk/Chunk00.tpk", 'A', 24);
	static const char *pat[] = {
		"Model/Costume/FreeCos/70_00_H.cat",   /* 0 valid */
		"Model/Costume/FreeCos/70_00_L.cat",   /* 1 valid */
		"Model/Costume/Swim/00_20_H.cat",      /* 2 valid */
		"Model/Costume/Swim/00_20_L.cat",      /* 3 valid */
		"Model/Costume/Bura/00_20_H.cat",      /* 4 unpaired */
		"Model/Acc/canbadge00_00.cat",         /* 5 valid tunggal */
		"Model/Playable/hr85/hr85_H.cat",      /* 6 valid, pasangan rusak */
		"Model/Playable/hr85/hr85_L.cat",      /* 7 CAT rusak */
		"Model/Playable/hr86/hr86_H.cat",      /* 8 valid */
		"Model/Playable/hr86/hr86_L.cat",      /* 9 valid */
		"sound/pl01.acb",                      /* 10 sound base */
		"Binary/Param/Player/cosinfo.bin",     /* 11 table base */
		"Ui/common.cat",                       /* 12 Ui base */
		"Model/Playable/pl31_00/pl31_00_H.cat",/* 13 karakter ekstra tunda */
		"Model/Costume/FreeCos/71_00_H.cat",   /* 14 CAT rusak */
		"Model/Costume/FreeCos/71_00_L.cat",   /* 15 pasangan rusak */
		"Binary/Action/pl19_anim.bin",         /* 16 action base */
	};
	const int pn = 17;
	uint8_t pfn[4096] = {0};
	wr32(pfn, 0x150001); wr32(pfn + 4, (uint32_t)pn);
	at = 8 + (size_t)pn * 8;
	for (int i = 0; i < pn; i++) {
		wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(pfn + 12 + (size_t)i * 8,
		     (uint32_t)i << 16 | (uint32_t)26 << 8 | 0xff);
		const size_t l = strlen(pat[i]) + 1;
		memcpy(pfn + at, pat[i], l); at += l;
	}
	putn("dlcfs/repatch/00-update/Fnames/filename.bin", pfn, at);
	uint8_t pbin[16 + 17 * 16] = {0}; wr64(pbin + 8, 17);
	for (int i = 0; i < pn; i++) {
		wr64(pbin + 16 + (size_t)i * 16, 128);
		wr64(pbin + 24 + (size_t)i * 16, (uint64_t)i * 128);
	}
	putn("dlcfs/repatch/00-update/tpk/Chunk26.bin", pbin, sizeof pbin);
	static uint8_t ptpk[17 * 128];
	for (int i = 0; i < pn; i++) {
		uint8_t *c = ptpk + (size_t)i * 128;
		if (i == 7 || i == 14) continue;   /* CAT rusak: nol semua */
		wr32(c, 0); wr32(c + 4, 1); wr32(c + 8, 0);
		wr32(c + 12, 64); wr32(c + 16, 0);
		wr32(c + 20, 64); wr32(c + 24, 64);
		memset(c + 64, 'a' + i, 64);
	}
	putn("dlcfs/repatch/00-update/tpk/Chunk26.tpk", ptpk, sizeof ptpk);
	putrep("dlcfs/repatch/00-update/tpk/Chunk27.tpk", 'q', 128);
	put("dlcfs/repatch/010-sweater/mod.json",
	    "{\"name\":\"Sweater\",\"version\":\"0.7\"}");
	putrep("dlcfs/repatch/010-sweater/Model/Costume/Uniform/07_00_H.cat", 's', 64);

	char buf[1024];
	/* OFF default: filename + Chunk patch base persis v188 */
	test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	int ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	         strstr(buf, "/app0/Fnames/filename.bin") &&
	         !repatch_dlc_merged_ok;
	snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk26.tpk", chunk_fs);
	ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
	printf("%s dlc-stagea OFF default: filename/Chunk26 base, nol registrasi\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;

	/* ON via setting: filename gabungan 4 base (2 FreeCos70
	 * replace Chunk16->slot guest 6 hasil remap chunk patch
	 * 26 v197) + 5 append tahap A = 9, kept 7 */
	test_dlc_patch_costume = 1;
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     strstr(buf, ".dlc-stagea-filename.bin") && repatch_dlc_merged_ok;
	{
		size_t mlen; uint8_t *m = repatch_read_file(buf, 1u << 20, &mlen);
		ok = ok && m && repatch_rd32(m) == 0x60001 &&
		     repatch_rd32(m + 4) == 9;
		static const char *want[] = {
			"Model/Playable/pl01_00/pl01_00_H.cat", "Ui/title.cat",
			"Model/Costume/FreeCos/70_00_H.cat",
			"Model/Costume/FreeCos/70_00_L.cat",
			"Model/Costume/Swim/00_20_H.cat",
			"Model/Costume/Swim/00_20_L.cat",
			"Model/Acc/canbadge00_00.cat",
			"Model/Playable/hr86/hr86_H.cat",
			"Model/Playable/hr86/hr86_L.cat",
		};
		static const char *deny[] = {
			"Bura", "hr85", "sound/", "cosinfo", "Ui/common",
			"pl31", "71_00", "Binary/Action",
		};
		if (m) {
			for (size_t i = 0; i < sizeof want / sizeof *want; i++)
				ok = ok && memmem(m, mlen, want[i], strlen(want[i]));
			for (size_t i = 0; i < sizeof deny / sizeof *deny; i++)
				ok = ok && !memmem(m, mlen, deny[i], strlen(deny[i]));
			/* entri tahap A: index/flag patch utuh, chunk
			 * di-remap slot guest 6 (tabel path base <=21) */
			int found = 0;
			for (uint32_t i = 0; i < repatch_rd32(m + 4); i++) {
				const uint32_t noff = repatch_rd32(m + 8 + (size_t)i * 8);
				const uint32_t val = repatch_rd32(m + 12 + (size_t)i * 8);
				if (!strcmp((char *)m + noff,
				            "Model/Costume/FreeCos/70_00_H.cat"))
					found = val == (0u << 16 | 6u << 8 | 0xff);
			}
			ok = ok && found;
		}
		free(m);
	}
	printf("%s dlc-stagea ON: filename gabungan 9 (FreeCos/Swim/canbadge/hr86), skip unpaired/CAT-rusak/sound/cosinfo/Ui/action/pl31\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* v197: guest meminta slot remap Chunk06 bin/tpk,
	 * diserve whole-file dari chunk patch 26; slot guest
	 * tak terpetakan + chunk patch lain tidak */
	snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk06.tpk", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     strstr(buf, "00-update/tpk/Chunk26.tpk");
	snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk06.bin", chunk_fs);
	ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     strstr(buf, "00-update/tpk/Chunk26.bin");
	snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk07.tpk", chunk_fs);
	ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
	snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk27.tpk", chunk_fs);
	ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
	ok = ok && repatch_dlc_guest_chunk_patch(chunk_fs, 6) == 26 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 7) == -1 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 8) == -1 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 16) == -1;
	printf("%s dlc-stagea ON: remap Chunk06<-26 bin/tpk whole-file, slot lain tidak\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* v194 DLC kostum patch-only ikut retag Break Off:
	 * FreeCos70 H/L kandidat delta di chunk patch, slot
	 * original+4KiB virtual, serve original patch padded
	 * (retag CAT fixture gagal aman); hr/canbadge/Swim
	 * tidak dapat kandidat delta */
	put("dlcfs/repatch/020-breakoff/mod.json",
	    "{\"runtime_patch\":{\"kind\":\"break_off\"}}");
	repatch_reload();
	{ static char o[8192]; chunk_read("app0/tpk/Chunk00.tpk", 0, 16, o); }
	{
		int dlc_delta = 0, bad_delta = 0;
		uint64_t voff = 0, vsize = 0;
		for (int i = 0; i < repatch_chunk_n; i++) {
			RepatchChunkEntry *e = &repatch_chunk_entries[i];
			if (!e->delta_synth || e->chunk != 26) continue;
			if (strstr(e->internal, "FreeCos/70_")) {
				dlc_delta++;
				if (strstr(e->internal, "_H.cat")) {
					voff = e->off; vsize = e->size;
				}
			} else bad_delta++;
		}
		char *out = malloc(8192);
		const int n = chunk_read("repatch/00-update/tpk/Chunk26.tpk",
		                         voff, 128, out);
		int diff = 0;
		for (int i = 0; i < 128; i++) diff += out[i] != (char)ptpk[i];
		const int ok = dlc_delta == 2 && bad_delta == 0 &&
		               vsize == 128 + 4096 && n == 128 &&
		               !memcmp(out, ptpk, 28);
		printf("%s %-46s delta %d bad %d slot %llu n %d diff %d\n",
		       ok ? "ok  " : "FAIL",
		       "v194 DLC FreeCos patch-only retag slot+serve",
		       dlc_delta, bad_delta, (unsigned long long)vsize, n, diff);
		free(out); fails += !ok;
	}
	/* DLC OFF: kandidat retag DLC nol */
	test_dlc_patch_costume = 0; repatch_reload();
	{ static char o[8192]; chunk_read("app0/tpk/Chunk00.tpk", 0, 16, o); }
	{
		int dlc_delta = 0;
		for (int i = 0; i < repatch_chunk_n; i++)
			if (repatch_chunk_entries[i].delta_synth &&
			    repatch_chunk_entries[i].chunk == 26) dlc_delta++;
		const int ok = dlc_delta == 0;
		printf("%s %-46s delta %d\n", ok ? "ok  " : "FAIL",
		       "v194 DLC OFF retag DLC nol", dlc_delta);
		fails += !ok;
	}
	test_dlc_patch_costume = 1; repatch_reload();
	/* kill switch .off menang walau setting ON */
	put("dlcfs/repatch/dlc-patch-costume.off", "");
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     strstr(buf, "/app0/Fnames/filename.bin");
	snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk06.tpk", chunk_fs);
	ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 6) == -1;
	printf("%s dlc-stagea kill switch .off: base persis walau toggle ON\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{
		char p[1024];
		snprintf(p, sizeof p, "%s/repatch/dlc-patch-costume.off", chunk_fs);
		unlink(p);
	}
	/* env=0 menang atas setting ON */
	setenv("RECOMP_DLC_PATCH_COSTUME", "0", 1);
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0;
	unsetenv("RECOMP_DLC_PATCH_COSTUME");
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     strstr(buf, ".dlc-stagea-filename.bin");
	printf("%s dlc-stagea env=0 menang, env lepas kembali gabungan\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* filename mod pengguna menang, registrasi batal */
	put("dlcfs/repatch/010-sweater/Fnames/filename.bin", "USERFN!!");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     strstr(buf, "010-sweater/Fnames/filename.bin") &&
	     !repatch_dlc_merged_ok;
	printf("%s dlc-stagea filename mod pengguna menang, registrasi batal\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{
		char p[1024];
		snprintf(p, sizeof p, "%s/repatch/010-sweater/Fnames/filename.bin",
		         chunk_fs);
		unlink(p);
	}
	test_dlc_patch_costume = 0;
	repatch_reload();
}

/* DLC tahap B: cosinfo master + accoffset + nama JP.cat + EVD
 * sempit. OFF=v190 (nol kandidat tahap B, EVD not installed);
 * ON master slot terdaftar saja (slot80 di-nol-kan), nama NU
 * diisi patch, terjemahan ID tidak ditimpa, EVD hanya grup
 * CFR/CUW/XHR/ABO/AEX berlisensi. */
static size_t build_jp(uint8_t *out, const char *n214, const char *n236,
                       const char *n334, const char *n2124,
                       const char *n100) {
	/* 3 section, align64; sec0/sec1 dummy, sec2 nama */
	static const uint32_t ids[5] = {100, 214, 236, 334, 2124};
	const char *strs[5] = {n100, n214, n236, n334, n2124};
	uint8_t sec[3][1024]; size_t ssz[3];
	for (int s = 0; s < 3; s++) {
		memset(sec[s], 0, sizeof sec[s]);
		if (s < 2) {
			wr32(sec[s] + 8, 12);
			wr32(sec[s] + 4, 1);
			memcpy(sec[s] + 12, s ? "S1" : "S0", 3);
			ssz[s] = 15;
		} else {
			size_t at = 5 * 12;
			for (int i = 0; i < 5; i++) {
				wr32(sec[s] + (size_t)i * 12 + 4, ids[i]);
				wr32(sec[s] + (size_t)i * 12 + 8, (uint32_t)at);
				memcpy(sec[s] + at, strs[i], strlen(strs[i]) + 1);
				at += strlen(strs[i]) + 1;
			}
			ssz[s] = at;
		}
	}
	memset(out, 0, 8192);
	wr32(out, 1); wr32(out + 4, 1); wr32(out + 12, 64);
	wr32(out + 24, 3);
	size_t payload = 64;   /* align64(20+3*8) */
	size_t offs[3];
	for (int s = 0; s < 3; s++) {
		offs[s] = payload;
		memcpy(out + 64 + payload, sec[s], ssz[s]);
		payload = (payload + ssz[s] + 63) / 64 * 64;
	}
	wr32(out + 16, (uint32_t)payload);
	wr32(out + 64 + 4, 3); wr32(out + 64 + 12, 64);
	for (int s = 0; s < 3; s++) {
		wr32(out + 64 + 20 + (size_t)s * 4, (uint32_t)offs[s]);
		wr32(out + 64 + 20 + 12 + (size_t)s * 4, (uint32_t)ssz[s]);
	}
	return 64 + payload;
}
static void dlc_stageb_test(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/stagebfs", T);
	/* base: cosinfo/accoffset/JP di Chunk00, FreeCos71/94 Chunk16 absen */
	static uint8_t cos_base[16 + 35 * 56 + 145 * 8];
	static uint8_t cos_patch[16 + 35 * 56 + 173 * 8];
	memset(cos_base, 0, sizeof cos_base);
	wr32(cos_base, 1); wr32(cos_base + 8, 35); wr32(cos_base + 12, 145);
	wr32(cos_base + 16 + 35 * 56 + 144 * 8, 4);
	wr32(cos_base + 16 + 35 * 56 + 144 * 8 + 4, 0x10001);
	memcpy(cos_patch, cos_base, sizeof cos_base);
	wr32(cos_patch + 12, 173);
	wr32(cos_patch + 16 + 35 * 56 + 145 * 8, 4);       /* slot71 */
	wr32(cos_patch + 16 + 35 * 56 + 145 * 8 + 4, 0x10001);
	wr32(cos_patch + 16 + 35 * 56 + 154 * 8, 4);       /* slot80: nol */
	wr32(cos_patch + 16 + 35 * 56 + 154 * 8 + 4, 0x10001);
	wr32(cos_patch + 16 + 35 * 56 + 168 * 8, 4);       /* slot94 */
	wr32(cos_patch + 16 + 35 * 56 + 168 * 8 + 4, 1);
	static uint8_t acc_base[8 + 201 * 48], acc_patch[8 + 301 * 48];
	memset(acc_base, 0, sizeof acc_base); wr32(acc_base, 200);
	memset(acc_patch, 0, sizeof acc_patch); wr32(acc_patch, 300);
	for (int i = 0; i < 300; i++) acc_patch[8 + (size_t)i * 48] = (uint8_t)i;
	static uint8_t jp_base[8192], jp_id[8192], jp_patch[8192];
	const size_t jp_base_len = build_jp(jp_base, "Sexy Wedding", "NU",
	                                    "NU", "Asuka Badge",
	                                    "Homura's Outfit");
	const size_t jp_id_len = build_jp(jp_id, "Gaun Pengantin", "NU",
	                                  "NU", "Asuka Badge",
	                                  "Kostum Homura");
	const size_t jp_patch_len = build_jp(jp_patch, "Sexy Wedding Dress",
	                                     "Sakura Bikini (Asuka)",
	                                     "Cute Hair (Asuka)",
	                                     "Asuka Badge X", "PATCHED");
	static const struct { const char *name; int chunk, index; } base[] = {
		{"Binary/Param/Player/cosinfo.bin", 0, 0},
		{"Binary/Param/Player/accoffset.bin", 0, 1},
		{"Binary/Text/JP.cat", 0, 2},
		{"Model/Costume/FreeCos/71_00_H.cat", 16, 10},
		{"Model/Costume/FreeCos/71_00_L.cat", 16, 11},
		{"Model/Costume/FreeCos/94_00_H.cat", 16, 12},
		{"Model/Costume/FreeCos/94_00_L.cat", 16, 13},
	};
	uint8_t fn[2048] = {0};
	wr32(fn, 0x60001); wr32(fn + 4, 7);
	size_t at = 8 + 7 * 8;
	for (int i = 0; i < 7; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8,
		     (uint32_t)base[i].index << 16 | (uint32_t)base[i].chunk << 8);
		const size_t l = strlen(base[i].name) + 1;
		memcpy(fn + at, base[i].name, l); at += l;
	}
	putn("stagebfs/app0/Fnames/filename.bin", fn, at);
	/* Chunk00 tpk: cosinfo|accoffset|JP kontigu */
	static uint8_t tpk[sizeof cos_base + sizeof acc_base + 8192];
	memcpy(tpk, cos_base, sizeof cos_base);
	memcpy(tpk + sizeof cos_base, acc_base, sizeof acc_base);
	memcpy(tpk + sizeof cos_base + sizeof acc_base, jp_base, jp_base_len);
	const size_t tpk_len = sizeof cos_base + sizeof acc_base + jp_base_len;
	putn("stagebfs/app0/tpk/Chunk00.tpk", tpk, tpk_len);
	uint8_t bin[16 + 3 * 16] = {0}; wr64(bin + 8, 3);
	wr64(bin + 16, sizeof cos_base); wr64(bin + 24, 0);
	wr64(bin + 32, sizeof acc_base); wr64(bin + 40, sizeof cos_base);
	wr64(bin + 48, jp_base_len);
	wr64(bin + 56, sizeof cos_base + sizeof acc_base);
	putn("stagebfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	/* patch: FreeCos71/94 CAT valid + 3 tabel */
	static const char *pat[] = {
		"Model/Costume/FreeCos/71_00_H.cat",
		"Model/Costume/FreeCos/71_00_L.cat",
		"Model/Costume/FreeCos/94_00_H.cat",
		"Model/Costume/FreeCos/94_00_L.cat",
		"Binary/Param/Player/cosinfo.bin",
		"Binary/Param/Player/accoffset.bin",
		"Binary/Text/JP.cat",
		"sound/pl01.acb",
	};
	static const size_t patsz[] = {128, 128, 128, 128,
		sizeof cos_patch, sizeof acc_patch, 0, 128};
	uint8_t pfn[2048] = {0};
	wr32(pfn, 0x150001); wr32(pfn + 4, 8);
	at = 8 + 8 * 8;
	for (int i = 0; i < 8; i++) {
		wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(pfn + 12 + (size_t)i * 8,
		     (uint32_t)i << 16 | (uint32_t)26 << 8 | 0xff);
		const size_t l = strlen(pat[i]) + 1;
		memcpy(pfn + at, pat[i], l); at += l;
	}
	putn("stagebfs/repatch/00-update/Fnames/filename.bin", pfn, at);
	static uint8_t ptpk[128 * 5 + sizeof cos_patch + sizeof acc_patch + 8192];
	size_t poff[8], pat_at = 0;
	for (int i = 0; i < 8; i++) {
		poff[i] = pat_at;
		const size_t sz = i == 6 ? jp_patch_len : patsz[i];
		if (i < 4 || i == 7) {
			uint8_t *c = ptpk + pat_at;
			wr32(c + 4, 1); wr32(c + 12, 64); wr32(c + 20, 64);
			wr32(c + 24, 64); memset(c + 64, 'a' + i, 64);
		} else if (i == 4) memcpy(ptpk + pat_at, cos_patch, sz);
		else if (i == 5) memcpy(ptpk + pat_at, acc_patch, sz);
		else memcpy(ptpk + pat_at, jp_patch, sz);
		pat_at += sz;
	}
	putn("stagebfs/repatch/00-update/tpk/Chunk26.tpk", ptpk, pat_at);
	uint8_t pbin[16 + 8 * 16] = {0}; wr64(pbin + 8, 8);
	for (int i = 0; i < 8; i++) {
		wr64(pbin + 16 + (size_t)i * 16, i == 6 ? jp_patch_len : patsz[i]);
		wr64(pbin + 24 + (size_t)i * 16, poff[i]);
	}
	putn("stagebfs/repatch/00-update/tpk/Chunk26.bin", pbin, sizeof pbin);
	/* mod ID pemenang JP.cat + lisensi */
	putn("stagebfs/repatch/010-bahasa-id/Binary/Text/JP.cat",
	     jp_id, jp_id_len);
	put("stagebfs/addcont0/CA0001AX00000000/data.bin", "x");
	put("stagebfs/addcont0/CD0001SISTER0000/data.bin", "x");
	put("stagebfs/addcont0/CH0001TOPEND0000/data.bin", "x");

	/* OFF: nol kandidat tahap B, EVD mati */
	test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
	repatch_reload();
	/* paksa build entry map */
	{ char buf[1024]; snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk00.tpk",
	                           chunk_fs);
	  int src; repatch_chunk_of_path(chunk_fs, buf, 0, &src); }
	int ok = !repatch_dlc_merged_ok &&
	         !repatch_dlc_evd_alias(chunk_fs, "EVDCFR0000000000");
	for (int i = 0; i < repatch_chunk_n; i++)
		ok = ok && !strstr(repatch_chunk_entries[i].path, "dlc-stageb");
	printf("%s dlc-stageb OFF: nol kandidat sintesis, EVD mati (v190)\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;

	/* ON: sintesis + kandidat + EVD sempit */
	test_dlc_patch_costume = 1;
	repatch_reload();
	{ char buf[1024]; snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk00.tpk",
	                           chunk_fs);
	  int src; repatch_chunk_of_path(chunk_fs, buf, 0, &src); }
	ok = repatch_dlc_merged_ok;
	int n_stageb = 0;
	for (int i = 0; i < repatch_chunk_n; i++)
		if (strstr(repatch_chunk_entries[i].path, "dlc-stageb"))
			n_stageb++;
	ok = ok && n_stageb == 3;
	/* isi cache cosinfo: master173, slot71/94 kept, slot80 nol,
	 * karakter+master144 base utuh */
	{
		char p[1024]; size_t len;
		snprintf(p, sizeof p, "%s/repatch/.dlc-stageb-cosinfo.bin",
		         chunk_fs);
		uint8_t *d = repatch_read_file(p, 1u << 20, &len);
		ok = ok && d && len == sizeof cos_patch &&
		     repatch_rd32(d + 12) == 173 &&
		     repatch_rd32(d + 16 + 35 * 56 + 144 * 8 + 4) == 0x10001 &&
		     repatch_rd32(d + 16 + 35 * 56 + 145 * 8 + 4) == 0x10001 &&
		     repatch_rd32(d + 16 + 35 * 56 + 154 * 8) == 0 &&
		     repatch_rd32(d + 16 + 35 * 56 + 154 * 8 + 4) == 0 &&
		     repatch_rd32(d + 16 + 35 * 56 + 168 * 8 + 4) == 1;
		free(d);
		snprintf(p, sizeof p, "%s/repatch/.dlc-stageb-accoffset.bin",
		         chunk_fs);
		d = repatch_read_file(p, 1u << 20, &len);
		ok = ok && d && len == sizeof acc_patch &&
		     repatch_rd32(d) == 300 && d[8 + 250 * 48] == 250;
		free(d);
		snprintf(p, sizeof p, "%s/repatch/.dlc-stageb-jp.cat", chunk_fs);
		d = repatch_read_file(p, 1u << 20, &len);
		ok = ok && d &&
		     memmem(d, len, "Sakura Bikini (Asuka)", 21) &&
		     memmem(d, len, "Cute Hair (Asuka)", 17) &&
		     memmem(d, len, "Gaun Pengantin", 14) &&
		     !memmem(d, len, "Sexy Wedding Dress", 18) &&
		     memmem(d, len, "Kostum Homura", 13) &&
		     !memmem(d, len, "PATCHED", 7);
		free(d);
	}
	printf("%s dlc-stageb ON: 3 kandidat, cosinfo173 slot71/94 kept slot80 nol, accoffset300, nama NU diisi ID utuh\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* EVD: grup tahap A saja, indeks <64, lisensi kategori */
	ok = repatch_dlc_evd_alias(chunk_fs, "EVDCFR0000000000") &&
	     repatch_dlc_evd_alias(chunk_fs, "EVDCUW0000000063") &&
	     repatch_dlc_evd_alias(chunk_fs, "EVDXHR0000000001") &&
	     repatch_dlc_evd_alias(chunk_fs, "EVDABO0000000002") &&
	     repatch_dlc_evd_alias(chunk_fs, "EVDAEX0000000003") &&
	     !repatch_dlc_evd_alias(chunk_fs, "EVDCST0000000000") &&
	     !repatch_dlc_evd_alias(chunk_fs, "EVDCNJ0000000000") &&
	     !repatch_dlc_evd_alias(chunk_fs, "EVDXCH0000000000") &&
	     !repatch_dlc_evd_alias(chunk_fs, "EVDAHE0000000000") &&
	     !repatch_dlc_evd_alias(chunk_fs, "EVDFLD0000000000") &&
	     !repatch_dlc_evd_alias(chunk_fs, "EVDCFR0000000064");
	printf("%s dlc-stageb EVD: CFR/CUW/XHR/ABO/AEX saja, CST/CNJ/XCH/AHE/FLD mati\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* kill switch mematikan EVD walau toggle ON */
	put("stagebfs/repatch/dlc-patch-costume.off", "");
	ok = !repatch_dlc_evd_alias(chunk_fs, "EVDCFR0000000000");
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/dlc-patch-costume.off", chunk_fs);
	  unlink(p); }
	printf("%s dlc-stageb EVD kill switch .off menang\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* EVD exact-prefix: subset CDA/CDNW/CHEX saja tidak
	 * meng-arm ABO/CFR/XHR; SAKURA saja meng-arm CFR
	 * (FreeCos94-98) bukan CUW */
	{
		char fs1[1024], fs2[1024];
		snprintf(fs1, sizeof fs1, "%s/evdfs1", T);
		snprintf(fs2, sizeof fs2, "%s/evdfs2", T);
		put("evdfs1/addcont0/CDA001SISTERVEIL/data.bin", "x");
		put("evdfs1/addcont0/CDNW01REO0000000/data.bin", "x");
		put("evdfs1/addcont0/CHEX01TOPENDEXTE/data.bin", "x");
		put("evdfs2/addcont0/SAKURAMIZUGI0001/data.bin", "x");
		/* update terpasang lengkap di kedua fs: yang diuji
		 * di sini prefix lisensi, bukan gate update-absent
		 * (lisensi saja tanpa update = alias mati, diuji
		 * update_absent_gate_test) */
		putrep("evdfs1/repatch/00-update/Fnames/filename.bin", 'f', 16);
		putrep("evdfs1/repatch/00-update/tpk/Chunk22.bin", 'b', 16);
		putrep("evdfs1/repatch/00-update/tpk/Chunk22.tpk", 't', 16);
		putrep("evdfs2/repatch/00-update/Fnames/filename.bin", 'f', 16);
		putrep("evdfs2/repatch/00-update/tpk/Chunk22.bin", 'b', 16);
		putrep("evdfs2/repatch/00-update/tpk/Chunk22.tpk", 't', 16);
		test_dlc_patch_costume = 1;
		ok = !repatch_dlc_evd_alias(fs1, "EVDABO0000000000") &&
		     !repatch_dlc_evd_alias(fs1, "EVDCFR0000000000") &&
		     !repatch_dlc_evd_alias(fs1, "EVDXHR0000000000") &&
		     repatch_dlc_evd_alias(fs2, "EVDCFR0000000000") &&
		     !repatch_dlc_evd_alias(fs2, "EVDCUW0000000000");
		printf("%s dlc-stageb EVD exact-prefix CDA/CDNW/CHEX mati, SAKURA->CFR saja\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	test_dlc_patch_costume = 0;
	repatch_reload();
}

/* Ayame pl28 + CE0002 (2026-12-21): kategori exact, anim397,
 * fingerprint/descriptor, registrasi atomik 20/20 + 4/4,
 * id guest dinamis, OFF=base, satu gagal = grup batal,
 * mod pengguna menang. Fixture sintetik, bukan data game. */
static void dlc_ayame_ce0002_test(void) {
	/* unit: kategori exact-name */
	int ok = REPATCH_DLC_AYAME_N == 20;
	for (int i = 0; i < REPATCH_DLC_AYAME_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_ayame_paths[i]) ==
		           REPATCH_DLC_AYAME;
	ok = ok && REPATCH_DLC_RYOFU_N == 18;
	for (int i = 0; i < REPATCH_DLC_RYOFU_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_ryofu_paths[i]) ==
		           REPATCH_DLC_RYOFU;
	static const char *deny[] = {
		"Model/Costume/Uniform/28_01_H.cat",
		"Model/Playable/pl28_01/pl28_01_H.cat",
		"Placement/pl28/ac000.cat", "Ui/act_pl28_tex.cat",
		"sound/pl28_vstr_system.acb", "sound/pl28.awb",
		"Model/Costume/Uniform/31_00_H.cat",
		"sound/pl31_vstr_system.acb", "sound/pl31.awb",
		"Placement/special/sp000.cat",
		"Binary/Text/JP.cat", "Binary/Adv/AdvText.cat",
		"sound/snddata.bin", "sound/vstr_special_tu4.acb",
	};
	for (size_t i = 0; i < sizeof deny / sizeof *deny; i++)
		ok = ok && repatch_dlc_category(deny[i]) == REPATCH_DLC_NONE;
	/* FreeCos31 bukan path Ryofu: kategori FreeCos generik tahap A,
	 * bukan REPATCH_DLC_RYOFU (tidak ikut atomik 18/18). */
	ok = ok &&
	     repatch_dlc_category("Model/Costume/Ninja/31_00_H.cat") ==
	             REPATCH_DLC_KANU &&
	     repatch_dlc_category("Model/Costume/FreeCos/31_00_H.cat") ==
	             REPATCH_DLC_FREECOS &&
	     repatch_dlc_category("Placement/special/sp002.cat") ==
	             REPATCH_DLC_CE0002 &&
	     repatch_dlc_category("Binary/Mission/special.bin") ==
	             REPATCH_DLC_CE0002;
	printf("%s dlc-ayame/ce0002 kategori exact Ayame20+Ryofu18+CE4, varian/vstr/Placement/Ui/JP/sound ditolak\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* unit: anim397 sintetik A=2 B=1 C=1 */
	{
		const size_t alen = 20 + 452 * 4 + 2 * 724 + 452 * 4 +
		                    772 + 452 * 4 + 16;
		uint8_t *a = calloc(1, alen);
		wr32(a, 104); wr32(a + 4, 452); wr32(a + 8, 2);
		wr32(a + 12, 1); wr32(a + 16, 1);
		wr32(a + 20, 1); wr32(a + 24, 1);              /* T1 ones2 */
		const size_t t2 = 20 + 452 * 4 + 2 * 724;
		wr32(a + t2 + 5 * 4, 1);                       /* T2 ones1 */
		const size_t t3 = t2 + 452 * 4 + 772;
		wr32(a + t3 + 9 * 4, 1);                       /* T3 ones1 */
		size_t olen = 0;
		uint8_t *o = repatch_dlc_ayame_anim397(a, alen, &olen);
		ok = o && olen == alen - 660 && repatch_rd32(o + 4) == 397 &&
		     repatch_rd32(o + 20) == 1;
		free(o);
		wr32(a + 20 + 400 * 4, 1);                     /* ekor nonzero */
		ok = ok && !repatch_dlc_ayame_anim397(a, alen, &olen);
		wr32(a + 20 + 400 * 4, 0); wr32(a + 8, 3);     /* ones mismatch */
		ok = ok && !repatch_dlc_ayame_anim397(a, alen, &olen);
		wr32(a + 8, 2); wr32(a + 4, 397);              /* N bukan 452 */
		ok = ok && !repatch_dlc_ayame_anim397(a, alen, &olen);
		free(a);
		printf("%s dlc-ayame anim452->397 potong 55 nol x3, ekor/ones/N salah ditolak\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* unit: Rin act26_kurukuru infinite -> finite fingerprint */
	{
		const size_t alen = 1225984;
		uint8_t *a = calloc(1, alen);
		static const uint8_t cue_row[10] = {
			0, 0, 0, 209, 0, 200, 0xff, 0xff, 0xff, 0xff };
		static const uint8_t wave_row[13] = {
			0, 0, 0, 1, 2, 0x56, 0x22, 0, 0, 0xbe, 0x21, 0, 0 };
		memcpy(a, "@UTF", 4);
		memcpy(a + 3534, cue_row, sizeof cue_row);
		memcpy(a + 11377, wave_row, sizeof wave_row);
		memcpy(a + 20000, "act26_kurukuru", 15);
		ok = repatch_dlc_rin_acb_finite_kurukuru(a, alen) &&
		     a[3540] == 0 && a[3541] == 0 &&
		     a[3542] == 0x08 && a[3543] == 0x9f &&
		     a[11381] == 1;
		/* sudah finite / fingerprint beda: gagal tertutup */
		ok = ok && !repatch_dlc_rin_acb_finite_kurukuru(a, alen);
		memcpy(a + 3540, "\xff\xff\xff\xff", 4); a[11381] = 2;
		a[3537] = 208;   /* CueId beda */
		ok = ok && !repatch_dlc_rin_acb_finite_kurukuru(a, alen) &&
		     a[3540] == 0xff && a[11381] == 2;
		a[3537] = 209;
		ok = ok && !repatch_dlc_rin_acb_finite_kurukuru(a, alen - 1);
		free(a);
		printf("%s dlc-rin act26_kurukuru Length-1/LoopFlag2 -> 2207ms/1 fingerprint persis, beda ditolak tanpa ubah byte\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* unit: Naraku act33_ironball_kaiten infinite -> finite
	 * fingerprint (pola Rin kurukuru) */
	{
		const size_t alen = 1439616;
		uint8_t *a = calloc(1, alen);
		static const uint8_t cue_row[10] = {
			0, 0, 0, 49, 0, 49, 0xff, 0xff, 0xff, 0xff };
		static const uint8_t wave_row[13] = {
			0, 5, 0, 2, 2, 0x56, 0x22, 0, 0, 0x38, 0x11, 0, 0 };
		memcpy(a, "@UTF", 4);
		memcpy(a + 2024, cue_row, sizeof cue_row);
		memcpy(a + 11539, wave_row, sizeof wave_row);
		memcpy(a + 20000, "act33_ironball_kaiten", 22);
		ok = repatch_dlc_naraku_acb_finite_ironball(a, alen) &&
		     a[2030] == 0 && a[2031] == 0 &&
		     a[2032] == 0x02 && a[2033] == 0x8a &&
		     a[11543] == 1;
		/* sudah finite / fingerprint beda: gagal tertutup */
		ok = ok && !repatch_dlc_naraku_acb_finite_ironball(a, alen);
		memcpy(a + 2030, "\xff\xff\xff\xff", 4); a[11543] = 2;
		a[2027] = 48;   /* CueId beda */
		ok = ok && !repatch_dlc_naraku_acb_finite_ironball(a, alen) &&
		     a[2030] == 0xff && a[11543] == 2;
		a[2027] = 49;
		ok = ok && !repatch_dlc_naraku_acb_finite_ironball(a, alen - 1);
		free(a);
		printf("%s dlc-naraku act33_ironball_kaiten Length-1/LoopFlag2 -> 650ms/1 fingerprint persis, beda ditolak tanpa ubah byte\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* unit: cosinfo Ayame f2/f3 sempit hanya bila siap */
	{
		const size_t blen = 16 + 35 * 56 + 145 * 8;
		const size_t plen = 16 + 35 * 56 + 173 * 8;
		uint8_t *cb = calloc(1, blen), *cp = calloc(1, plen);
		wr32(cb, 1); wr32(cb + 8, 35); wr32(cb + 12, 145);
		wr32(cp, 1); wr32(cp + 8, 35); wr32(cp + 12, 173);
		const size_t roff = 16 + 28 * 56;
		wr32(cb + roff, 1u | 69u << 16);
		wr32(cp + roff, 1u | 69u << 16);
		wr32(cb + roff + 4, 6u | 6u << 16);
		wr32(cp + roff + 4, 124u | 124u << 16);
		char slot_ok[100] = {0}; size_t olen = 0;
		int kept = 0, zeroed = 0;
		/* Wedding FreeCos72 = master146, regresi jalur sama. */
		slot_ok[72] = 1;
		const size_t wedding_patch = 16 + 35 * 56 + 146 * 8;
		const size_t wedding_out = 16 + 35 * 56 + 146 * 8;
		wr32(cp + wedding_patch, 0x57454431u);
		wr32(cp + wedding_patch + 4, 0x00010001u);
		/* Ryofu master72 Ninja30: patch rec0 Bura04, base0. */
		const size_t m72_patch = 16 + 35 * 56 + 72 * 8;
		const size_t m72_out = 16 + 35 * 56 + 72 * 8;
		wr32(cp + m72_patch, 4);
		__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		uint8_t *co = repatch_dlc_synth_cosinfo(
			cb, blen, cp, plen, slot_ok, &olen, &kept, &zeroed);
		ok = co && repatch_rd32(co + roff + 4) ==
		                   (6u | 6u << 16) &&
		     repatch_rd32(co + m72_out) == 0;
		free(co);
		__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		co = repatch_dlc_synth_cosinfo(
			cb, blen, cp, plen, slot_ok, &olen, &kept, &zeroed);
		ok = ok && co && repatch_rd32(co + roff) ==
		                         (1u | 69u << 16) &&
		     repatch_rd32(co + roff + 4) == (124u | 124u << 16) &&
		     repatch_rd32(co + roff + 56 + 4) == 0 &&
		     kept == 1 && zeroed == 27 &&
		     repatch_rd32(co + wedding_out) == 0x57454431u &&
		     repatch_rd32(co + wedding_out + 4) == 0x00010001u &&
		     repatch_rd32(co + wedding_out + 8) == 0 &&
		     repatch_rd32(co + m72_out) == 4 &&
		     repatch_rd32(co + m72_out + 4) == 0;
		free(co);
		wr32(cb + m72_out, 9);   /* master kustom pengguna */
		wr32(cb + roff + 4, 9u | 9u << 16);   /* kustom pengguna */
		co = repatch_dlc_synth_cosinfo(
			cb, blen, cp, plen, slot_ok, &olen, &kept, &zeroed);
		ok = ok && co && repatch_rd32(co + roff + 4) ==
		                         (9u | 9u << 16) &&
		     repatch_rd32(co + m72_out) == 9;
		free(co); free(cb); free(cp);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		printf("%s dlc-ayame cosinfo f2/f3 6/6->124/124 hanya siap+f0/f1 1/69, Ryofu master72 Bura04 hanya siap, kustom utuh\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* unit: fingerprint + descriptor CE0002 */
	{
		RepatchDlcEntry de = {0};
		de.name = "Placement/special/sp002.cat";
		de.chunk = 27; de.index = 420; de.size = 10560;
		ok = repatch_dlc_ce0002_fingerprint(&de);
		de.index = 421;
		ok = ok && !repatch_dlc_ce0002_fingerprint(&de);
		de.name = "Binary/Mission/special.bin";
		de.replace = 1; de.index = 339; de.size = 5056;
		ok = ok && repatch_dlc_ce0002_fingerprint(&de);
		de.replace = 0;
		ok = ok && !repatch_dlc_ce0002_fingerprint(&de);
		uint8_t *d = calloc(1, 5056);
		wr32(d, 14);
		for (int i = 0; i < 2; i++) {
			const int rec = i ? 3 : 2;
			uint8_t *r = d + 4 + (size_t)rec * 24;
			const uint32_t ou = 1000 + (uint32_t)i * 1000;
			wr32(r, ou); wr32(r + 4, ou + 600);
			wr32(r + 8, ou + 700); wr32(r + 12, 5);
			wr32(r + 16, i ? 5 : 0); wr32(r + 20, 7);
			d[ou + 16] = i ? 5 : 23;       /* stage */
			d[ou + 32] = i ? 4 : 14;       /* player */
		}
		ok = ok && repatch_dlc_ce0002_descriptor_ok(d, 5056);
		d[1000 + 32] = 9;
		ok = ok && !repatch_dlc_ce0002_descriptor_ok(d, 5056);
		free(d);
		printf("%s dlc-ce0002 fingerprint + descriptor rec2/3 validator\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* integrasi fixture */
	snprintf(chunk_fs, sizeof chunk_fs, "%s/ayamefs", T);
	static const char *ce_names[4] = {
		"Binary/Mission/special.bin", "Binary/Adv/AdvSpt_DLC01.cat",
		"Placement/special/sp002.cat", "Placement/special/sp003.cat",
	};
	static const int ce_idx[4] = {339, 333, 420, 421};
	static const int ce_sz[4] = {5056, 114304, 10560, 9920};
	/* base filename: Ayame 20 Chunk16 + descriptor/AdvSpt/title Chunk00 */
	{
		uint8_t fn[4096] = {0};
		wr32(fn, 0x60001); wr32(fn + 4, 23);
		size_t at = 8 + 23 * 8;
		for (int i = 0; i < 23; i++) {
			const char *nm = i < 20 ? repatch_dlc_ayame_paths[i]
			                 : i == 20 ? ce_names[0]
			                 : i == 21 ? ce_names[1] : "Ui/title.cat";
			const int ch = i == 8 || i == 9 || i >= 20 ? 0 : 16;
			const int ix = i == 8 ? 10 : i == 9 ? 11 :
			               i < 20 ? 100 + i : i - 20;
			wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(fn + 12 + (size_t)i * 8,
			     (uint32_t)ix << 16 | (uint32_t)ch << 8);
			const size_t l = strlen(nm) + 1;
			memcpy(fn + at, nm, l); at += l;
		}
		putn("ayamefs/app0/Fnames/filename.bin", fn, at);
		uint8_t bin[16 + 12 * 16] = {0}; wr64(bin + 8, 12);
		for (int i = 0; i < 12; i++) {
			wr64(bin + 16 + (size_t)i * 16, 16);
			wr64(bin + 24 + (size_t)i * 16, (uint64_t)i * 16);
		}
		putn("ayamefs/app0/tpk/Chunk00.bin", bin, sizeof bin);
		putrep("ayamefs/app0/tpk/Chunk00.tpk", 'A', 192);
	}
	/* patch Ayame Chunk24 idx80..99 */
	static uint8_t ptpk24[65536];
	size_t p24_len = 0;
	int ayame_sz[20];
	{
		uint8_t pbin[16 + 100 * 16] = {0}; wr64(pbin + 8, 100);
		for (int i = 0; i < 20; i++) {
			int sz = 128;
			if (i == 15) sz = 7680;        /* anim */
			else if (i == 16 || i == 17) sz = 64;
			else if (i == 18) sz = 1728;
			else if (i == 19) sz = 64;
			ayame_sz[i] = sz;
			uint8_t *c = ptpk24 + p24_len;
			if (i < 15) {                  /* CAT fixture */
				wr32(c + 4, 1); wr32(c + 12, 64);
				wr32(c + 20, 64); wr32(c + 24, 64);
				memset(c + 64, 'a' + i, 64);
				if (i == 6 || i == 7) {
					memcpy(c + 80, "unicos28_00", 11);
					memcpy(c + 96, "BRK3", 4);
					memcpy(c + 104, "BRKS", 4);
				}
				if (i == 8 || i == 9) {
					memcpy(c + 80, "ninjacos28_00", 13);
					memcpy(c + 96, "BRK3", 4);
					memcpy(c + 104, "BRKS", 4);
				}
			} else if (i == 15) {          /* anim 452 */
				wr32(c, 104); wr32(c + 4, 452);
				wr32(c + 8, 2); wr32(c + 12, 1); wr32(c + 16, 1);
				wr32(c + 20, 1); wr32(c + 24, 1);
				const size_t t2 = 20 + 452 * 4 + 2 * 724;
				wr32(c + t2 + 5 * 4, 1);
				const size_t t3 = t2 + 452 * 4 + 772;
				wr32(c + t3 + 9 * 4, 1);
			} else if (i == 16) wr32(c, 103);
			else if (i == 17) wr32(c, 101);
			else if (i == 19) memcpy(c, "@UTF", 4);
			wr64(pbin + 16 + (size_t)(80 + i) * 16, (uint64_t)sz);
			wr64(pbin + 24 + (size_t)(80 + i) * 16, p24_len);
			p24_len += (size_t)sz;
		}
		putn("ayamefs/repatch/00-update/tpk/Chunk24.bin",
		     pbin, sizeof pbin);
		putn("ayamefs/repatch/00-update/tpk/Chunk24.tpk",
		     ptpk24, p24_len);
	}
	/* patch CE Chunk27 */
	static uint8_t ptpk27[262144];
	size_t p27_len = 0;
	size_t ce_off[4];
	{
		uint8_t *pbin = calloc(1, 16 + 422 * 16);
		wr64(pbin + 8, 422);
		for (int i = 0; i < 4; i++) {
			uint8_t *c = ptpk27 + p27_len;
			ce_off[i] = p27_len;
			if (i == 0) {                  /* descriptor */
				wr32(c, 14);
				for (int k = 0; k < 2; k++) {
					const int rec = k ? 3 : 2;
					uint8_t *r = c + 4 + (size_t)rec * 24;
					const uint32_t ou = 1000 + (uint32_t)k * 1000;
					wr32(r, ou); wr32(r + 4, ou + 600);
					wr32(r + 8, ou + 700); wr32(r + 12, 5);
					wr32(r + 16, k ? 5 : 0); wr32(r + 20, 7);
					c[ou + 16] = k ? 5 : 23;
					c[ou + 32] = k ? 4 : 14;
				}
			} else {                       /* CAT fixture */
				wr32(c + 4, 1); wr32(c + 12, 64);
				wr32(c + 20, 64);
				wr32(c + 24, (uint32_t)ce_sz[i] - 64);
				if (i == 1) {
					memcpy(c + 128, "sp00_dm_00100", 13);
					memcpy(c + 256, "sp01_dm_00100", 13);
				}
			}
			wr64(pbin + 16 + (size_t)ce_idx[i] * 16,
			     (uint64_t)ce_sz[i]);
			wr64(pbin + 24 + (size_t)ce_idx[i] * 16, p27_len);
			p27_len += (size_t)ce_sz[i];
		}
		putn("ayamefs/repatch/00-update/tpk/Chunk27.bin",
		     pbin, 16 + 422 * 16);
		free(pbin);
		putn("ayamefs/repatch/00-update/tpk/Chunk27.tpk",
		     ptpk27, p27_len);
	}
	/* patch filename: Ayame 20 + CE 4 */
	{
		uint8_t pfn[4096] = {0};
		wr32(pfn, 0x150001); wr32(pfn + 4, 24);
		size_t at = 8 + 24 * 8;
		for (int i = 0; i < 24; i++) {
			const char *nm = i < 20 ? repatch_dlc_ayame_paths[i]
			                        : ce_names[i - 20];
			const int ch = i < 20 ? 24 : 27;
			const int ix = i < 20 ? 80 + i : ce_idx[i - 20];
			wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(pfn + 12 + (size_t)i * 8,
			     (uint32_t)ix << 16 | (uint32_t)ch << 8 | 0xff);
			const size_t l = strlen(nm) + 1;
			memcpy(pfn + at, nm, l); at += l;
		}
		putn("ayamefs/repatch/00-update/Fnames/filename.bin", pfn, at);
	}
	char buf[1024];
	/* OFF: base persis, flag/id mati */
	test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     !repatch_dlc_merged_ok &&
	     !__atomic_load_n(&repatch_dlc_ayame_ready_shared,
	                      __ATOMIC_ACQUIRE) &&
	     repatch_dlc_ce0002_placement_id(chunk_fs, 250) == -1 &&
	     !fb_session_char_ok(28) && fb_session_char_ok(27);
	printf("%s dlc-ayame/ce0002 OFF base persis, roster tanpa Ayame\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* ON: 20/20 + 4/4, merged 25, id guest 23/24, anim397 serve */
	test_dlc_patch_costume = 1; repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     repatch_dlc_merged_ok &&
	     __atomic_load_n(&repatch_dlc_ayame_ready_shared,
	                     __ATOMIC_ACQUIRE) == 1 &&
	     fb_session_char_ok(28) &&
	     repatch_dlc_ce0002_placement_id(chunk_fs, 250) == 23 &&
	     repatch_dlc_ce0002_placement_id(chunk_fs, 251) == 24 &&
	     repatch_dlc_ce0002_placement_id(chunk_fs, 248) == -1 &&
	     repatch_dlc_ce0002_placement_id(chunk_fs, 249) == -1;
	{
		size_t mlen; uint8_t *m = repatch_read_file(buf, 1u << 20, &mlen);
		ok = ok && m && repatch_rd32(m + 4) == 25;
		int v_ayame = -1, v_desc = -1, v_sp = -1, v_ninja = -1;
		if (m) for (uint32_t i = 0; i < repatch_rd32(m + 4); i++) {
			const char *nm = (char *)m +
				repatch_rd32(m + 8 + (size_t)i * 8);
			const uint32_t val =
				repatch_rd32(m + 12 + (size_t)i * 8);
			if (!strcmp(nm, repatch_dlc_ayame_paths[0])) v_ayame = (int)val;
			if (!strcmp(nm, "Model/Costume/Ninja/27_00_H.cat")) v_ninja = (int)val;
			if (!strcmp(nm, ce_names[0])) v_desc = (int)val;
			if (!strcmp(nm, ce_names[2])) v_sp = (int)val;
		}
		/* remap chunk24->guest6, chunk27->guest7 */
		ok = ok && v_ayame == (int)(80u << 16 | 6u << 8 | 0xff) &&
		     v_ninja == (int)(88u << 16 | 6u << 8 | 0xff) &&
		     v_desc == (int)(339u << 16 | 7u << 8 | 0xff) &&
		     v_sp == (int)(420u << 16 | 7u << 8 | 0xff);
		free(m);
		/* kandidat anim397 */
		RepatchChunkEntry *ae = 0;
		for (int i = 0; i < repatch_chunk_n; i++)
			if (repatch_chunk_entries[i].chunk == 24 &&
			    repatch_chunk_entries[i].index == 95)
				ae = &repatch_chunk_entries[i];
		ok = ok && ae && ae->file_size == 7680 - 660 &&
		     ae->orig_size == 7680 &&
		     strstr(ae->path, ".dlc-ayame-pl28-anim397.bin");
		if (ae) {
			char out[32] = {0};
			const int n = chunk_read(
				"repatch/00-update/tpk/Chunk24.tpk",
				ae->off, 20, out);
			ok = ok && n == 20 &&
			     repatch_rd32((uint8_t *)out) == 104 &&
			     repatch_rd32((uint8_t *)out + 4) == 397;
		}
	}
	printf("%s dlc-ayame/ce0002 ON 20/20+4/4 merged25 remap6/7 id-guest23/24 anim397 serve\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* acb rusak: Ayame batal semua, CE jalan */
	{
		size_t acb_off = 0;
		for (int i = 0; i < 19; i++) acb_off += (size_t)ayame_sz[i];
		ptpk24[acb_off] = 'X';
		putn("ayamefs/repatch/00-update/tpk/Chunk24.tpk",
		     ptpk24, p24_len);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin",
		         chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     !__atomic_load_n(&repatch_dlc_ayame_ready_shared,
		                      __ATOMIC_ACQUIRE) &&
		     !fb_session_char_ok(28) &&
		     repatch_dlc_ce0002_placement_id(chunk_fs, 250) >= 0;
		printf("%s dlc-ayame acb rusak: Ayame batal semua, CE0002 jalan\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		ptpk24[acb_off] = '@';
		putn("ayamefs/repatch/00-update/tpk/Chunk24.tpk",
		     ptpk24, p24_len);
	}
	/* descriptor rusak: CE batal semua, Ayame jalan */
	{
		ptpk27[ce_off[0] + 1000 + 32] = 9;
		putn("ayamefs/repatch/00-update/tpk/Chunk27.tpk",
		     ptpk27, p27_len);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin",
		         chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     __atomic_load_n(&repatch_dlc_ayame_ready_shared,
		                     __ATOMIC_ACQUIRE) == 1 &&
		     repatch_dlc_ce0002_placement_id(chunk_fs, 250) == -1 &&
		     repatch_dlc_ce0002_placement_id(chunk_fs, 251) == -1;
		printf("%s dlc-ce0002 descriptor rusak: CE batal semua, Ayame jalan\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		ptpk27[ce_off[0] + 1000 + 32] = 14;
		putn("ayamefs/repatch/00-update/tpk/Chunk27.tpk",
		     ptpk27, p27_len);
	}
	/* mod pengguna sp002 menang: CE batal */
	put("ayamefs/repatch/010-user/Placement/special/sp002.cat", "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     repatch_dlc_ce0002_placement_id(chunk_fs, 250) == -1 &&
	     __atomic_load_n(&repatch_dlc_ayame_ready_shared,
	                     __ATOMIC_ACQUIRE) == 1;
	printf("%s dlc-ce0002 mod pengguna sp002 menang: CE batal, Ayame jalan\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{
		char p[1024];
		snprintf(p, sizeof p,
		         "%s/repatch/010-user/Placement/special/sp002.cat",
		         chunk_fs);
		unlink(p);
	}
	/* vc211 mod pengguna Ninja27 tidak aman: Ayame tetap siap,
	 * byte patch core diserve (bukan batal atomik) */
	put("ayamefs/repatch/010-user/Model/Costume/Ninja/27_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     __atomic_load_n(&repatch_dlc_ayame_ready_shared,
	                     __ATOMIC_ACQUIRE) == 1 &&
	     fb_session_char_ok(28);
	printf("%s dlc-ayame mod Ninja27 tidak aman ON: Ayame tetap siap patch core\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{
		char p[1024];
		snprintf(p, sizeof p,
		         "%s/repatch/010-user/Model/Costume/Ninja/27_00_H.cat",
		         chunk_fs);
		unlink(p);
	}
	test_dlc_patch_costume = 0;
	repatch_reload();
}


/* Ryofu pl31 param alias slot id sama (vc206): base id param
 * bernama pl31_param2.bin Chunk16 placeholder, patch bernama
 * pl31_param1.bin. Append param1 ke id baru tidak dirujuk
 * guest (Chunk16 dibuka, stat tidak terbentuk); fix replace
 * nilai entri param2. Fixture sintetik, bukan data game. */
static void dlc_ryofu_param_test(void) {
	snprintf(chunk_fs, sizeof chunk_fs, "%s/ryofufs", T);
	/* base: 17 path Ryofu (tanpa param1) + param2 alias di
	 * id16 + title; semua Ryofu Chunk16 placeholder */
	uint8_t base_fn[4096] = {0}; size_t base_fn_len = 0;
	{
		wr32(base_fn, 0x60001); wr32(base_fn + 4, 19);
		size_t at = 8 + 19 * 8;
		for (int i = 0; i < 19; i++) {
			const char *nm = i < 16 ? repatch_dlc_ryofu_paths[i]
				: i == 16 ? REPATCH_DLC_RYOFU_PARAM_BASE
				: i == 17 ? repatch_dlc_ryofu_paths[17]
				: "Ui/title.cat";
			const int ch = i < 18 ? 16 : 0;
			const int ix = i == 16 ? 992 : i < 18 ? 100 + i : 0;
			wr32(base_fn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(base_fn + 12 + (size_t)i * 8,
			     (uint32_t)ix << 16 | (uint32_t)ch << 8 |
			         (i >= 13 && i <= 16 ? 0xffu : 0u));
			const size_t l = strlen(nm) + 1;
			memcpy(base_fn + at, nm, l); at += l;
		}
		base_fn_len = at;
		putn("ryofufs/app0/Fnames/filename.bin", base_fn, at);
		uint8_t bin[32] = {0}; wr64(bin + 8, 1);
		wr64(bin + 16, 16); wr64(bin + 24, 0);
		putn("ryofufs/app0/tpk/Chunk00.bin", bin, sizeof bin);
		putrep("ryofufs/app0/tpk/Chunk00.tpk", 'A', 16);
	}
	/* patch: 18 path Chunk24 idx80..97 (param idx96) */
	static uint8_t ptpk[65536];
	static uint8_t pbin[16 + 100 * 16];
	size_t ptpk_len = 0;
	{
		memset(pbin, 0, sizeof pbin); wr64(pbin + 8, 100);
		for (int i = 0; i < 18; i++) {
			int sz = 128;
			if (i == 13) sz = 7680;        /* anim */
			else if (i == 14 || i == 15) sz = 64;
			else if (i == 16) sz = 1728;   /* param */
			else if (i == 17) sz = 64;     /* acb */
			uint8_t *c = ptpk + ptpk_len;
			memset(c, 0, (size_t)sz);
			if (i < 13) {                  /* CAT fixture */
				wr32(c + 4, 1); wr32(c + 12, 64);
				wr32(c + 20, 64); wr32(c + 24, 64);
				memset(c + 64, 'a' + i, 64);
				if (i == 6 || i == 7) {
					memcpy(c + 80, "ninjacos31_00", 13);
					memcpy(c + 96, "BRK3", 4);
					memcpy(c + 104, "BRKS", 4);
				}
			} else if (i == 13) {          /* anim 452 */
				wr32(c, 104); wr32(c + 4, 452);
				wr32(c + 8, 2); wr32(c + 12, 1); wr32(c + 16, 1);
				wr32(c + 20, 1); wr32(c + 24, 1);
				const size_t t2 = 20 + 452 * 4 + 2 * 724;
				wr32(c + t2 + 5 * 4, 1);
				const size_t t3 = t2 + 452 * 4 + 772;
				wr32(c + t3 + 9 * 4, 1);
			} else if (i == 14) wr32(c, 103);
			else if (i == 15) wr32(c, 101);
			else if (i == 17) memcpy(c, "@UTF", 4);
			wr64(pbin + 16 + (size_t)(80 + i) * 16, (uint64_t)sz);
			wr64(pbin + 24 + (size_t)(80 + i) * 16, ptpk_len);
			ptpk_len += (size_t)sz;
		}
		putn("ryofufs/repatch/00-update/tpk/Chunk24.bin",
		     pbin, sizeof pbin);
		putn("ryofufs/repatch/00-update/tpk/Chunk24.tpk",
		     ptpk, ptpk_len);
		uint8_t pfn[4096] = {0};
		wr32(pfn, 0x150001); wr32(pfn + 4, 18);
		size_t at = 8 + 18 * 8;
		for (int i = 0; i < 18; i++) {
			const char *nm = repatch_dlc_ryofu_paths[i];
			wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(pfn + 12 + (size_t)i * 8,
			     (uint32_t)(80 + i) << 16 | 24u << 8 | 0xffu);
			const size_t l = strlen(nm) + 1;
			memcpy(pfn + at, nm, l); at += l;
		}
		putn("ryofufs/repatch/00-update/Fnames/filename.bin",
		     pfn, at);
	}
	char buf[1024];
	/* OFF: base persis, roster tanpa Ryofu */
	test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	int ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	         !repatch_dlc_merged_ok &&
	         !__atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                          __ATOMIC_ACQUIRE) &&
	         !fb_session_char_ok(31);
	printf("%s dlc-ryofu param OFF base persis, roster tanpa Ryofu\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* ON: 18/18, merged tetap 19 (tanpa append), id16 param2
	 * nilainya chunk guest6 idx96, tidak ada nama param1,
	 * Chunk06 bin/tpk dari patch Chunk24 descriptor1728 */
	test_dlc_patch_costume = 1; repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     repatch_dlc_merged_ok &&
	     __atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                     __ATOMIC_ACQUIRE) == 1 &&
	     fb_session_char_ok(31) &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 6) == 24;
	{
		size_t mlen; uint8_t *m = repatch_read_file(buf, 1u << 20, &mlen);
		ok = ok && m && repatch_rd32(m + 4) == 19;
		int v_param = -1, param1_names = 0, v_ninja = -1;
		if (m) for (uint32_t i = 0; i < repatch_rd32(m + 4); i++) {
			const char *nm = (char *)m +
				repatch_rd32(m + 8 + (size_t)i * 8);
			const uint32_t val =
				repatch_rd32(m + 12 + (size_t)i * 8);
			if (i == 16 && !strcmp(nm, REPATCH_DLC_RYOFU_PARAM_BASE))
				v_param = (int)val;
			if (!strcmp(nm, "Binary/Param/Player/pl31_param1.bin"))
				param1_names++;
			if (!strcmp(nm, "Model/Costume/Ninja/30_00_H.cat"))
				v_ninja = (int)val;
		}
		ok = ok && v_param == (int)(96u << 16 | 6u << 8 | 0xffu) &&
		     v_ninja == (int)(86u << 16 | 6u << 8 | 0xffu) &&
		     param1_names == 0;
		free(m);
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk06.tpk", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "/00-update/tpk/Chunk24.tpk");
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk06.bin", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "/00-update/tpk/Chunk24.bin");
		size_t blen; uint8_t *b = repatch_read_file(buf, 1u << 20, &blen);
		ok = ok && b && repatch_rd64(b + 16 + 96 * 16) == 1728;
		free(b);
	}
	printf("%s dlc-ryofu param ON 18/18 merged19 id16 param2->guest6/idx96 tanpa append param1, Chunk06=patch24 descriptor1728\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* param ukuran salah: Ryofu batal atomik, base persis */
	wr64(pbin + 16 + 96 * 16, 1727);
	putn("ryofufs/repatch/00-update/tpk/Chunk24.bin", pbin, sizeof pbin);
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     !repatch_dlc_merged_ok &&
	     !__atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                      __ATOMIC_ACQUIRE) &&
	     !fb_session_char_ok(31);
	printf("%s dlc-ryofu param1727 rusak: batal atomik, base persis\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	wr64(pbin + 16 + 96 * 16, 1728);
	putn("ryofufs/repatch/00-update/tpk/Chunk24.bin", pbin, sizeof pbin);
	/* slot alias param2 absen: append ditolak, batal atomik */
	{
		char *hit = memmem(base_fn, base_fn_len,
		                   "pl31_param2.bin", 15);
		memcpy(hit, "pl31_param9.bin", 15);
		putn("ryofufs/app0/Fnames/filename.bin", base_fn, base_fn_len);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin",
		         chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
		     !repatch_dlc_merged_ok &&
		     !__atomic_load_n(&repatch_dlc_ryofu_ready_shared,
		                      __ATOMIC_ACQUIRE) &&
		     !fb_session_char_ok(31);
		printf("%s dlc-ryofu slot param2 absen: append ditolak, batal atomik\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		memcpy(hit, "pl31_param2.bin", 15);
		putn("ryofufs/app0/Fnames/filename.bin", base_fn, base_fn_len);
	}
	/* vc211 mod param2 tidak aman: Ryofu tetap siap patch core */
	put("ryofufs/repatch/010-user/Binary/Param/Player/pl31_param2.bin",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     __atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                     __ATOMIC_ACQUIRE) == 1 &&
	     fb_session_char_ok(31);
	printf("%s dlc-ryofu mod param2 tidak aman ON: Ryofu tetap siap patch core\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p,
	           "%s/repatch/010-user/Binary/Param/Player/pl31_param2.bin",
	           chunk_fs);
	  unlink(p); }
	/* vc211 mod Ninja30 tidak aman: Ryofu tetap siap patch core */
	put("ryofufs/repatch/010-user/Model/Costume/Ninja/30_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     __atomic_load_n(&repatch_dlc_ryofu_ready_shared,
	                     __ATOMIC_ACQUIRE) == 1 &&
	     fb_session_char_ok(31);
	printf("%s dlc-ryofu mod Ninja30 tidak aman ON: Ryofu tetap siap patch core\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p,
	           "%s/repatch/010-user/Model/Costume/Ninja/30_00_H.cat",
	           chunk_fs);
	  unlink(p); }
	/* vc211 Yoruichi-like: mod ON memasok SEMUA 18 path Ryofu
	 * valid (visual+core+param1+anim452). Registrasi core
	 * tetap 18/18 siap, byte mod menang slot patch (Ninja/
	 * effect/param), anim mod terkonversi 397. OFF: patch
	 * core kembali, roster tetap siap. Dummy universal
	 * ninjacos08 ON: dilewati, patch core diserve. */
	{
		size_t offs[18]; size_t at2 = 0;
		for (int i = 0; i < 18; i++) {
			const int sz = i == 13 ? 7680
				: i == 14 || i == 15 || i == 17 ? 64
				: i == 16 ? 1728 : 128;
			offs[i] = at2; at2 += (size_t)sz;
			static uint8_t mf[8192];
			memcpy(mf, ptpk + offs[i], (size_t)sz);
			if (i < 13) mf[120] = 'Y';
			else if (i == 13) mf[sz - 1] = 'Y';
			else if (i == 16) mf[100] = 'Y';
			else mf[40] = 'Y';
			char rel[256];
			snprintf(rel, sizeof rel,
			         "ryofufs/repatch/130-yoruichi/%s",
			         repatch_dlc_ryofu_paths[i]);
			putn(rel, mf, (size_t)sz);
		}
		repatch_reload();
		snprintf(buf, sizeof buf,
		         "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     fb_session_char_ok(31);
		char out[256];
		int n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		                   offs[6], 128, out);
		ok = ok && n == 128 && out[120] == 'Y';
		n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		               offs[8], 128, out);
		ok = ok && n == 128 && out[120] == 'Y';
		n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		               offs[16], 128, out);
		ok = ok && n == 128 && out[100] == 'Y';
		n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		               offs[13], 20, out);
		ok = ok && n == 20 &&
		     repatch_rd32((uint8_t *)out + 4) == 397;
		n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		               offs[13] + 7019, 1, out);
		ok = ok && n == 1 && out[0] == 'Y';
		printf("%s dlc-ryofu Yoruichi 18 path ON: siap, visual/effect/param mod menang, anim mod 397\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		put("ryofufs/repatch/130-yoruichi.off", "");
		repatch_reload();
		snprintf(buf, sizeof buf,
		         "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     fb_session_char_ok(31);
		n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		               offs[6], 128, out);
		ok = ok && n == 128 && out[120] == 'g';
		printf("%s dlc-ryofu Yoruichi OFF: siap, byte patch core kembali\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		uint8_t dummy[128] = {0};
		wr32(dummy + 4, 1); wr32(dummy + 12, 64);
		wr32(dummy + 20, 64); wr32(dummy + 24, 64);
		memset(dummy + 64, 'd', 64);
		memcpy(dummy + 80, "ninjacos08_00", 13);
		memcpy(dummy + 96, "BRK3", 4);
		memcpy(dummy + 104, "BRKS", 4);
		putn("ryofufs/repatch/040-universal/Model/Costume/Ninja/30_00_H.cat",
		     dummy, sizeof dummy);
		repatch_reload();
		snprintf(buf, sizeof buf,
		         "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     fb_session_char_ok(31);
		n = chunk_read("repatch/00-update/tpk/Chunk24.tpk",
		               offs[6], 128, out);
		ok = ok && n == 128 && out[120] == 'g';
		printf("%s dlc-ryofu dummy universal Ninja30 ON: siap, patch core menang\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	test_dlc_patch_costume = 0;
	repatch_reload();
}

/* Sonsaku pl30 18/18 + Ayane pl29 18/18 + Rin pl26 20/20
 * atomik per karakter terkunci _00 (audit 2026-12-21), fixture
 * sintetik gabungan + sentinel Wedding FreeCos72 Chunk31:
 * Chunk30 baru (param ketiganya) menyisip remap guest sebelum
 * Chunk31/33. Satu karakter gagal/mod pengguna = karakter itu
 * saja batal, dua lain + Wedding jalan. */
static void dlc_sonsaku_ayane_rin_test(void) {
	/* unit: kategori exact-name + penolakan varian */
	int ok = REPATCH_DLC_SONSAKU_N == 18 &&
	         REPATCH_DLC_AYANE_N == 18 && REPATCH_DLC_RIN_N == 20;
	for (int i = 0; i < REPATCH_DLC_SONSAKU_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_sonsaku_paths[i]) ==
		           REPATCH_DLC_SONSAKU;
	for (int i = 0; i < REPATCH_DLC_AYANE_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_ayane29_paths[i]) ==
		           REPATCH_DLC_AYANE;
	for (int i = 0; i < REPATCH_DLC_RIN_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_rin_paths[i]) ==
		           REPATCH_DLC_RIN;
	static const char *deny[] = {
		"Model/Costume/Uniform/30_00_H.cat",
		"Model/Costume/Uniform/29_00_H.cat",
		"Model/Costume/Uniform/26_01_H.cat",
		"Model/Costume/Ninja/29_01_H.cat",
		"Model/Costume/Ninja/28_01_H.cat",
		"Model/Costume/Ninja/26_01_H.cat",
		"Model/Playable/pl30_01/pl30_01_H.cat",
		"Model/Playable/pl29_01/pl29_01_H.cat",
		"Model/Playable/pl26_01/pl26_01_H.cat",
		"Placement/pl30/ac000.cat", "Placement/pl29/ac000.cat",
		"Placement/pl26/ac000.cat",
		"Ui/act_pl30_tex.cat", "Ui/act_pl29_tex.cat",
		"Ui/act_pl26_tex.cat",
		"sound/pl30_vstr_system.acb", "sound/pl29_vstr_system.acb",
		"sound/pl26_vstr_system.acb",
		"sound/pl30.awb", "sound/pl29.awb", "sound/pl26.awb",
	};
	for (size_t i = 0; i < sizeof deny / sizeof *deny; i++)
		ok = ok && repatch_dlc_category(deny[i]) == REPATCH_DLC_NONE;
	/* Ninja30 = Ryofu, Ninja29 = Sonsaku, Ninja28 = Ayane:
	 * tidak tertukar antar karakter; FreeCos generik tahap A. */
	ok = ok &&
	     repatch_dlc_category("Model/Costume/Ninja/30_00_H.cat") ==
	             REPATCH_DLC_RYOFU &&
	     repatch_dlc_category("Model/Costume/Ninja/29_00_H.cat") ==
	             REPATCH_DLC_SONSAKU &&
	     repatch_dlc_category("Model/Costume/Ninja/28_00_H.cat") ==
	             REPATCH_DLC_AYANE &&
	     repatch_dlc_category("Model/Costume/Ninja/26_00_H.cat") ==
	             REPATCH_DLC_RIN &&
	     repatch_dlc_category("Model/Costume/FreeCos/30_00_H.cat") ==
	             REPATCH_DLC_FREECOS &&
	     repatch_dlc_category("Model/Costume/FreeCos/72_00_H.cat") ==
	             REPATCH_DLC_FREECOS;
	printf("%s dlc-sonsaku/ayane/rin kategori exact 18+18+20, Uniform30/29 varian/vstr/Placement/Ui ditolak\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* unit cosinfo: record Rin/Sonsaku/Ayane base dipertahankan
	 * apa adanya (tanpa sintesis f2 Rin 121), Wedding master146
	 * tetap kept jalur slot_ok yang sama. */
	{
		const size_t blen = 16 + 35 * 56 + 145 * 8;
		const size_t plen = 16 + 35 * 56 + 173 * 8;
		uint8_t *cb = calloc(1, blen), *cp = calloc(1, plen);
		wr32(cb, 1); wr32(cb + 8, 35); wr32(cb + 12, 145);
		wr32(cp, 1); wr32(cp + 8, 35); wr32(cp + 12, 173);
		/* Rin26 23/68 f2/f3 base 6/1 patch 121/1 */
		wr32(cb + 16 + 26 * 56, 23u | 68u << 16);
		wr32(cp + 16 + 26 * 56, 23u | 68u << 16);
		wr32(cb + 16 + 26 * 56 + 4, 6u | 1u << 16);
		wr32(cp + 16 + 26 * 56 + 4, 121u | 1u << 16);
		/* Ayane29 70/70, Sonsaku30 71/71, f2/f3 6/6 */
		wr32(cb + 16 + 29 * 56, 70u | 70u << 16);
		wr32(cp + 16 + 29 * 56, 70u | 70u << 16);
		wr32(cb + 16 + 29 * 56 + 4, 6u | 6u << 16);
		wr32(cp + 16 + 29 * 56 + 4, 124u | 124u << 16);
		wr32(cb + 16 + 30 * 56, 71u | 71u << 16);
		wr32(cp + 16 + 30 * 56, 71u | 71u << 16);
		wr32(cb + 16 + 30 * 56 + 4, 6u | 6u << 16);
		wr32(cp + 16 + 30 * 56 + 4, 124u | 124u << 16);
		char slot_ok[100] = {0}; slot_ok[72] = 1;
		wr32(cp + 16 + 35 * 56 + 146 * 8, 0x57454431u);
		size_t olen = 0; int kept = 0, zeroed = 0;
		uint8_t *co = repatch_dlc_synth_cosinfo(
			cb, blen, cp, plen, slot_ok, &olen, &kept, &zeroed);
		ok = co && kept == 1 &&
		     repatch_rd32(co + 16 + 26 * 56) == (23u | 68u << 16) &&
		     repatch_rd32(co + 16 + 26 * 56 + 4) == (6u | 1u << 16) &&
		     repatch_rd32(co + 16 + 29 * 56 + 4) == (6u | 6u << 16) &&
		     repatch_rd32(co + 16 + 30 * 56 + 4) == (6u | 6u << 16) &&
		     repatch_rd32(co + 16 + 35 * 56 + 146 * 8) == 0x57454431u;
		free(co); free(cb); free(cp);
		printf("%s dlc-rin/sonsaku/ayane cosinfo record base utuh tanpa sintesis, Wedding master146 kept\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* integrasi fixture gabungan */
	snprintf(chunk_fs, sizeof chunk_fs, "%s/sarfs", T);
	typedef struct { const char *name; int chunk, index, size, kind;
	                 int base_chunk, base_index; size_t off; } SarEnt;
	static SarEnt ents[58];
	int n_ent = 0;
	static const int pchunks[6] = {22, 24, 26, 30, 31, 33};
	int next_idx[256] = {0};
	for (int c = 0; c < 256; c++) next_idx[c] = 10;
	/* kind 0 Sonsaku A=2, 1 Ayane A=3, 2 Rin A=4 (buffer anim
	 * terpisah terbukti dari ukuran/A kandidat), 3 Wedding */
	for (int kind = 0; kind < 4; kind++) {
		const char *const *paths = kind == 0 ? repatch_dlc_sonsaku_paths
			: kind == 1 ? repatch_dlc_ayane29_paths
			: kind == 2 ? repatch_dlc_rin_paths : 0;
		const int np = kind == 0 ? REPATCH_DLC_SONSAKU_N
			: kind == 1 ? REPATCH_DLC_AYANE_N
			: kind == 2 ? REPATCH_DLC_RIN_N : 2;
		static const char *wedding[2] = {
			"Model/Costume/FreeCos/72_00_H.cat",
			"Model/Costume/FreeCos/72_00_L.cat",
		};
		if (kind == 3) paths = wedding;
		for (int i = 0; i < np; i++) {
			SarEnt *e = &ents[n_ent];
			e->name = paths[i]; e->kind = kind;
			e->chunk = kind == 3 ? 31
				: strstr(e->name, "_param1.bin") ? 30
				: kind == 0 ? 33 : kind == 1 ? 26
				: strstr(e->name, ".acb") ? 24 : 22;
			e->index = next_idx[e->chunk]++;
			const int a = kind == 0 ? 2 : kind == 1 ? 3 : 4;
			e->size = strstr(e->name, "_anim.bin")
				? 7680 + (a - 2) * 724
				: strstr(e->name, "_attack.bin") ||
				  strstr(e->name, "_ai.bin") ||
				  strstr(e->name, ".acb") ? 64
				: strstr(e->name, "_param1.bin") ? 1728 : 128;
			e->base_chunk = kind == 2 && (i == 6 || i == 7) ? 1 : 16;
			e->base_index = kind == 2 && (i == 6 || i == 7)
				? 5 + (i - 6) : 100 + n_ent;
			n_ent++;
		}
	}
	/* base filename: 58 entri + title Chunk00 = 59 */
	static uint8_t base_fn[8192]; size_t base_fn_len = 0;
	{
		wr32(base_fn, 0x60001); wr32(base_fn + 4, 59);
		size_t at = 8 + 59 * 8;
		for (int i = 0; i < 59; i++) {
			const char *nm = i < 58 ? ents[i].name : "Ui/title.cat";
			const int ch = i < 58 ? ents[i].base_chunk : 0;
			const int ix = i < 58 ? ents[i].base_index : 0;
			wr32(base_fn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(base_fn + 12 + (size_t)i * 8,
			     (uint32_t)ix << 16 | (uint32_t)ch << 8);
			const size_t l = strlen(nm) + 1;
			memcpy(base_fn + at, nm, l); at += l;
		}
		base_fn_len = at;
		putn("sarfs/app0/Fnames/filename.bin", base_fn, at);
		uint8_t bin[16 + 7 * 16] = {0}; wr64(bin + 8, 7);
		for (int i = 0; i < 7; i++) {
			wr64(bin + 16 + (size_t)i * 16, 16);
			wr64(bin + 24 + (size_t)i * 16, (uint64_t)i * 16);
		}
		putn("sarfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
		putrep("sarfs/app0/tpk/Chunk00.tpk", 'A', 112);
		putn("sarfs/app0/tpk/Chunk01.bin", bin, sizeof bin);
		putrep("sarfs/app0/tpk/Chunk01.tpk", 'D', 112);
	}
	/* patch chunk bin/tpk + filename */
	static uint8_t ptpk[6][262144];
	static uint8_t pbin[6][16 + 64 * 16];
	size_t ptpk_len[6] = {0};
	for (int c = 0; c < 6; c++) wr64(pbin[c] + 8, 64);
	for (int i = 0; i < n_ent; i++) {
		SarEnt *e = &ents[i];
		int c = 0; while (pchunks[c] != e->chunk) c++;
		e->off = ptpk_len[c];
		uint8_t *d = ptpk[c] + e->off;
		memset(d, 0, (size_t)e->size);
		const size_t nl = strlen(e->name);
		if (nl > 4 && !strcasecmp(e->name + nl - 4, ".cat")) {
			wr32(d + 4, 1); wr32(d + 12, 64);
			wr32(d + 20, 64); wr32(d + 24, 64);
			memset(d + 64, 'a' + e->kind, 64);
			const char *internal =
				strstr(e->name, "Ninja/29_00") ? "ninjacos30_00" :
				strstr(e->name, "Ninja/28_00") ? "ninjacos29_00" :
				strstr(e->name, "Ninja/26_00") ? "ninjacos26_00" :
				strstr(e->name, "Uniform/26_00") ? "unicos26_00" : 0;
			if (internal) {
				memcpy(d + 80, internal, strlen(internal));
				memcpy(d + 96, "BRK3", 4);
				memcpy(d + 104, "BRKS", 4);
			}
		} else if (strstr(e->name, "_anim.bin")) {
			const int a = e->kind == 0 ? 2 : e->kind == 1 ? 3 : 4;
			wr32(d, 104); wr32(d + 4, 452);
			wr32(d + 8, (uint32_t)a); wr32(d + 12, 1); wr32(d + 16, 1);
			for (int k = 0; k < a; k++) wr32(d + 20 + (size_t)k * 4, 1);
			const size_t t2 = 20 + 452 * 4 + (size_t)a * 724;
			wr32(d + t2 + 5 * 4, 1);
			const size_t t3 = t2 + 452 * 4 + 772;
			wr32(d + t3 + 9 * 4, 1);
		} else if (strstr(e->name, "_attack.bin")) wr32(d, 103);
		else if (strstr(e->name, "_ai.bin")) wr32(d, 101);
		else if (strstr(e->name, ".acb")) memcpy(d, "@UTF", 4);
		wr64(pbin[c] + 16 + (size_t)e->index * 16, (uint64_t)e->size);
		wr64(pbin[c] + 24 + (size_t)e->index * 16, e->off);
		ptpk_len[c] += (size_t)e->size;
	}
	for (int c = 0; c < 6; c++) {
		char rel[128];
		snprintf(rel, sizeof rel,
		         "sarfs/repatch/00-update/tpk/Chunk%02d.bin", pchunks[c]);
		putn(rel, pbin[c], sizeof pbin[c]);
		snprintf(rel, sizeof rel,
		         "sarfs/repatch/00-update/tpk/Chunk%02d.tpk", pchunks[c]);
		putn(rel, ptpk[c], ptpk_len[c]);
	}
	{
		uint8_t pfn[8192] = {0};
		wr32(pfn, 0x150001); wr32(pfn + 4, 58);
		size_t at = 8 + 58 * 8;
		for (int i = 0; i < 58; i++) {
			wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(pfn + 12 + (size_t)i * 8,
			     (uint32_t)ents[i].index << 16 |
			     (uint32_t)ents[i].chunk << 8 | 0xffu);
			const size_t l = strlen(ents[i].name) + 1;
			memcpy(pfn + at, ents[i].name, l); at += l;
		}
		putn("sarfs/repatch/00-update/Fnames/filename.bin", pfn, at);
	}
	char buf[1024];
	/* OFF: base persis, roster tanpa ketiganya */
	test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     !repatch_dlc_merged_ok &&
	     !fb_session_char_ok(30) && !fb_session_char_ok(29) &&
	     !fb_session_char_ok(26) && fb_session_char_ok(27);
	printf("%s dlc-sonsaku/ayane/rin OFF base persis, roster tanpa 26/29/30\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* ON: 18+18+20 + Wedding, merged tetap 59 (nol append),
	 * remap 22->6 24->7 26->9 30->10 31->11 33->12 */
	test_dlc_patch_costume = 1; repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     repatch_dlc_merged_ok &&
	     fb_session_char_ok(30) && fb_session_char_ok(29) &&
	     fb_session_char_ok(26) &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 6) == 22 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 7) == 24 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 9) == 26 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 10) == 30 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 11) == 31 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 12) == 33 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 8) == -1;
	{
		size_t mlen; uint8_t *m = repatch_read_file(buf, 1u << 20, &mlen);
		ok = ok && m && repatch_rd32(m + 4) == 59;
		static const struct { const char *name; int guest; } want[] = {
			{ "Model/Costume/Ninja/29_00_H.cat", 12 },
			{ "Model/Costume/Ninja/28_00_H.cat", 9 },
			{ "Model/Costume/Uniform/26_00_H.cat", 6 },
			{ "Model/Costume/Ninja/26_00_H.cat", 6 },
			{ "Binary/Param/Player/pl30_param1.bin", 10 },
			{ "Binary/Param/Player/pl29_param1.bin", 10 },
			{ "Binary/Param/Player/pl26_param1.bin", 10 },
			{ "sound/pl26.acb", 7 },
			{ "Model/Costume/FreeCos/72_00_H.cat", 11 },
		};
		for (size_t w = 0; w < sizeof want / sizeof *want; w++) {
			int found = 0;
			if (m) for (uint32_t i = 0; i < repatch_rd32(m + 4); i++) {
				const char *nm = (char *)m +
					repatch_rd32(m + 8 + (size_t)i * 8);
				const uint32_t val =
					repatch_rd32(m + 12 + (size_t)i * 8);
				if (!strcmp(nm, want[w].name))
					found = (int)((val >> 8) & 0xff) == want[w].guest;
			}
			ok = ok && found;
		}
		free(m);
		/* kandidat anim397 terpisah per karakter: ukuran/A/cache */
		static const struct { int kind, chunk, a; const char *cache; }
		anim_want[3] = {
			{ 0, 33, 2, ".dlc-sonsaku-pl30-anim397.bin" },
			{ 1, 26, 3, ".dlc-ayane-pl29-anim397.bin" },
			{ 2, 22, 4, ".dlc-rin-pl26-anim397.bin" },
		};
		for (int w = 0; w < 3; w++) {
			SarEnt *ae_ent = 0;
			for (int i = 0; i < n_ent; i++)
				if (ents[i].kind == anim_want[w].kind &&
				    strstr(ents[i].name, "_anim.bin"))
					ae_ent = &ents[i];
			RepatchChunkEntry *ae = 0;
			for (int i = 0; i < repatch_chunk_n; i++)
				if (repatch_chunk_entries[i].chunk == ae_ent->chunk &&
				    repatch_chunk_entries[i].index == ae_ent->index)
					ae = &repatch_chunk_entries[i];
			ok = ok && ae &&
			     ae->file_size == (uint64_t)ae_ent->size - 660 &&
			     ae->orig_size == (uint64_t)ae_ent->size &&
			     strstr(ae->path, anim_want[w].cache);
			if (ae) {
				char rel[128], out[32] = {0};
				snprintf(rel, sizeof rel,
				         "repatch/00-update/tpk/Chunk%02d.tpk",
				         anim_want[w].chunk);
				const int n = chunk_read(rel, ae->off, 20, out);
				ok = ok && n == 20 &&
				     repatch_rd32((uint8_t *)out + 4) == 397 &&
				     repatch_rd32((uint8_t *)out + 8) ==
				             (uint32_t)anim_want[w].a;
			}
		}
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk10.tpk", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "/00-update/tpk/Chunk30.tpk");
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk11.tpk", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "/00-update/tpk/Chunk31.tpk");
		snprintf(buf, sizeof buf, "%s/app0/tpk/Chunk12.tpk", chunk_fs);
		ok = ok && repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     strstr(buf, "/00-update/tpk/Chunk33.tpk");
	}
	printf("%s dlc-sonsaku/ayane/rin ON 18+18+20+Wedding merged59 nol-append remap30->10/31->11/33->12 anim397 terpisah\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* ACB Ayane rusak: Ayane saja batal, Sonsaku/Rin/Wedding jalan */
	{
		SarEnt *acb = 0;
		for (int i = 0; i < n_ent; i++)
			if (!strcmp(ents[i].name, "sound/pl29.acb")) acb = &ents[i];
		ptpk[2][acb->off] = 'X';   /* slot chunk26 */
		putn("sarfs/repatch/00-update/tpk/Chunk26.tpk",
		     ptpk[2], ptpk_len[2]);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     !fb_session_char_ok(29) && fb_session_char_ok(30) &&
		     fb_session_char_ok(26) &&
		     repatch_dlc_guest_chunk_patch(chunk_fs, 11) == 33 &&
		     repatch_dlc_guest_chunk_patch(chunk_fs, 10) == 31;
		printf("%s dlc-ayane acb rusak: Ayane batal, Sonsaku/Rin/Wedding jalan\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		ptpk[2][acb->off] = '@';
		putn("sarfs/repatch/00-update/tpk/Chunk26.tpk",
		     ptpk[2], ptpk_len[2]);
	}
	/* param Sonsaku append (slot base absen): Sonsaku batal */
	{
		char *hit = memmem(base_fn, base_fn_len, "pl30_param1.bin", 15);
		memcpy(hit, "pl30_param9.bin", 15);
		putn("sarfs/app0/Fnames/filename.bin", base_fn, base_fn_len);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     !fb_session_char_ok(30) && fb_session_char_ok(29) &&
		     fb_session_char_ok(26);
		printf("%s dlc-sonsaku param append: Sonsaku batal, Ayane/Rin jalan\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		memcpy(hit, "pl30_param1.bin", 15);
		putn("sarfs/app0/Fnames/filename.bin", base_fn, base_fn_len);
	}
	/* vc211 mod Uniform26 tidak aman: Rin tetap siap */
	put("sarfs/repatch/010-user/Model/Costume/Uniform/26_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(26) && fb_session_char_ok(30) &&
	     fb_session_char_ok(29) &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 11) == 31 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 12) == 33;
	printf("%s dlc-rin mod Uniform26 tidak aman ON: Rin/Sonsaku/Ayane/Wedding siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p,
	           "%s/repatch/010-user/Model/Costume/Uniform/26_00_H.cat",
	           chunk_fs);
	  unlink(p); }
	/* vc211 mod Ninja29 tidak aman: Sonsaku tetap siap */
	put("sarfs/repatch/010-user/Model/Costume/Ninja/29_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(30) && fb_session_char_ok(29) &&
	     fb_session_char_ok(26);
	printf("%s dlc-sonsaku mod Ninja29 tidak aman ON: Sonsaku/Ayane/Rin siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p,
	           "%s/repatch/010-user/Model/Costume/Ninja/29_00_H.cat",
	           chunk_fs);
	  unlink(p); }
	/* vc210: mod universal plain (pack-uniform-lain dsb)
	 * menyediakan Uniform26 turunan dummy base ninjacos08_00
	 * (bukan unicos26_00 Rin): tidak membatalkan Rin, baik
	 * mod-nya ON maupun terpasang OFF. vc211 pengganti
	 * sengaja berinternal unicos26_00 ON juga tidak
	 * membatalkan (file teks tidak aman dilewati, patch
	 * core diserve); OFF tidak dihitung (OFF = original). */
	put("sarfs/repatch/010-user/Model/Costume/Uniform/26_00_H.cat",
	    "CAT ninjacos08_00 dummy universal");
	put("sarfs/repatch/010-user/Model/Costume/Uniform/26_00_L.cat",
	    "CAT ninjacos08_00 dummy universal");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(26) && fb_session_char_ok(30) &&
	     fb_session_char_ok(29);
	printf("%s dlc-rin Uniform26 dummy universal ON: Rin tetap siap, Sonsaku/Ayane jalan\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	put("sarfs/repatch/010-user/Model/Costume/Uniform/26_00_H.cat",
	    "CAT unicos26_00 pengganti sengaja");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(26) && fb_session_char_ok(30) &&
	     fb_session_char_ok(29);
	printf("%s dlc-rin Uniform26 unicos26_00 sengaja ON: Rin tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	put("sarfs/repatch/010-user.off", "");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(26) && fb_session_char_ok(30) &&
	     fb_session_char_ok(29);
	printf("%s dlc-rin mod pengganti terpasang OFF: Rin siap (OFF=original)\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/010-user.off", chunk_fs);
	  unlink(p);
	  snprintf(p, sizeof p,
	           "%s/repatch/010-user/Model/Costume/Uniform/26_00_H.cat",
	           chunk_fs);
	  unlink(p);
	  snprintf(p, sizeof p,
	           "%s/repatch/010-user/Model/Costume/Uniform/26_00_L.cat",
	           chunk_fs);
	  unlink(p); }
	/* pulih ON bertiga, lalu OFF roster bersih */
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(30) && fb_session_char_ok(29) &&
	     fb_session_char_ok(26);
	printf("%s dlc-sonsaku/ayane/rin pulih ON bertiga siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	test_dlc_patch_costume = 0;
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     !repatch_dlc_merged_ok &&
	     !fb_session_char_ok(30) && !fb_session_char_ok(29) &&
	     !fb_session_char_ok(26);
	printf("%s dlc-sonsaku/ayane/rin OFF lagi: base persis roster bersih\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
}

static void dlc_daidoji_kanu_naraku_kagura_test(void) {
	/* unit: kategori exact-name + penolakan varian/mapping */
	int ok = REPATCH_DLC_DAIDOJI_N == 20 &&
	         REPATCH_DLC_KANU_N == 18 &&
	         REPATCH_DLC_NARAKU_N == 18 &&
	         REPATCH_DLC_KAGURA_N == 16;
	for (int i = 0; i < REPATCH_DLC_DAIDOJI_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_daidoji_paths[i]) ==
		           REPATCH_DLC_DAIDOJI;
	for (int i = 0; i < REPATCH_DLC_KANU_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_kanu_paths[i]) ==
		           REPATCH_DLC_KANU;
	for (int i = 0; i < REPATCH_DLC_NARAKU_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_naraku_paths[i]) ==
		           REPATCH_DLC_NARAKU;
	for (int i = 0; i < REPATCH_DLC_KAGURA_N; i++)
		ok = ok && repatch_dlc_category(repatch_dlc_kagura_paths[i]) ==
		           REPATCH_DLC_KAGURA;
	static const char *deny[] = {
		"Model/Costume/Ninja/32_00_H.cat",
		"Model/Costume/Ninja/33_00_H.cat",
		"Model/Costume/Uniform/32_00_H.cat",
		"Model/Costume/Uniform/33_00_H.cat",
		"Model/Costume/Uniform/34_00_H.cat",
		"Model/Costume/Uniform/31_00_H.cat",
		"Model/Costume/Ninja/25_01_H.cat",
		"Model/Costume/Ninja/31_01_H.cat",
		"Model/Playable/pl25_01/pl25_01_H.cat",
		"Model/Playable/pl32_01/pl32_01_H.cat",
		"Model/Playable/pl33_01/pl33_01_H.cat",
		"Model/Playable/pl34_01/pl34_01_H.cat",
		"Model/Playable/hr33/hr33_H.cat",
		"Model/Playable/hr34/hr34_H.cat",
		"Placement/pl25/ac000.cat", "Placement/pl32/ac000.cat",
		"Placement/pl33/ac000.cat", "Placement/pl34/ac000.cat",
		"Ui/act_pl25_tex.cat", "Ui/act_pl32_tex.cat",
		"Ui/advtex_pl33.cat", "Ui/advtex_pl34.cat",
		"sound/pl25_vstr_system.acb", "sound/pl32_vstr_system.acb",
		"sound/pl33_vstr_system.acb", "sound/pl34_vstr_system.acb",
		"sound/pl25.awb", "sound/pl32.awb", "sound/pl33.awb",
		"sound/pl34.awb",
	};
	for (size_t i = 0; i < sizeof deny / sizeof *deny; i++)
		ok = ok && repatch_dlc_category(deny[i]) == REPATCH_DLC_NONE;
	/* mapping Ninja benar + gate kategori fisik tetap tahap A */
	ok = ok &&
	     repatch_dlc_category("Model/Costume/Ninja/25_00_H.cat") ==
	             REPATCH_DLC_DAIDOJI &&
	     repatch_dlc_category("Model/Costume/Ninja/31_00_H.cat") ==
	             REPATCH_DLC_KANU &&
	     repatch_dlc_category("Model/Costume/Ninja/30_00_H.cat") ==
	             REPATCH_DLC_RYOFU &&
	     repatch_dlc_category("Model/Costume/FreeCos/90_00_H.cat") ==
	             REPATCH_DLC_FREECOS &&
	     repatch_dlc_category("Model/Costume/FreeCos/93_00_H.cat") ==
	             REPATCH_DLC_FREECOS &&
	     repatch_dlc_category("Model/Playable/hr85/hr85_H.cat") ==
	             REPATCH_DLC_HR &&
	     repatch_dlc_category("Model/Playable/hr86/hr86_H.cat") ==
	             REPATCH_DLC_HR &&
	     repatch_dlc_category("Ui/act_pl33_tex.cat") ==
	             REPATCH_DLC_NARAKU &&
	     repatch_dlc_category("Ui/chr_ist_1080_pl34.cat") ==
	             REPATCH_DLC_KAGURA &&
	     repatch_dlc_category("Model/Costume/Uniform/27_00_H.cat") ==
	             REPATCH_DLC_NARAKU &&
	     repatch_dlc_category("Model/Costume/Uniform/28_00_H.cat") ==
	             REPATCH_DLC_AYAME &&
	     repatch_dlc_gate_owner("Model/Costume/Uniform/28_00_H.cat") ==
	             REPATCH_DLC_KAGURA &&
	     repatch_dlc_char_override(
	             "Model/Costume/Uniform/27_00_H.cat") &&
	     !strcmp(repatch_dlc_char_override_internal(
	             "Model/Costume/Uniform/27_00_H.cat"),
	             "unicos27_00") &&
	     !strcmp(repatch_dlc_char_override_internal(
	             "Model/Costume/Uniform/28_00_H.cat"),
	             "unicos28_00");
	/* alias id-sama persis, non-alias NULL */
	ok = ok &&
	     !strcmp(repatch_dlc_alias_base(
	             "Binary/Param/Player/pl31_param1.bin"),
	             "Binary/Param/Player/pl31_param2.bin") &&
	     !strcmp(repatch_dlc_alias_base(
	             "Model/Playable/pl32_00/pl32_00_H.cat"),
	             "Model/Playable/pl31_00/pl32_00_H.cat") &&
	     !strcmp(repatch_dlc_alias_base(
	             "Binary/Param/Player/pl32_param1.bin"),
	             "Binary/Param/Player/pl32_param3.bin") &&
	     !strcmp(repatch_dlc_alias_base(
	             "Model/Playable/pl33_00/pl33_00_L.cat"),
	             "Model/Playable/pl32_00/pl33_00_L.cat") &&
	     !strcmp(repatch_dlc_alias_base(
	             "Binary/Param/Player/pl33_param1.bin"),
	             "Binary/Param/Player/pl33_param4.bin") &&
	     !strcmp(repatch_dlc_alias_base(
	             "Model/Playable/pl34_00/pl34_00_H.cat"),
	             "Model/Playable/pl32_00/pl34_00_H.cat") &&
	     !strcmp(repatch_dlc_alias_base(
	             "Binary/Param/Player/pl34_param1.bin"),
	             "Binary/Param/Player/pl34_param5.bin") &&
	     !repatch_dlc_alias_base("Binary/Param/Player/pl25_param1.bin") &&
	     !repatch_dlc_alias_base("Model/Costume/Ninja/31_00_H.cat");
	printf("%s dlc-daidoji/kanu/naraku/kagura kategori exact 20+18+18+16, Ninja25/31+Uniform27 benar, gate hr/FreeCos/Uniform28, alias id-sama\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* unit cosinfo: record kosong Naraku/Kagura -> patch utuh
	 * gated siap; kustom tidak ditimpa; OFF tidak disalin;
	 * Ayame f2/f3 + Wedding master146 regresi sama fixture. */
	{
		const size_t blen = 16 + 35 * 56 + 145 * 8;
		const size_t plen = 16 + 35 * 56 + 173 * 8;
		uint8_t *cb = calloc(1, blen), *cp = calloc(1, plen);
		wr32(cb, 1); wr32(cb + 8, 35); wr32(cb + 12, 145);
		wr32(cp, 1); wr32(cp + 8, 35); wr32(cp + 12, 173);
		for (int pl = 33; pl <= 34; pl++)
			for (int f = 0; f < 28; f++) {
				const uint32_t v = f < 4 ? 0u : f < 14 ? 0xffffu
					: f < 24 ? 2u : f < 27 ? 0xffffu : 0u;
				cb[16 + pl * 56 + f * 2] = v;
				cb[16 + pl * 56 + f * 2 + 1] = v >> 8;
			}
		/* patch pl33 24/164/122/122 f4=76 f14=1 hr85 */
		wr32(cp + 16 + 33 * 56, 24u | 164u << 16);
		wr32(cp + 16 + 33 * 56 + 4, 122u | 122u << 16);
		wr32(cp + 16 + 33 * 56 + 8, 76u | 0xffffu << 16);
		for (int f = 5; f < 14; f++)
			wr32(cp + 16 + 33 * 56 + f * 2, 0xffffu | 0xffffu << 16);
		wr32(cp + 16 + 33 * 56 + 28, 1u | 2u << 16);
		for (int f = 16; f < 24; f += 2)
			wr32(cp + 16 + 33 * 56 + f * 2, 2u | 2u << 16);
		wr32(cp + 16 + 33 * 56 + 48, 85u | 85u << 16);
		wr32(cp + 16 + 33 * 56 + 52, 0xffffu);
		/* patch pl34 25/166/123/123 f4=-1 f14=2 hr86 */
		wr32(cp + 16 + 34 * 56, 25u | 166u << 16);
		wr32(cp + 16 + 34 * 56 + 4, 123u | 123u << 16);
		for (int f = 4; f < 14; f += 2)
			wr32(cp + 16 + 34 * 56 + f * 2, 0xffffu | 0xffffu << 16);
		for (int f = 14; f < 24; f += 2)
			wr32(cp + 16 + 34 * 56 + f * 2, 2u | 2u << 16);
		wr32(cp + 16 + 34 * 56 + 48, 86u | 86u << 16);
		wr32(cp + 16 + 34 * 56 + 52, 0xffffu);
		/* Ayame28 + Wedding master146 regresi */
		wr32(cb + 16 + 28 * 56, 1u | 69u << 16);
		wr32(cp + 16 + 28 * 56, 1u | 69u << 16);
		wr32(cb + 16 + 28 * 56 + 4, 6u | 6u << 16);
		wr32(cp + 16 + 28 * 56 + 4, 124u | 124u << 16);
		char slot_ok[100] = {0}; slot_ok[72] = 1;
		slot_ok[90] = slot_ok[91] = slot_ok[92] = slot_ok[93] = 1;
		wr32(cp + 16 + 35 * 56 + 146 * 8, 0x57454431u);
		size_t olen = 0; int kept = 0, zeroed = 0;
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_naraku_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_kagura_ready_shared, 1,
		                 __ATOMIC_RELEASE);
		uint8_t *co = repatch_dlc_synth_cosinfo(
			cb, blen, cp, plen, slot_ok, &olen, &kept, &zeroed);
		ok = co && kept == 5 &&
		     !memcmp(co + 16 + 33 * 56, cp + 16 + 33 * 56, 56) &&
		     !memcmp(co + 16 + 34 * 56, cp + 16 + 34 * 56, 56) &&
		     repatch_rd32(co + 16 + 28 * 56 + 4) ==
		             (124u | 124u << 16) &&
		     repatch_rd32(co + 16 + 35 * 56 + 146 * 8) == 0x57454431u;
		free(co);
		/* kustom Naraku tidak ditimpa, Kagura tetap disalin */
		wr32(cb + 16 + 33 * 56, 99u | 164u << 16);
		co = repatch_dlc_synth_cosinfo(cb, blen, cp, plen,
		                               slot_ok, &olen, &kept, &zeroed);
		ok = ok && co &&
		     repatch_rd32(co + 16 + 33 * 56) == (99u | 164u << 16) &&
		     !memcmp(co + 16 + 34 * 56, cp + 16 + 34 * 56, 56);
		free(co);
		wr32(cb + 16 + 33 * 56, 0);
		/* belum siap: record kosong tetap kosong */
		__atomic_store_n(&repatch_dlc_naraku_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		__atomic_store_n(&repatch_dlc_kagura_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		co = repatch_dlc_synth_cosinfo(cb, blen, cp, plen,
		                               slot_ok, &olen, &kept, &zeroed);
		ok = ok && co &&
		     repatch_rd32(co + 16 + 33 * 56) == 0 &&
		     repatch_rd32(co + 16 + 34 * 56) == 0;
		free(co); free(cb); free(cp);
		__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0,
		                 __ATOMIC_RELEASE);
		printf("%s dlc-naraku/kagura cosinfo record kosong->patch utuh gated, kustom utuh, OFF kosong, Ayame/Wedding regresi\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* integrasi fixture gabungan Daidoji20+Kanu18+Naraku24+Kagura24+Wedding2+Ayame18 (Uniform28 gate Kagura = 2 dari Ayame20) =106 */
	snprintf(chunk_fs, sizeof chunk_fs, "%s/dknkfs", T);
	typedef struct { const char *name, *base_name;
	                 int chunk, index, size, kind;
	                 int base_chunk, base_index; size_t off; } DkEnt;
	static DkEnt ents[106];
	int n_ent = 0;
	static const int pchunks[8] = {22, 24, 27, 28, 29, 30, 31, 33};
	int next_idx[256] = {0};
	for (int c = 0; c < 256; c++) next_idx[c] = 10;
	int present_idx[2] = {0, 0};
	for (int kind = 0; kind < 6; kind++) {
		static const char *wedding[2] = {
			"Model/Costume/FreeCos/72_00_H.cat",
			"Model/Costume/FreeCos/72_00_L.cat",
		};
		const char *const *paths = kind == 0 ? repatch_dlc_daidoji_paths
			: kind == 1 ? repatch_dlc_kanu_paths
			: kind == 2 ? repatch_dlc_naraku_paths
			: kind == 3 ? repatch_dlc_kagura_paths
			: kind == 4 ? wedding : repatch_dlc_ayame_paths;
		const int np = kind == 0 ? REPATCH_DLC_DAIDOJI_N
			: kind == 1 ? REPATCH_DLC_KANU_N
			: kind == 2 ? REPATCH_DLC_NARAKU_N
			: kind == 3 ? REPATCH_DLC_KAGURA_N
			: kind == 4 ? 2 : REPATCH_DLC_AYAME_N;
		for (int pass = 0; pass < 2; pass++) {
			if (pass == 1 && kind != 2 && kind != 3) break;
			const char *const *pp = pass == 0 ? paths
				: kind == 2 ? repatch_dlc_naraku_gate
				            : repatch_dlc_kagura_gate;
			const int nn = pass == 0 ? np : kind == 2 ? 6 : 8;
			for (int i = 0; i < nn; i++) {
				/* Uniform28 sudah entri gate Kagura;
				 * Ayame fixture menambah 18 sisanya. */
				if (kind == 5 &&
				    strstr(pp[i], "Uniform/28_00"))
					continue;
				DkEnt *e = &ents[n_ent];
				e->name = pp[i]; e->kind = kind;
				const char *alias =
					repatch_dlc_alias_base(e->name);
				e->base_name = alias ? alias : e->name;
				if (kind == 4) e->chunk = 31;
				else if (kind == 5) e->chunk = 24;
				else if (strstr(e->name, "_param1.bin"))
					e->chunk = kind == 0 ? 30 : 24;
				else if (kind == 0)
					e->chunk = strstr(e->name, "hr25") ? 30
						: strstr(e->name, "Uniform/25") ? 24
						: strstr(e->name, "Ninja/25") ? 28
						: strstr(e->name, "_act.cat") ? 27
						: 22;
				else if (kind == 1)
					e->chunk = strstr(e->name, "Motion/") ||
					           strstr(e->name, "effect/") ||
					           strstr(e->name, "_anim") ||
					           strstr(e->name, "_attack") ||
					           strstr(e->name, "_ai") ? 27 : 33;
				else if (kind == 2)
					e->chunk = strstr(e->name, "_act.cat") ||
					           strstr(e->name, "_act_vis") ||
					           strstr(e->name, "facemot") ||
					           strstr(e->name, "_anim") ||
					           strstr(e->name, ".acb") ? 29 : 28;
				else
					e->chunk = strstr(e->name, "_attack") ||
					           strstr(e->name, ".acb") ? 29 : 28;
				e->index = next_idx[e->chunk]++;
				const int a = kind == 5 ? 2 : 5 + kind;
				e->size = strstr(e->name, "_anim.bin")
					? 7680 + (a - 2) * 724
					: strstr(e->name, "_attack.bin") ||
					  strstr(e->name, "_ai.bin") ||
					  strstr(e->name, ".acb") ? 64
					: strstr(e->name, "_param1.bin") ? 1728
					: 128;
				if (strstr(e->name, "Uniform/25_00")) {
					e->base_chunk = 1;
					e->base_index = present_idx[1]++;
				} else if (!strncasecmp(e->name, "Ui/", 3) ||
				           strstr(e->name, "Uniform/27_00")) {
					e->base_chunk = 0;
					e->base_index = present_idx[0]++;
				} else {
					e->base_chunk = 16;
					e->base_index = 100 + n_ent;
				}
				n_ent++;
			}
		}
	}
	static uint8_t base_fn[16384]; size_t base_fn_len = 0;
	{
		wr32(base_fn, 0x60001); wr32(base_fn + 4, 107);
		size_t at = 8 + 107 * 8;
		for (int i = 0; i < 107; i++) {
			const char *nm = i < 106 ? ents[i].base_name
			                        : "Ui/title.cat";
			const int ch = i < 106 ? ents[i].base_chunk : 0;
			const int ix = i < 106 ? ents[i].base_index
			                      : present_idx[0];
			wr32(base_fn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(base_fn + 12 + (size_t)i * 8,
			     (uint32_t)ix << 16 | (uint32_t)ch << 8);
			const size_t l = strlen(nm) + 1;
			memcpy(base_fn + at, nm, l); at += l;
		}
		base_fn_len = at;
		putn("dknkfs/app0/Fnames/filename.bin", base_fn, at);
		uint8_t bin[16 + 16 * 16] = {0}; wr64(bin + 8, 16);
		for (int i = 0; i < 16; i++) {
			wr64(bin + 16 + (size_t)i * 16, 16);
			wr64(bin + 24 + (size_t)i * 16, (uint64_t)i * 16);
		}
		putn("dknkfs/app0/tpk/Chunk00.bin", bin, sizeof bin);
		putrep("dknkfs/app0/tpk/Chunk00.tpk", 'A', 256);
		putn("dknkfs/app0/tpk/Chunk01.bin", bin, sizeof bin);
		putrep("dknkfs/app0/tpk/Chunk01.tpk", 'D', 256);
	}
	static uint8_t ptpk[8][262144];
	static uint8_t pbin[8][16 + 64 * 16];
	size_t ptpk_len[8] = {0};
	for (int c = 0; c < 8; c++) wr64(pbin[c] + 8, 64);
	for (int i = 0; i < n_ent; i++) {
		DkEnt *e = &ents[i];
		int c = 0; while (pchunks[c] != e->chunk) c++;
		e->off = ptpk_len[c];
		uint8_t *d = ptpk[c] + e->off;
		memset(d, 0, (size_t)e->size);
		const size_t nl = strlen(e->name);
		if (nl > 4 && !strcasecmp(e->name + nl - 4, ".cat")) {
			wr32(d + 4, 1); wr32(d + 12, 64);
			wr32(d + 20, 64); wr32(d + 24, 64);
			memset(d + 64, 'a' + e->kind, 64);
			const char *internal =
				strstr(e->name, "Uniform/25_00") ? "unicos25_00" :
				strstr(e->name, "Uniform/27_00") ? "unicos27_00" :
				strstr(e->name, "Uniform/28_00") ? "unicos28_00" :
				strstr(e->name, "Ninja/25_00") ? "ninjacos25_00" :
				strstr(e->name, "Ninja/27_00") ? "ninjacos28_00" :
				strstr(e->name, "Ninja/31_00") ? "ninjacos32_00" :
				strstr(e->name, "FreeCos/90_00") ? "freecos90_00" :
				strstr(e->name, "FreeCos/91_00") ? "freecos91_00" :
				strstr(e->name, "FreeCos/92_00") ? "freecos92_00" :
				strstr(e->name, "FreeCos/93_00") ? "freecos93_00" :
				strstr(e->name, "act_pl33") ? "aui_tex_face33" :
				strstr(e->name, "chr_ist_1080_pl33") ? "adv_wdn_big_pl33" :
				strstr(e->name, "act_pl34") ? "aui_tex_face34" :
				strstr(e->name, "chr_ist_1080_pl34") ? "adv_wdn_big_pl34" : 0;
			if (internal) {
				memcpy(d + 80, internal, strlen(internal));
				memcpy(d + 104, "BRK3", 4);
				memcpy(d + 112, "BRKS", 4);
			}
		} else if (strstr(e->name, "_anim.bin")) {
			const int a = e->kind == 5 ? 2 : 5 + e->kind;
			wr32(d, 104); wr32(d + 4, 452);
			wr32(d + 8, (uint32_t)a); wr32(d + 12, 1); wr32(d + 16, 1);
			for (int k = 0; k < a; k++) wr32(d + 20 + (size_t)k * 4, 1);
			const size_t t2 = 20 + 452 * 4 + (size_t)a * 724;
			wr32(d + t2 + 5 * 4, 1);
			const size_t t3 = t2 + 452 * 4 + 772;
			wr32(d + t3 + 9 * 4, 1);
		} else if (strstr(e->name, "_attack.bin")) wr32(d, 103);
		else if (strstr(e->name, "_ai.bin")) wr32(d, 101);
		else if (strstr(e->name, ".acb")) memcpy(d, "@UTF", 4);
		wr64(pbin[c] + 16 + (size_t)e->index * 16, (uint64_t)e->size);
		wr64(pbin[c] + 24 + (size_t)e->index * 16, e->off);
		ptpk_len[c] += (size_t)e->size;
	}
	for (int c = 0; c < 8; c++) {
		char rel[128];
		snprintf(rel, sizeof rel,
		         "dknkfs/repatch/00-update/tpk/Chunk%02d.bin", pchunks[c]);
		putn(rel, pbin[c], sizeof pbin[c]);
		snprintf(rel, sizeof rel,
		         "dknkfs/repatch/00-update/tpk/Chunk%02d.tpk", pchunks[c]);
		putn(rel, ptpk[c], ptpk_len[c]);
	}
	{
		uint8_t pfn[16384] = {0};
		wr32(pfn, 0x150001); wr32(pfn + 4, 106);
		size_t at = 8 + 106 * 8;
		for (int i = 0; i < 106; i++) {
			wr32(pfn + 8 + (size_t)i * 8, (uint32_t)at);
			wr32(pfn + 12 + (size_t)i * 8,
			     (uint32_t)ents[i].index << 16 |
			     (uint32_t)ents[i].chunk << 8 | 0xffu);
			const size_t l = strlen(ents[i].name) + 1;
			memcpy(pfn + at, ents[i].name, l); at += l;
		}
		putn("dknkfs/repatch/00-update/Fnames/filename.bin", pfn, at);
	}
	char buf[1024];
	test_dlc_patch_costume = 0; unsetenv("RECOMP_DLC_PATCH_COSTUME");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     !repatch_dlc_merged_ok &&
	     !fb_session_char_ok(25) && !fb_session_char_ok(32) &&
	     !fb_session_char_ok(33) && !fb_session_char_ok(34) &&
	     !fb_session_char_ok(28) && fb_session_char_ok(27);
	printf("%s dlc-daidoji/kanu/naraku/kagura OFF base persis, roster tanpa 25/32/33/34\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* ON: merged tetap 107 nol append, remap fixture
	 * 22->6 24->7 27->9 28->10 29->11 30->12 31->13 33->14 */
	test_dlc_patch_costume = 1; repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     repatch_dlc_merged_ok &&
	     fb_session_char_ok(25) && fb_session_char_ok(32) &&
	     fb_session_char_ok(33) && fb_session_char_ok(34) &&
	     fb_session_char_ok(28) &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 6) == 22 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 7) == 24 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 9) == 27 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 10) == 28 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 11) == 29 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 12) == 30 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 13) == 31 &&
	     repatch_dlc_guest_chunk_patch(chunk_fs, 14) == 33;
	{
		size_t mlen; uint8_t *m = repatch_read_file(buf, 1u << 20, &mlen);
		ok = ok && m && repatch_rd32(m + 4) == 107;
		static const struct { const char *name; int guest; } want[] = {
			{ "Model/Costume/Uniform/25_00_H.cat", 7 },
			{ "Model/Costume/Ninja/25_00_H.cat", 10 },
			{ "Model/Costume/Ninja/31_00_H.cat", 14 },
			{ "Model/Playable/pl31_00/pl32_00_H.cat", 14 },
			{ "Binary/Param/Player/pl32_param3.bin", 7 },
			{ "Model/Playable/pl32_00/pl33_00_H.cat", 10 },
			{ "Binary/Param/Player/pl33_param4.bin", 7 },
			{ "Model/Costume/Uniform/27_00_H.cat", 10 },
			{ "Model/Costume/Uniform/28_00_H.cat", 10 },
			{ "Model/Costume/FreeCos/90_00_H.cat", 10 },
			{ "Model/Playable/hr85/hr85_H.cat", 10 },
			{ "Ui/act_pl33_tex.cat", 10 },
			{ "Model/Playable/pl32_00/pl34_00_H.cat", 10 },
			{ "Binary/Param/Player/pl34_param5.bin", 7 },
			{ "Model/Costume/FreeCos/92_00_H.cat", 10 },
			{ "Model/Playable/hr86/hr86_H.cat", 10 },
			{ "Ui/chr_ist_1080_pl34.cat", 10 },
			{ "Model/Costume/FreeCos/72_00_H.cat", 13 },
		};
		for (size_t w = 0; w < sizeof want / sizeof *want; w++) {
			int found = 0;
			if (m) for (uint32_t i = 0; i < repatch_rd32(m + 4); i++) {
				const char *nm = (char *)m +
					repatch_rd32(m + 8 + (size_t)i * 8);
				const uint32_t val =
					repatch_rd32(m + 12 + (size_t)i * 8);
				if (!strcmp(nm, want[w].name))
					found = (int)((val >> 8) & 0xff) == want[w].guest;
			}
			ok = ok && found;
		}
		free(m);
		static const struct { int kind, a; const char *cache; }
		anim_want[4] = {
			{ 0, 5, ".dlc-daidoji-pl25-anim397.bin" },
			{ 1, 6, ".dlc-kanu-pl32-anim397.bin" },
			{ 2, 7, ".dlc-naraku-pl33-anim397.bin" },
			{ 3, 8, ".dlc-kagura-pl34-anim397.bin" },
		};
		for (int w = 0; w < 4; w++) {
			DkEnt *ae_ent = 0;
			for (int i = 0; i < n_ent; i++)
				if (ents[i].kind == anim_want[w].kind &&
				    strstr(ents[i].name, "_anim.bin"))
					ae_ent = &ents[i];
			RepatchChunkEntry *ae = 0;
			for (int i = 0; i < repatch_chunk_n; i++)
				if (repatch_chunk_entries[i].chunk == ae_ent->chunk &&
				    repatch_chunk_entries[i].index == ae_ent->index)
					ae = &repatch_chunk_entries[i];
			ok = ok && ae &&
			     ae->file_size == (uint64_t)ae_ent->size - 660 &&
			     ae->orig_size == (uint64_t)ae_ent->size &&
			     strstr(ae->path, anim_want[w].cache);
			if (ae) {
				char rel[128], out[32] = {0};
				snprintf(rel, sizeof rel,
				         "repatch/00-update/tpk/Chunk%02d.tpk",
				         ae_ent->chunk);
				const int n = chunk_read(rel, ae->off, 20, out);
				ok = ok && n == 20 &&
				     repatch_rd32((uint8_t *)out + 4) == 397 &&
				     repatch_rd32((uint8_t *)out + 8) ==
				             (uint32_t)anim_want[w].a;
			}
		}
	}
	printf("%s dlc-daidoji/kanu/naraku/kagura ON 20+18+24+24+Wedding+Ayame18 merged107 nol-append alias replace anim397 terpisah\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	/* dummy universal Uniform25 tidak membatalkan Daidoji
	 * (fix Rin vc210); vc211 pengganti sengaja unicos25
	 * juga tidak membatalkan (overlay file itu saja) */
	put("dknkfs/repatch/010-user/Model/Costume/Uniform/25_00_H.cat",
	    "CAT ninjacos08_00 dummy universal");
	put("dknkfs/repatch/010-user/Model/Costume/Uniform/25_00_L.cat",
	    "CAT ninjacos08_00 dummy universal");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(25) && fb_session_char_ok(32) &&
	     fb_session_char_ok(33) && fb_session_char_ok(34);
	printf("%s dlc-daidoji Uniform25 dummy universal ON: Daidoji tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	put("dknkfs/repatch/010-user/Model/Costume/Uniform/25_00_H.cat",
	    "CAT unicos25_00 pengganti sengaja");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(25) && fb_session_char_ok(32) &&
	     fb_session_char_ok(33) && fb_session_char_ok(34);
	printf("%s dlc-daidoji Uniform25 unicos25_00 sengaja ON: Daidoji tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/010-user/Model/Costume/Uniform/25_00_H.cat", chunk_fs); unlink(p);
	  snprintf(p, sizeof p, "%s/repatch/010-user/Model/Costume/Uniform/25_00_L.cat", chunk_fs); unlink(p); }
	/* vc211 mod nama alias base face Kan'u tidak aman: tetap siap */
	put("dknkfs/repatch/010-user/Model/Playable/pl31_00/pl32_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(32) && fb_session_char_ok(25) &&
	     fb_session_char_ok(33) && fb_session_char_ok(34);
	printf("%s dlc-kanu mod nama alias base tidak aman ON: Kan'u tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/010-user/Model/Playable/pl31_00/pl32_00_H.cat", chunk_fs); unlink(p); }
	/* vc211 mod nama patch face Naraku tidak aman: tetap siap */
	put("dknkfs/repatch/010-user/Model/Playable/pl33_00/pl33_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(33) && fb_session_char_ok(34) &&
	     fb_session_char_ok(25) && fb_session_char_ok(32);
	printf("%s dlc-naraku mod nama patch face tidak aman ON: Naraku tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/010-user/Model/Playable/pl33_00/pl33_00_H.cat", chunk_fs); unlink(p); }
	/* slot alias param Kan'u absen: append -> Kan'u batal */
	{
		char *hit = memmem(base_fn, base_fn_len, "pl32_param3.bin", 15);
		memcpy(hit, "pl32_param9.bin", 15);
		putn("dknkfs/app0/Fnames/filename.bin", base_fn, base_fn_len);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     !fb_session_char_ok(32) && fb_session_char_ok(25) &&
		     fb_session_char_ok(33) && fb_session_char_ok(34);
		printf("%s dlc-kanu slot alias param absen append: Kan'u batal saja\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		memcpy(hit, "pl32_param3.bin", 15);
		putn("dknkfs/app0/Fnames/filename.bin", base_fn, base_fn_len);
	}
	/* vc211 mod gate FreeCos90 tidak aman: Naraku tetap siap */
	put("dknkfs/repatch/010-user/Model/Costume/FreeCos/90_00_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(33) && fb_session_char_ok(34) &&
	     fb_session_char_ok(25) && fb_session_char_ok(32);
	printf("%s dlc-naraku mod gate FreeCos90 tidak aman ON: Naraku tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/010-user/Model/Costume/FreeCos/90_00_H.cat", chunk_fs); unlink(p); }
	/* vc211 mod gate hr86 tidak aman: Kagura tetap siap */
	put("dknkfs/repatch/010-user/Model/Playable/hr86/hr86_H.cat",
	    "USER");
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(34) && fb_session_char_ok(33) &&
	     fb_session_char_ok(25) && fb_session_char_ok(32);
	printf("%s dlc-kagura mod gate hr86 tidak aman ON: Kagura tetap siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	{ char p[1024];
	  snprintf(p, sizeof p, "%s/repatch/010-user/Model/Playable/hr86/hr86_H.cat", chunk_fs); unlink(p); }
	/* vc211 Miyabi-like: mod ON memasok Ui/act_pl33/34_tex
	 * valid saja (log HP 15/16 batal). Naraku/Kagura tetap
	 * siap, byte Ui mod menang slot patch. */
	{
		for (int w = 0; w < 2; w++) {
			uint8_t ui[128] = {0};
			wr32(ui + 4, 1); wr32(ui + 12, 64);
			wr32(ui + 20, 64); wr32(ui + 24, 64);
			memset(ui + 64, 'm', 64);
			memcpy(ui + 80, w ? "aui_tex_face34"
			                  : "aui_tex_face33", 14);
			ui[120] = 'M';
			char rel[160];
			snprintf(rel, sizeof rel,
			         "dknkfs/repatch/040-miyabi/Ui/act_pl%d_tex.cat",
			         w ? 34 : 33);
			putn(rel, ui, sizeof ui);
		}
		repatch_reload();
		snprintf(buf, sizeof buf,
		         "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     fb_session_char_ok(33) && fb_session_char_ok(34) &&
		     fb_session_char_ok(25) && fb_session_char_ok(32);
		for (int w = 0; w < 2 && ok; w++) {
			DkEnt *ue = 0;
			char want[64];
			snprintf(want, sizeof want,
			         "Ui/act_pl%d_tex.cat", w ? 34 : 33);
			for (int i = 0; i < n_ent; i++)
				if (!strcmp(ents[i].name, want))
					ue = &ents[i];
			char rel[128], out[256];
			snprintf(rel, sizeof rel,
			         "repatch/00-update/tpk/Chunk%02d.tpk",
			         ue ? ue->chunk : -1);
			const int n = ue ? chunk_read(rel, ue->off,
			                              128, out) : -1;
			ok = ok && n == 128 && out[120] == 'M';
		}
		printf("%s dlc-naraku/kagura Ui act mod ON: tetap siap, byte Ui mod menang\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		put("dknkfs/repatch/040-miyabi.off", "");
		repatch_reload();
		snprintf(buf, sizeof buf,
		         "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     fb_session_char_ok(33) && fb_session_char_ok(34);
		printf("%s dlc-naraku/kagura Ui act mod OFF: tetap siap patch core\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* Ui NK salinan karakter lain (terbukti mod Miyabi+Kaos
	 * v0.3: act_pl33/34 byte-identik act_pl32, internal
	 * aui_tex_face32): kandidat mod dilewati, byte patch
	 * face33/34 diserve, Naraku/Kagura tetap siap. */
	{
		{ char pth[1024];
		  snprintf(pth, sizeof pth,
		           "%s/repatch/040-miyabi.off", chunk_fs);
		  unlink(pth); }
		for (int w = 0; w < 2; w++) {
			uint8_t ui[128] = {0};
			wr32(ui + 4, 1); wr32(ui + 12, 64);
			wr32(ui + 20, 64); wr32(ui + 24, 64);
			memset(ui + 64, 'm', 64);
			memcpy(ui + 80, "aui_tex_face32", 14);
			ui[120] = 'M';
			char rel[160];
			snprintf(rel, sizeof rel,
			         "dknkfs/repatch/040-miyabi/Ui/act_pl%d_tex.cat",
			         w ? 34 : 33);
			putn(rel, ui, sizeof ui);
		}
		repatch_reload();
		snprintf(buf, sizeof buf,
		         "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     fb_session_char_ok(33) && fb_session_char_ok(34);
		for (int w = 0; w < 2 && ok; w++) {
			DkEnt *ue = 0;
			char want[64], face[32];
			snprintf(want, sizeof want,
			         "Ui/act_pl%d_tex.cat", w ? 34 : 33);
			snprintf(face, sizeof face, "aui_tex_face%d",
			         w ? 34 : 33);
			for (int i = 0; i < n_ent; i++)
				if (!strcmp(ents[i].name, want))
					ue = &ents[i];
			char rel[128], out[256];
			snprintf(rel, sizeof rel,
			         "repatch/00-update/tpk/Chunk%02d.tpk",
			         ue ? ue->chunk : -1);
			const int n = ue ? chunk_read(rel, ue->off,
			                              128, out) : -1;
			ok = ok && n == 128 && out[120] != 'M' &&
			     !memcmp(out + 80, face, strlen(face));
		}
		printf("%s dlc-naraku/kagura Ui act salinan face32: patch face33/34 diserve, tetap siap\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
	}
	/* ACB Kagura rusak: Kagura batal saja */
	{
		DkEnt *acb = 0;
		for (int i = 0; i < n_ent; i++)
			if (!strcmp(ents[i].name, "sound/pl34.acb")) acb = &ents[i];
		int c = 0; while (pchunks[c] != acb->chunk) c++;
		ptpk[c][acb->off] = 'X';
		char rel[128];
		snprintf(rel, sizeof rel,
		         "dknkfs/repatch/00-update/tpk/Chunk%02d.tpk", acb->chunk);
		putn(rel, ptpk[c], ptpk_len[c]);
		repatch_reload();
		snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
		ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
		     !fb_session_char_ok(34) && fb_session_char_ok(33) &&
		     fb_session_char_ok(25) && fb_session_char_ok(32);
		printf("%s dlc-kagura acb rusak: Kagura batal saja\n",
		       ok ? "ok  " : "FAIL"); fails += !ok;
		ptpk[c][acb->off] = '@';
		putn(rel, ptpk[c], ptpk_len[c]);
	}
	/* pulih ON, lalu OFF roster bersih */
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 1 &&
	     fb_session_char_ok(25) && fb_session_char_ok(32) &&
	     fb_session_char_ok(33) && fb_session_char_ok(34);
	printf("%s dlc-daidoji/kanu/naraku/kagura pulih ON semua siap\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
	test_dlc_patch_costume = 0;
	repatch_reload();
	snprintf(buf, sizeof buf, "%s/app0/Fnames/filename.bin", chunk_fs);
	ok = repatch_apply(buf, sizeof buf, chunk_fs, 0) == 0 &&
	     !repatch_dlc_merged_ok &&
	     !fb_session_char_ok(25) && !fb_session_char_ok(32) &&
	     !fb_session_char_ok(33) && !fb_session_char_ok(34);
	printf("%s dlc-daidoji/kanu/naraku/kagura OFF lagi: base persis roster bersih\n",
	       ok ? "ok  " : "FAIL"); fails += !ok;
}

/* Gate daleman _06 Yoruichi (2026-12-23): dummy hanya konteks
 * pl31+body Yoruichi; Ayane29/Sonsaku30/Kan'u32/base style6,
 * toggle Ryofu, konteks kosong = original; path/mod lain
 * bukan urusan gate (-1, serve lama persis). */
static void daleman_gate_test(void) {
	static const struct { const char *mod, *rel; int ctx, body, want; }
	cases[] = {
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_06_H.cat", 31, 1, 1},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/05_06_L.cat", 31, 1, 1},
		{"020-yoruichi-jari-act", "Model/Costume/Bura/04_06_H.cat", 31, 1, 1},
		{"020-yoruichi-jari-act", "Model/Costume/Bura/00_06_L.cat", 31, 1, 1},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_06_H.cat", 29, 1, 0},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_06_H.cat", 30, 1, 0},
		{"020-yoruichi-jari-act", "Model/Costume/Bura/00_06_H.cat", 32, 1, 0},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_06_H.cat", 0, 1, 0},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_06_H.cat", 31, 0, 0},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_06_H.cat", -1, 1, 0},
		{"020-yoruichi-jari-act", "Model/Costume/Swim/00_02_H.cat", 31, 1, -1},
		{"020-yoruichi-jari-act", "Model/Costume/Bura/05_06_H.cat", 31, 1, -1},
		{"020-yoruichi-jari-act", "Model/Costume/Ninja/30_00_H.cat", 31, 1, -1},
		{"010-miyabi", "Model/Costume/Swim/00_06_H.cat", 31, 1, -1},
		{"030-transform-daleman", "Model/Costume/Swim/00_06_H.cat", 29, 1, -1},
	};
	int ok = 1;
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		const int got = repatch_yoruichi_daleman_decide(
			cases[i].mod, cases[i].rel, cases[i].ctx, cases[i].body);
		if (got != cases[i].want) {
			printf("FAIL daleman-gate %s %s ctx=%d body=%d got=%d want=%d\n",
			       cases[i].mod, cases[i].rel, cases[i].ctx,
			       cases[i].body, got, cases[i].want);
			ok = 0;
		}
	}
	/* konteks setter: pl sah disimpan, di luar 0..34 ditolak */
	repatch_daleman_context_set(31);
	ok &= repatch_daleman_context_pl() == 31;
	repatch_daleman_context_set(99);
	ok &= repatch_daleman_context_pl() == 31;
	repatch_daleman_context_set(29);
	ok &= repatch_daleman_context_pl() == 29;
	printf("%s daleman-gate dummy _06 hanya pl31+Yoruichi, style6 lain/toggle Ryofu/kosong original, path/mod lain -1\n",
	       ok ? "ok  " : "FAIL");
	fails += !ok;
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
	/* dlc-voice: AWB loose pl28/pl31/pl30/pl29/pl25/pl26 pasangan
	 * ACB patch terdaftar diserve sempit hanya toggle DLC ON +
	 * karakter siap + AFS2; OFF/belum siap/vstr/karakter lain/
	 * magic rusak = sound-base persis (base pl28/pl31.awb absen
	 * -> not found, base pl25/pl26.awb ada -> AWB base, vstr
	 * pl28/pl25/pl26 pasangan base utuh, ACF tetap base).
	 * Daidoji/Rin vc211: AWB base 86 file tidak koheren dengan
	 * ACB patch (96/89), jadi ON+siap wajib AWB 00-update. */
	/* AFS2 valid: ver1/off4/id2 count1 align32 id0 offset[26,31] */
	static const unsigned char awb28[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','2','8' };
	static const unsigned char awb31[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','3','1' };
	static const unsigned char awb30[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','3','0' };
	static const unsigned char awb29[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','2','9' };
	static const unsigned char awb32[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','3','2' };
	static const unsigned char awb33[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','3','3' };
	static const unsigned char awb34[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','3','4' };
	static const unsigned char awb25[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','2','5' };
	static const unsigned char awb26[31] = {
		'A','F','S','2',1,4,2,0, 1,0,0,0, 32,0,0,0,
		0,0, 26,0,0,0, 31,0,0,0, 'A','W','B','2','6' };
	/* update terpasang lengkap (filename + pasangan chunk
	 * patch): gate update-absent tidak boleh menutup voice
	 * update yang memang ada */
	putrep("fs/repatch/00-update/Fnames/filename.bin", 'f', 16);
	putrep("fs/repatch/00-update/tpk/Chunk22.bin", 'b', 16);
	putrep("fs/repatch/00-update/tpk/Chunk22.tpk", 't', 16);
	putn("fs/repatch/00-update/sound/pl28.awb", awb28, sizeof awb28);
	putn("fs/repatch/00-update/sound/pl31.awb", awb31, sizeof awb31);
	putn("fs/repatch/00-update/sound/pl30.awb", awb30, sizeof awb30);
	putn("fs/repatch/00-update/sound/pl29.awb", awb29, sizeof awb29);
	put("fs/app0/sound/pl26.awb", "BASEAWB26");
	putn("fs/repatch/00-update/sound/pl26.awb", awb26, sizeof awb26);
	putn("fs/repatch/00-update/sound/pl32.awb", awb32, sizeof awb32);
	putn("fs/repatch/00-update/sound/pl33.awb", awb33, sizeof awb33);
	putn("fs/repatch/00-update/sound/pl34.awb", awb34, sizeof awb34);
	put("fs/app0/sound/pl25.awb", "BASEAWB25");
	putn("fs/repatch/00-update/sound/pl25.awb", awb25, sizeof awb25);
	put("fs/repatch/00-update/sound/pl32_vstr_system.awb", "AFS2VSTR32");
	put("fs/repatch/00-update/sound/pl33_vstr_system.awb", "AFS2VSTR33");
	put("fs/repatch/00-update/sound/pl34_vstr_system.awb", "AFS2VSTR34");
	put("fs/repatch/00-update/sound/pl30_vstr_system.awb", "AFS2VSTR30");
	put("fs/repatch/00-update/sound/pl29_vstr_system.awb", "AFS2VSTR29");
	put("fs/repatch/00-update/sound/pl31_vstr_system.awb", "AFS2VSTR31");
	put("fs/app0/sound/pl28_vstr_system.awb", "BASEVSTR28");
	put("fs/repatch/00-update/sound/pl28_vstr_system.awb", "AFS2VSTR28");
	put("fs/app0/sound/pl25_vstr_system.awb", "BASEVSTR25");
	put("fs/repatch/00-update/sound/pl25_vstr_system.awb", "AFS2VSTR25");
	put("fs/app0/sound/pl26_vstr_system.awb", "BASEVSTR26");
	put("fs/repatch/00-update/sound/pl26_vstr_system.awb", "AFS2VSTR26");
	__atomic_store_n(&repatch_dlc_ayame_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ayane29_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_rin_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 1, __ATOMIC_RELEASE);
	test_dlc_patch_costume = 0;
	check("dlc-voice toggle OFF: pl31.awb absent", "sound/pl31.awb", "(none)", 0);
	check("dlc-voice toggle OFF: pl30.awb absent", "sound/pl30.awb", "(none)", 0);
	check("dlc-voice toggle OFF: pl32.awb absent", "sound/pl32.awb", "(none)", 0);
	check("dlc-voice toggle OFF: pl33.awb absent", "sound/pl33.awb", "(none)", 0);
	check("dlc-voice toggle OFF: pl34.awb absent", "sound/pl34.awb", "(none)", 0);
	check("dlc-voice toggle OFF: pl25.awb base", "sound/pl25.awb", "BASEAWB25", 0);
	check("dlc-voice toggle OFF: pl26.awb base", "sound/pl26.awb", "BASEAWB26", 0);
	test_dlc_patch_costume = 1;
	__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Ryofu belum siap: absent", "sound/pl31.awb", "(none)", 0);
	__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl31.awb update", "sound/pl31.awb",
	          awb31, sizeof awb31, 1);
	check_bin("dlc-voice ON+siap: pl28.awb update", "sound/pl28.awb",
	          awb28, sizeof awb28, 1);
	__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Sonsaku belum siap: absent", "sound/pl30.awb", "(none)", 0);
	__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl30.awb update", "sound/pl30.awb",
	          awb30, sizeof awb30, 1);
	__atomic_store_n(&repatch_dlc_ayane29_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Ayane belum siap: absent", "sound/pl29.awb", "(none)", 0);
	__atomic_store_n(&repatch_dlc_ayane29_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl29.awb update", "sound/pl29.awb",
	          awb29, sizeof awb29, 1);
	__atomic_store_n(&repatch_dlc_rin_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Rin belum siap: pl26.awb base",
	      "sound/pl26.awb", "BASEAWB26", 0);
	__atomic_store_n(&repatch_dlc_rin_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl26.awb update", "sound/pl26.awb",
	          awb26, sizeof awb26, 1);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Kan'u belum siap: absent", "sound/pl32.awb", "(none)", 0);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl32.awb update", "sound/pl32.awb",
	          awb32, sizeof awb32, 1);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Naraku belum siap: absent", "sound/pl33.awb", "(none)", 0);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl33.awb update", "sound/pl33.awb",
	          awb33, sizeof awb33, 1);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Kagura belum siap: absent", "sound/pl34.awb", "(none)", 0);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl34.awb update", "sound/pl34.awb",
	          awb34, sizeof awb34, 1);
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 0, __ATOMIC_RELEASE);
	check("dlc-voice Daidoji belum siap: pl25.awb base",
	      "sound/pl25.awb", "BASEAWB25", 0);
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 1, __ATOMIC_RELEASE);
	check_bin("dlc-voice ON+siap: pl25.awb update", "sound/pl25.awb",
	          awb25, sizeof awb25, 1);
	check("dlc-voice vstr pl32 tetap ditolak", "sound/pl32_vstr_system.awb", "(none)", 0);
	check("dlc-voice vstr pl33 tetap ditolak", "sound/pl33_vstr_system.awb", "(none)", 0);
	check("dlc-voice vstr pl34 tetap ditolak", "sound/pl34_vstr_system.awb", "(none)", 0);
	check("dlc-voice vstr pl30 tetap ditolak", "sound/pl30_vstr_system.awb", "(none)", 0);
	check("dlc-voice vstr pl29 tetap ditolak", "sound/pl29_vstr_system.awb", "(none)", 0);
	check("dlc-voice vstr pl31 tetap ditolak", "sound/pl31_vstr_system.awb", "(none)", 0);
	check("dlc-voice vstr pl28 pasangan base", "sound/pl28_vstr_system.awb", "BASEVSTR28", 0);
	check("dlc-voice vstr pl25 pasangan base", "sound/pl25_vstr_system.awb", "BASEVSTR25", 0);
	check("dlc-voice vstr pl26 pasangan base", "sound/pl26_vstr_system.awb", "BASEVSTR26", 0);
	check("dlc-voice ACF tetap base", "sound/ps4_ev.acf", "USERACF", 1);
	put("fs/repatch/00-update/sound/pl31.awb", "XXXXAWB31");
	check("dlc-voice magic bukan AFS2 ditolak", "sound/pl31.awb", "(none)", 0);
	{	/* AFS2 terpotong: count89 tapi TOC tidak ada */
		static const unsigned char trunc_awb[16] = {
			'A','F','S','2',1,4,2,0, 89,0,0,0, 32,0,0,0 };
		putn("fs/repatch/00-update/sound/pl31.awb",
		     trunc_awb, sizeof trunc_awb);
		check("dlc-voice AFS2 terpotong ditolak",
		      "sound/pl31.awb", "(none)", 0);
		/* count 0 */
		unsigned char zero_awb[31];
		memcpy(zero_awb, awb31, sizeof zero_awb);
		zero_awb[8] = 0;
		putn("fs/repatch/00-update/sound/pl31.awb",
		     zero_awb, sizeof zero_awb);
		check("dlc-voice AFS2 count0 ditolak",
		      "sound/pl31.awb", "(none)", 0);
		/* offset terakhir melewati ukuran file */
		unsigned char oob_awb[31];
		memcpy(oob_awb, awb31, sizeof oob_awb);
		oob_awb[22] = 0x0f; oob_awb[23] = 0x27; /* 9999 */
		putn("fs/repatch/00-update/sound/pl31.awb",
		     oob_awb, sizeof oob_awb);
		check("dlc-voice AFS2 offset OOB ditolak",
		      "sound/pl31.awb", "(none)", 0);
		/* align bukan pangkat 2 */
		unsigned char align_awb[31];
		memcpy(align_awb, awb31, sizeof align_awb);
		align_awb[12] = 24;
		putn("fs/repatch/00-update/sound/pl31.awb",
		     align_awb, sizeof align_awb);
		check("dlc-voice AFS2 align rusak ditolak",
		      "sound/pl31.awb", "(none)", 0);
	}
	putn("fs/repatch/00-update/sound/pl31.awb", awb31, sizeof awb31);
	put("fs/repatch/010-user/sound/pl31.awb", "USERAWB31");
	check("dlc-voice mod pengguna tetap menang", "sound/pl31.awb", "USERAWB31", 1);
	put("fs/repatch/010-user/sound/pl30.awb", "USERAWB30");
	check("dlc-voice mod pengguna pl30 tetap menang", "sound/pl30.awb", "USERAWB30", 1);
	put("fs/repatch/010-user/sound/pl25.awb", "USERAWB25");
	check("dlc-voice mod pengguna pl25 tetap menang", "sound/pl25.awb", "USERAWB25", 1);
	put("fs/repatch/010-user/sound/pl26.awb", "USERAWB26");
	check("dlc-voice mod pengguna pl26 tetap menang", "sound/pl26.awb", "USERAWB26", 1);
	snprintf(cmd, sizeof cmd, "rm %s/fs/repatch/010-user/sound/pl25.awb", T); if (system(cmd)) {}
	snprintf(cmd, sizeof cmd, "rm %s/fs/repatch/010-user/sound/pl26.awb", T); if (system(cmd)) {}
	snprintf(cmd, sizeof cmd, "rm %s/fs/repatch/010-user/sound/pl30.awb", T); if (system(cmd)) {}
	snprintf(cmd, sizeof cmd, "rm %s/fs/repatch/010-user/sound/pl31.awb", T); if (system(cmd)) {}
	test_dlc_patch_costume = 0;
	__atomic_store_n(&repatch_dlc_ayame_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ryofu_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_sonsaku_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_ayane29_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_rin_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_daidoji_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kanu_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_naraku_ready_shared, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&repatch_dlc_kagura_ready_shared, 0, __ATOMIC_RELEASE);
	daleman_gate_test();
	chunk_test();
	context_test();
	body_test();
	/* compose/brks/brk3/v132/v135/v136: deleted state_patch runtime (v138), #if 0 above */
	freebattle_test();
	patch_test();
	delta_test();
	v194_test();
	evd_test();
	update_absent_gate_test();
	dlc_stagea_test();
	dlc_stageb_test();
	dlc_ayame_ce0002_test();
	dlc_ryofu_param_test();
	dlc_sonsaku_ayane_rin_test();
	dlc_daidoji_kanu_naraku_kagura_test();
	snprintf(cmd, sizeof cmd, "rm -rf %s", T); if (system(cmd)) {}
	if (fails) { printf("%d check(s) failed\n", fails); return 1; }
	printf("repatch_test: all checks passed (mod > update > game; a mod's program refused; per-entry Chunk overlay; v120 context overlay)\n");
	return 0;
}
