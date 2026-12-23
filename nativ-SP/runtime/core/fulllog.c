/* fulllog: see fulllog.h. One mutex, one FILE*, flushed per line. Nothing here calls
 * back into io/repatch/kernel, so it is safe under their locks (the Chunk serve path
 * holds repatch_chunk_lock while logging). */
#define _GNU_SOURCE 1   /* syscall(SYS_gettid), strdup, strcasecmp */
#define FULLLOG_IMPLEMENTATION 1
#include "fulllog.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <sys/syscall.h>
#endif
#ifdef _WIN32
#include <windows.h>
#endif

#define FL_CAP_DEFAULT (16ull << 20)
#define FL_SERVE_SLOTS 32768   /* distinct (kind,path,source) kept; overflow is counted, not stored */
#define FL_SUMMARY_MS 60000    /* periodic aggregate serve line */

static pthread_mutex_t fl_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *fl_f;
static int fl_state;           /* 0 uninit, 1 on, -1 off (kill switch or unwritable cwd) */
static uint64_t fl_seq, fl_bytes, fl_cap = FL_CAP_DEFAULT, fl_t0_ms, fl_last_summary_ms;
static int fl_closed;

typedef struct { char *key; char *kind, *path, *source; uint64_t count, bytes, size; } FlServe;
static FlServe fl_serve_tab[FL_SERVE_SLOTS];
static uint64_t fl_serve_distinct, fl_serve_total, fl_serve_bytes, fl_serve_overflow, fl_miss_total;

