/* v158: separate Kurumi (pl19/Ryona) body rows vs Miyabi (pl01/Ikaruga).
 * Synthetic Chunk00 with BOTH ruled mods installed at once:
 *   010-miyabi: Uniform/01_00_L 'M', Ninja/01_00_L 'N', pl01 face 'Y',
 *               context_overlay dressing Uniform01 -> original.
 *   020-kurumi: Uniform/18_00_L 'K' (shared Ryobi slot, claimed via the
 *               mod's pl19 signal), Ninja/19_00_L 'Z', pl19 face 'Q',
 *               wpn19 'P', context_overlay dressing Uniform18 -> original
 *               (mirrors kurumi-ryona-mod-v0.1.zip mod.json).
 * Originals: Uniform01 'I', Ninja01 'C', Uniform18 'R', Ninja19 'D',
 * dress_room 'r', beach_menu 'e', pl01 'H', pl19 'G', wpn19 'W'.
 * All entries same-size (in place) so offsets are the bin offsets.
 * Build: cc -O1 -g -Wall -I ../core kurumi_body_test.c -lpthread -o /tmp/kurumi_body_test */
#include <string.h>
static int t_miyabi_n, t_miyabi_t = 1;          /* defaults Normal Ikaruga, Transform Miyabi */
static int t_kurumi_n = 1, t_kurumi_t = 1;      /* v158 defaults Kurumi full */
static unsigned t_gen = 1;
int settings_int(const char *key, int def) {
	if (!strcmp(key, "miyabi_body_normal")) return t_miyabi_n;
	if (!strcmp(key, "miyabi_body_transform")) return t_miyabi_t;
	if (!strcmp(key, "kurumi_body_normal")) return t_kurumi_n;
	if (!strcmp(key, "kurumi_body_transform")) return t_kurumi_t;
	return def;
}
unsigned settings_gen(void) { return t_gen; }
#include "repatch.h"
#include <assert.h>
#include <fcntl.h>
#include <unistd.h>

static char T[512], chunk_fs[600];
static int fails;
static void putn(const char *rel, const void *data, size_t len) {
	char p[1024]; snprintf(p, sizeof p, "%s/%s", T, rel);
	for (char *q = p + strlen(T) + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(p, 0755); *q = '/'; }
	FILE *f = fopen(p, "wb"); assert(f); assert(fwrite(data, 1, len, f) == len); fclose(f);
}
static void put(const char *rel, const char *data) { putn(rel, data, strlen(data)); }
static void putrep(const char *rel, char ch, int count) { char buf[256]; memset(buf, ch, sizeof buf); putn(rel, buf, (size_t)count); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void wr64(uint8_t *p, uint64_t v) { wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32)); }

