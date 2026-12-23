/* fulllog_test.c -- runtime/core/fulllog.c: the structured full log.
 * Covers: lazy init (call before fulllog_init), line format (#seq +ms tid= [cat]),
 * serve dedupe per (kind,path,source) with count in the close summary, miss always
 * written, concurrent lines from threads (no torn/interleaved lines, seq unique),
 * quoting/host-path sanitising, rotation at RECOMP_FULLLOG_MAX_BYTES to
 * fulllog.prev.log, previous session kept as fulllog.prev.log at start, and the
 * RECOMP_FULLLOG=0 kill switch (no file at all). Child modes re-exec this binary
 * because the env is read once per process.
 *
 * Build/run (from this folder):
 *   cc -O1 -g -Wall -Wextra -I ../core fulllog_test.c ../core/fulllog.c -o /tmp/fulllog_test -lpthread && /tmp/fulllog_test
 */
#define _GNU_SOURCE 1
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fulllog.h"

static int fails;
static void check(const char *what, int ok) {
	printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
	if (!ok) fails++;
}
static char *slurp(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	char *b = malloc((size_t)n + 1);
	if (fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return 0; }
	b[n] = 0; fclose(f); return b;
}
static int count_sub(const char *hay, const char *needle) {
	int n = 0; const char *p = hay;
	while (p && (p = strstr(p, needle))) { n++; p += strlen(needle); }
	return n;
}
static void *hammer(void *arg) {
	long id = (long)arg;
	for (int i = 0; i < 50; i++) fulllog_line("io", "hammer thread=%ld i=%d", id, i);
	return 0;
}

static int child(const char *mode) {
	if (!strcmp(mode, "off")) {
		fulllog_line("io", "should not exist");
		fulllog_serve("whole-file", "app0:x", "base", 1, 1, 0);
		return fulllog_enabled() ? 3 : 0;
	}
	if (!strcmp(mode, "cap")) {
		for (int i = 0; i < 400; i++)
			fulllog_line("io", "open guest=\"app0:tpk/Chunk%02d.tpk\" padding=%064d", i % 40, i);
		fulllog_close("cap-test");
		return 0;
	}
	if (!strcmp(mode, "prev")) {
		fulllog_line("boot", "fresh session");
		fulllog_close("prev-test");
		return 0;
	}
	return 2;
}