static uint64_t fl_now_ms(void) {
	struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
static unsigned long fl_tid(void) {
#if defined(__linux__) || defined(__ANDROID__)
	return (unsigned long)syscall(SYS_gettid);
#elif defined(_WIN32)
	return (unsigned long)GetCurrentThreadId();
#else
	return (unsigned long)(uintptr_t)pthread_self();
#endif
}

const char *fulllog_q(const char *in, char *out, size_t n) {
	if (!n) return out;
	if (!in) in = "";
	size_t o = 0;
	for (const unsigned char *p = (const unsigned char *)in; *p && o + 2 < n; p++) {
		if (*p == '"' || *p == '\\') { out[o++] = '\\'; out[o++] = (char)*p; }
		else if (*p < 0x20 || *p == 0x7f) { if (o + 5 >= n) break; o += (size_t)snprintf(out + o, n - o, "\\x%02x", *p); }
		else out[o++] = (char)*p;
	}
	out[o] = 0;
	return out;
}
/* host path -> relative/sanitised: cwd prefix dropped, RECOMP_FS/NATIV_DATA kept as
 * the tail under them, $HOME -> ~, anything else keeps only its last 3 components */
const char *fulllog_hostq(const char *in, char *out, size_t n) {
	if (!in || !*in) return fulllog_q(in, out, n);
	char rel[1024];
	const char *p = in;
	char cwd[1024];
	if (p[0] == '/' && getcwd(cwd, sizeof cwd)) {
		size_t cl = strlen(cwd);
		if (!strncmp(p, cwd, cl) && (p[cl] == '/' || !p[cl])) p += cl + (p[cl] == '/');
	}
	if (p == in) {
		const char *roots[3] = { getenv("RECOMP_FS"), getenv("NATIV_DATA"), getenv("HOME") };
		for (int i = 0; i < 3; i++) {
			const char *r = roots[i];
			if (!r || !*r) continue;
			size_t rl = strlen(r);
			while (rl > 1 && r[rl - 1] == '/') rl--;
			if (!strncmp(p, r, rl) && (p[rl] == '/' || !p[rl])) {
				if (i == 2) { snprintf(rel, sizeof rel, "~%s", p + rl); p = rel; }
				else p += rl + (p[rl] == '/');
				break;
			}
		}
	}
	if (p == in && p[0] == '/') {   /* no known root: last 3 components only */
		const char *s1 = strrchr(p, '/'), *s = s1;
		for (int i = 0; i < 2 && s && s > p; i++) { const char *q = s - 1; while (q > p && *q != '/') q--; if (*q == '/') s = q; else break; }
		snprintf(rel, sizeof rel, "...%s", s ? s : p);
		p = rel;
	}
	return fulllog_q(p, out, n);
}

static void fl_write_locked(const char *cat, const char *body);   /* below */
static void fl_rotate_locked(const char *why) {
	if (fl_f) { fclose(fl_f); fl_f = 0; }
	remove("fulllog.prev.log");
	rename("fulllog.log", "fulllog.prev.log");
	fl_f = fopen("fulllog.log", "w");
	fl_bytes = 0;
	if (fl_f) setvbuf(fl_f, 0, _IOLBF, 0);
	if (fl_f && why) fl_write_locked("boot", why);
}
static void fl_atexit(void) { fulllog_close("atexit"); }
static void fl_init_locked(void) {
	if (fl_state) return;
	const char *e = getenv("RECOMP_FULLLOG");
	if (e && (!strcmp(e, "0") || !strcasecmp(e, "off") || !strcasecmp(e, "no") || !strcasecmp(e, "false"))) { __atomic_store_n(&fl_state, -1, __ATOMIC_RELEASE); return; }
	const char *cap = getenv("RECOMP_FULLLOG_MAX_BYTES");
	if (cap && *cap) { uint64_t v = strtoull(cap, 0, 0); if (v >= 4096) fl_cap = v; }
	fl_t0_ms = fl_now_ms();
	fl_last_summary_ms = fl_t0_ms;
	fl_rotate_locked(0);   /* previous session -> fulllog.prev.log, fresh fulllog.log */
	if (!fl_f) { __atomic_store_n(&fl_state, -1, __ATOMIC_RELEASE); fprintf(stderr, "fulllog: cannot open fulllog.log in cwd, full log off\n"); return; }
	__atomic_store_n(&fl_state, 1, __ATOMIC_RELEASE);
	atexit(fl_atexit);
	fl_write_locked("boot", "fulllog start file=fulllog.log prev=fulllog.prev.log (RECOMP_FULLLOG=0 disables)");
}
void fulllog_init(void) { pthread_mutex_lock(&fl_lock); fl_init_locked(); pthread_mutex_unlock(&fl_lock); }
int fulllog_enabled(void) {
	int st = __atomic_load_n(&fl_state, __ATOMIC_ACQUIRE);
	if (!st) { fulllog_init(); st = __atomic_load_n(&fl_state, __ATOMIC_ACQUIRE); }
	return st > 0 && !__atomic_load_n(&fl_closed, __ATOMIC_ACQUIRE);
}
/* caller holds fl_lock and fl_f is open (or NULL: dropped) */
static void fl_write_locked(const char *cat, const char *body) {
	if (!fl_f) return;
	char line[3072];
	int w = snprintf(line, sizeof line, "#%llu +%llums tid=%lu [%s] %s\n",
	                 (unsigned long long)++fl_seq,
	                 (unsigned long long)(fl_now_ms() - fl_t0_ms),
	                 fl_tid(), cat ? cat : "?", body ? body : "");
	if (w < 0) return;
	if ((size_t)w >= sizeof line) { w = (int)sizeof line - 1; line[w - 1] = '\n'; }
	/* one physical line: no raw control chars from guest strings */
	for (int i = 0; i < w - 1; i++) if ((unsigned char)line[i] < 0x20 || line[i] == 0x7f) line[i] = '?';
	fwrite(line, 1, (size_t)w, fl_f);
	fflush(fl_f);   /* line-buffered + flushed: crash loses at most this line */
	fl_bytes += (uint64_t)w;
	if (fl_bytes >= fl_cap && !fl_closed)
		fl_rotate_locked("fulllog rotated at cap (previous part in fulllog.prev.log)");
}
void fulllog_line(const char *cat, const char *fmt, ...) {
	if (!fulllog_enabled()) return;
	char body[2560];
	va_list ap; va_start(ap, fmt);
	vsnprintf(body, sizeof body, fmt, ap);
	va_end(ap);
	pthread_mutex_lock(&fl_lock);
	if (fl_state > 0 && !fl_closed) fl_write_locked(cat, body);
	pthread_mutex_unlock(&fl_lock);
}
void fulllog_flush(void) {
	pthread_mutex_lock(&fl_lock);
	if (fl_f) fflush(fl_f);
	pthread_mutex_unlock(&fl_lock);
}

/* ---- serve dedupe ---- */
static uint64_t fl_hash(const char *s) {
	uint64_t h = 1469598103934665603ull;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) { h ^= *p; h *= 1099511628211ull; }
	return h;
}
static void fl_serve_summary_locked(const char *why, int per_entry) {
	char body[2560], q1[768], q2[512];
	snprintf(body, sizeof body,
	         "serve-aggregate why=%s distinct=%llu serves=%llu served_bytes=%llu overflow_serves=%llu misses=%llu",
	         why, (unsigned long long)fl_serve_distinct, (unsigned long long)fl_serve_total,
	         (unsigned long long)fl_serve_bytes, (unsigned long long)fl_serve_overflow,
	         (unsigned long long)fl_miss_total);
	fl_write_locked("serve-sum", body);
	if (!per_entry) return;
	for (int i = 0; i < FL_SERVE_SLOTS; i++) {
		FlServe *s = &fl_serve_tab[i];
		if (!s->key) continue;
		snprintf(body, sizeof body, "kind=%s path=\"%s\" source=\"%s\" count=%llu served_bytes=%llu size=%llu",
		         s->kind, fulllog_q(s->path, q1, sizeof q1), fulllog_q(s->source, q2, sizeof q2),
		         (unsigned long long)s->count, (unsigned long long)s->bytes, (unsigned long long)s->size);
		fl_write_locked("serve-sum", body);
	}
}
void fulllog_serve(const char *kind, const char *path, const char *source,
                   uint64_t entry_size, uint64_t served_bytes, const char *extra) {
	if (!fulllog_enabled()) return;
	if (!kind) kind = "?";
	if (!path) path = "";
	if (!source) source = "?";
	pthread_mutex_lock(&fl_lock);
	if (fl_state <= 0 || fl_closed) { pthread_mutex_unlock(&fl_lock); return; }
	fl_serve_total++; fl_serve_bytes += served_bytes;
	char key[1600];
	snprintf(key, sizeof key, "%s\x1f%s\x1f%s", kind, path, source);
	size_t slot = (size_t)(fl_hash(key) & (FL_SERVE_SLOTS - 1));
	FlServe *found = 0;
	for (int probe = 0; probe < FL_SERVE_SLOTS; probe++) {
		FlServe *s = &fl_serve_tab[(slot + probe) & (FL_SERVE_SLOTS - 1)];
		if (!s->key) { found = s; break; }
		if (!strcmp(s->key, key)) { found = s; break; }
	}
	if (found && found->key) {   /* repeat: counter only */
		found->count++; found->bytes += served_bytes;
		if (entry_size) found->size = entry_size;
	} else if (found) {          /* first serve of this (kind,path,source): a line */
		found->key = strdup(key); found->kind = strdup(kind);
		found->path = strdup(path); found->source = strdup(source);
		found->count = 1; found->bytes = served_bytes; found->size = entry_size;
		fl_serve_distinct++;
		char body[2560], q1[900], q2[400];
		snprintf(body, sizeof body, "kind=%s path=\"%s\" source=\"%s\" size=%llu served=%llu count=1%s%s",
		         kind, fulllog_q(path, q1, sizeof q1), fulllog_q(source, q2, sizeof q2),
		         (unsigned long long)entry_size, (unsigned long long)served_bytes,
		         extra && *extra ? " " : "", extra ? extra : "");
		fl_write_locked("serve", body);
	} else {                     /* table full: counted, first overflow said once */
		if (!fl_serve_overflow)
			fl_write_locked("serve-sum", "serve dedupe table full: further distinct files counted as overflow only");
		fl_serve_overflow++;
	}
	const uint64_t now = fl_now_ms();
	if (now - fl_last_summary_ms >= FL_SUMMARY_MS) {
		fl_last_summary_ms = now;
		fl_serve_summary_locked("periodic", 0);
	}
	pthread_mutex_unlock(&fl_lock);
}
void fulllog_miss(const char *kind, const char *path, const char *source, const char *extra) {
	if (!fulllog_enabled()) return;
	pthread_mutex_lock(&fl_lock);
	if (fl_state > 0 && !fl_closed) {
		fl_miss_total++;
		char body[2560], q1[900], q2[400];
		snprintf(body, sizeof body, "kind=%s path=\"%s\" source=\"%s\"%s%s",
		         kind ? kind : "?", fulllog_q(path, q1, sizeof q1), fulllog_q(source, q2, sizeof q2),
		         extra && *extra ? " " : "", extra ? extra : "");
		fl_write_locked("miss", body);
	}
	pthread_mutex_unlock(&fl_lock);
}
void fulllog_close(const char *why) {
	if (!fl_state) return;                       /* never started: nothing to close */
	if (pthread_mutex_trylock(&fl_lock)) return; /* crash/signal while a line was writing: lines are flushed, skip summary */
	if (fl_state > 0 && !fl_closed) {
		__atomic_store_n(&fl_closed, 1, __ATOMIC_RELEASE);   /* before summary: rotation inside summary must not reopen */
		fl_serve_summary_locked(why ? why : "close", 1);
		char body[256];
		snprintf(body, sizeof body, "fulllog end why=%s lines=%llu", why ? why : "close",
		         (unsigned long long)(fl_seq + 1));
		fl_write_locked("exit", body);
		if (fl_f) { fclose(fl_f); fl_f = 0; }
	}
	pthread_mutex_unlock(&fl_lock);
}