enum { U01, N01, U18, N19, DRESS, BEACH, PL01, PL19, WPN19, NENT };
static void fixture(void) {
	static const char *names[NENT] = {
		"Model/Costume/Uniform/01_00_L.cat", "Model/Costume/Ninja/01_00_L.cat",
		"Model/Costume/Uniform/18_00_L.cat", "Model/Costume/Ninja/19_00_L.cat",
		"Ui/dress_room.cat", "Ui/beach_menu.cat",
		"Model/Playable/pl01_00/pl01_00_L.cat", "Model/Playable/pl19_00/pl19_00_L.cat",
		"Model/Playable/wpn19/wpn19_L.cat",
	};
	static const char orig[NENT] = {'I','C','R','D','r','e','H','G','W'};
	uint8_t fn[2048] = {0};
	wr32(fn + 4, NENT);
	size_t at = 8 + (size_t)NENT * 8;
	for (int i = 0; i < NENT; i++) {
		wr32(fn + 8 + (size_t)i * 8, (uint32_t)at);
		wr32(fn + 12 + (size_t)i * 8, (uint32_t)i << 16);   /* chunk 0 */
		const size_t l = strlen(names[i]) + 1; memcpy(fn + at, names[i], l); at += l;
	}
	putn("fs/app0/Fnames/filename.bin", fn, at);
	uint8_t bin[16 + NENT * 16] = {0}; wr64(bin + 8, NENT);
	for (int i = 0; i < NENT; i++) { wr64(bin + 16 + (size_t)i * 16, 8); wr64(bin + 24 + (size_t)i * 16, (uint64_t)i * 8); }
	putn("fs/app0/tpk/Chunk00.bin", bin, sizeof bin);
	char tpk[NENT * 8]; for (int i = 0; i < NENT; i++) memset(tpk + i * 8, orig[i], 8);
	putn("fs/app0/tpk/Chunk00.tpk", tpk, sizeof tpk);
	/* Miyabi ruled mod (pl01) */
	putrep("fs/repatch/010-miyabi/Model/Costume/Uniform/01_00_L.cat", 'M', 8);
	putrep("fs/repatch/010-miyabi/Model/Costume/Ninja/01_00_L.cat", 'N', 8);
	putrep("fs/repatch/010-miyabi/Model/Playable/pl01_00/pl01_00_L.cat", 'Y', 8);
	put("fs/repatch/010-miyabi/mod.json",
	    "{\"name\":\"Miyabi\",\"character\":\"Ikaruga\",\"context_overlay\":{\"dressing_room\":"
	    "{\"Model/Costume/Uniform/01_00_L.cat\":\"original\"}}}");
	/* Kurumi ruled mod (pl19), shape of kurumi-ryona-mod-v0.1.zip */
	putrep("fs/repatch/020-kurumi/Model/Costume/Uniform/18_00_L.cat", 'K', 8);
	putrep("fs/repatch/020-kurumi/Model/Costume/Ninja/19_00_L.cat", 'Z', 8);
	putrep("fs/repatch/020-kurumi/Model/Playable/pl19_00/pl19_00_L.cat", 'Q', 8);
	putrep("fs/repatch/020-kurumi/Model/Playable/wpn19/wpn19_L.cat", 'P', 8);
	put("fs/repatch/020-kurumi/mod.json",
	    "{\"name\":\"Kurumi Ryona\",\"version\":\"0.1\",\"character\":\"Ryona\","
	    "\"context_overlay\":{\"dressing_room\":"
	    "{\"Model/Costume/Uniform/18_00_L.cat\":\"original\"}}}");
	snprintf(chunk_fs, sizeof chunk_fs, "%s/fs", T);
}
static void check(const char *what, int entry, char want) {
	char hp[1024], out[16] = {0};
	snprintf(hp, sizeof hp, "%s/app0/tpk/Chunk00.tpk", chunk_fs);
	int src = -9; const int chunk = repatch_chunk_of_path(chunk_fs, hp, 0, &src);
	const int fd = open(hp, O_RDONLY); assert(fd >= 0);
	ssize_t n = pread(fd, out, 8, (off_t)entry * 8); close(fd);
	if (chunk >= 0 && n > 0) repatch_chunk_overlay(chunk_fs, 0, chunk, src, (uint64_t)entry * 8, out, (size_t)n);
	char want_s[9]; memset(want_s, want, 8); want_s[8] = 0;
	const int ok = n == 8 && !memcmp(out, want_s, 8);
	printf("%s %-52s -> %.8s (want %s)\n", ok ? "ok  " : "FAIL", what, out, want_s);
	if (!ok) fails++;
}
int main(void) {
	char tmpl[] = "/tmp/kurumi-body-test-XXXXXX";
	assert(mkdtemp(tmpl)); snprintf(T, sizeof T, "%s", tmpl);
	fixture();
	repatch_reload();
	/* defaults: Miyabi Normal=Ikaruga Transform=Miyabi; Kurumi full */
	check("default Miyabi Normal = Ikaruga original", U01, 'I');
	check("default Miyabi Transform = Miyabi mod", N01, 'N');
	check("default Kurumi Normal = Kurumi mod (Uniform18)", U18, 'K');
	check("default Kurumi Transform = Kurumi mod (Ninja19)", N19, 'Z');
	check("default Kurumi face = mod", PL19, 'Q');
	check("default Kurumi weapon = mod", WPN19, 'P');
	check("default Miyabi face = mod", PL01, 'Y');
	/* Kurumi rows only: Normal Ryona, Transform Kurumi; Miyabi untouched */
	t_kurumi_n = 0; t_gen++;
	check("kurumi Normal=Ryona original", U18, 'R');
	check("kurumi Normal=Ryona: Transform still Kurumi", N19, 'Z');
	check("kurumi Normal=Ryona: face still Kurumi", PL19, 'Q');
	check("kurumi change does not move Miyabi Normal", U01, 'I');
	check("kurumi change does not move Miyabi Transform", N01, 'N');
	/* full Ryona body, Kurumi head/weapon stay */
	t_kurumi_t = 0; t_gen++;
	check("kurumi full Ryona: Ninja19 original", N19, 'D');
	check("kurumi full Ryona: weapon still Kurumi", WPN19, 'P');
	/* Miyabi rows only: full Miyabi; Kurumi untouched */
	t_miyabi_n = 1; t_miyabi_t = 0; t_gen++;
	check("miyabi Normal=Miyabi mod", U01, 'M');
	check("miyabi Transform=Ikaruga original", N01, 'C');
	check("miyabi change does not move Kurumi Normal", U18, 'R');
	check("miyabi change does not move Kurumi Transform", N19, 'D');
	/* dressing overrides both body choices; exit restores them */
	t_kurumi_n = 1; t_kurumi_t = 1; t_gen++;
	check("enter dressing_room", DRESS, 'r');
	check("dressing Kurumi Uniform18 = original", U18, 'R');
	check("dressing Kurumi Ninja19 = original (auto)", N19, 'D');
	check("dressing Kurumi weapon = original (auto)", WPN19, 'W');
	check("dressing Kurumi face stays mod", PL19, 'Q');
	check("dressing Miyabi Uniform01 = original", U01, 'I');
	check("exit dressing_room", BEACH, 'e');
	check("after exit Kurumi Normal = Kurumi again", U18, 'K');
	check("after exit Kurumi Transform = Kurumi again", N19, 'Z');
	check("after exit Miyabi Normal = Miyabi again", U01, 'M');
	printf("%s (%d fails)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