int main(int argc, char **argv) {
	if (argc > 1) return child(argv[1]);
	char dir[] = "/tmp/fulllog_test_XXXXXX";
	if (!mkdtemp(dir) || chdir(dir)) { perror("mkdtemp/chdir"); return 1; }
	printf("cwd %s\n", dir);

	/* lazy init: no fulllog_init() call before this */
	fulllog_line("io", "open guest=\"app0:tpk/Chunk01.tpk\" flags=0x1 result=0x101 lr=0x81000000");
	check("lazy init creates fulllog.log", access("fulllog.log", F_OK) == 0);
	check("enabled by default", fulllog_enabled() == 1);

	/* serve dedupe: same (kind,path,source) x3 -> one line, count=3 at close;
	 * same path from another source is a different loaded file */
	for (int i = 0; i < 3; i++)
		fulllog_serve("chunk-entry", "Model/Playable/pl01_00/pl01_00_H.cat", "mod:010-test", 1234, 100, "chunk=1 index=7");
	fulllog_serve("chunk-entry", "Model/Playable/pl01_00/pl01_00_H.cat", "original", 1200, 100, "chunk=1 index=7 why=dressing_room");
	fulllog_serve("whole-file", "app0:Fnames/filename.bin", "base", 999, 999, "host=\"fs/app0/Fnames/filename.bin\"");
	/* miss: always written, never deduped */
	fulllog_miss("chunk-entry", "Model/Nope.cat", "mod:010-test", "why=mod-unreadable");
	fulllog_miss("chunk-entry", "Model/Nope.cat", "mod:010-test", "why=mod-unreadable");
	/* a guest string with a newline/quote must stay one physical line */
	fulllog_line("io", "open guest=\"evil\n#999 forged\" result=0x80010002");

	pthread_t th[4];
	for (long i = 0; i < 4; i++) pthread_create(&th[i], 0, hammer, (void *)i);
	for (int i = 0; i < 4; i++) pthread_join(th[i], 0);

	fulllog_close("test");
	fulllog_close("test-again");   /* idempotent */
	char *log = slurp("fulllog.log");
	check("log readable", log != 0);
	if (log) {
		check("format #seq +ms tid= [cat]", strstr(log, "#1 +") && strstr(log, "ms tid=") && strstr(log, "[boot] fulllog start"));
		check("serve first line once (mod)", count_sub(log, "[serve] kind=chunk-entry path=\"Model/Playable/pl01_00/pl01_00_H.cat\" source=\"mod:010-test\"") == 1);
		check("serve other source separate", count_sub(log, "source=\"original\"") >= 1);
		check("serve summary count=3 bytes=300", strstr(log, "[serve-sum] kind=chunk-entry") &&
		      strstr(log, "source=\"mod:010-test\" count=3 served_bytes=300 size=1234"));
		check("serve aggregate distinct=3 serves=5", strstr(log, "distinct=3 serves=5") != 0);
		check("miss written twice", count_sub(log, "[miss] kind=chunk-entry path=\"Model/Nope.cat\"") == 2);
		check("forged newline neutralised", !strstr(log, "\n#999 forged"));
		check("200 hammer lines, none torn", count_sub(log, "hammer thread=") == 200);
		/* seq strictly increasing, one per line */
		int lines = 0, seq_ok = 1; long prev = 0;
		for (char *p = log; *p; p++) if (*p == '\n') lines++;
		for (char *p = log; p && *p; ) {
			long seq = strtol(p + 1, 0, 10);
			if (*p != '#' || seq != prev + 1) { seq_ok = 0; break; }
			prev = seq;
			p = strchr(p, '\n'); if (p) p++;
		}
		check("seq 1..N consecutive", seq_ok && prev == lines);
		check("exit line last", strstr(log, "[exit] fulllog end why=test") != 0);
		free(log);
	}

	/* quoting / host sanitising */
	char q[256];
	check("fulllog_q escapes quote+newline", !strcmp(fulllog_q("a\"b\nc", q, sizeof q), "a\\\"b\\x0ac"));
	setenv("HOME", "/home/someone", 1);
	check("fulllog_hostq HOME -> ~", !strcmp(fulllog_hostq("/home/someone/game/fs/app0/x", q, sizeof q), "~/game/fs/app0/x"));
	check("fulllog_hostq unknown abs -> last components", !strcmp(fulllog_hostq("/data/user/0/com.example/files/fs/app0/x", q, sizeof q), ".../fs/app0/x"));

	/* child: kill switch */
	char cmd[1024], sub[512];
	snprintf(sub, sizeof sub, "%s/off", dir); mkdir(sub, 0755);
	snprintf(cmd, sizeof cmd, "cd %s && RECOMP_FULLLOG=0 %s off", sub, argv[0][0] == '/' ? argv[0] : "/tmp/fulllog_test");
	/* argv[0] may be relative to the original cwd; the build line above uses /tmp */
	check("RECOMP_FULLLOG=0 child exits 0", system(cmd) == 0);
	snprintf(sub, sizeof sub, "%s/off/fulllog.log", dir);
	check("RECOMP_FULLLOG=0 creates no file", access(sub, F_OK) != 0);

	/* child: cap rotation */
	snprintf(sub, sizeof sub, "%s/cap", dir); mkdir(sub, 0755);
	snprintf(cmd, sizeof cmd, "cd %s && RECOMP_FULLLOG_MAX_BYTES=4096 %s cap", sub, argv[0][0] == '/' ? argv[0] : "/tmp/fulllog_test");
	check("cap child exits 0", system(cmd) == 0);
	snprintf(sub, sizeof sub, "%s/cap/fulllog.prev.log", dir);
	char *prev = slurp(sub);
	check("cap rotation wrote fulllog.prev.log", prev != 0);
	snprintf(sub, sizeof sub, "%s/cap/fulllog.log", dir);
	struct stat st;
	check("cap keeps fulllog.log bounded", stat(sub, &st) == 0 && st.st_size < 8192);
	char *caplog = slurp(sub);
	check("rotation noted in log", (prev && strstr(prev, "rotated at cap")) || (caplog && strstr(caplog, "rotated at cap")));
	free(prev); free(caplog);

	/* child: previous session kept */
	snprintf(sub, sizeof sub, "%s/prev", dir); mkdir(sub, 0755);
	snprintf(cmd, sizeof cmd, "printf 'OLDSESSION\\n' > %s/fulllog.log && cd %s && %s prev",
	         sub, sub, argv[0][0] == '/' ? argv[0] : "/tmp/fulllog_test");
	check("prev child exits 0", system(cmd) == 0);
	snprintf(sub, sizeof sub, "%s/prev/fulllog.prev.log", dir);
	prev = slurp(sub);
	check("previous session in fulllog.prev.log", prev && strstr(prev, "OLDSESSION"));
	free(prev);

	printf("%s (%d failures)\n", fails ? "FAILED" : "all passed", fails);
	return fails != 0;
}
