/*
 * fulllog: the structured full log (Nelliel: "log FULL supaya terbaca apa yang salah,
 * termasuk file yang diminta/dijalankan" + file yang benar-benar DIMUAT/diservis).
 *
 * One line per event in fulllog.log in the game's working directory (on Android the
 * data folder main.c chdir()s into, beside session.log):
 *
 *   #<seq> +<monotonic ms>ms tid=<host tid> [<category>] key=value ...
 *
 * Categories: boot, env, exit, io, io-err, io-sum, fios, serve, serve-sum, miss,
 * thread, module. Paths are quoted and escaped; host paths are relativised (cwd,
 * RECOMP_FS, $HOME -> ~) so the log carries no user folder. File/save CONTENTS and
 * credentials are never logged -- names, sizes, flags, results and errnos only.
 *
 * Default ON; RECOMP_FULLLOG=0 (or off/no/false) disables it entirely (no file).
 * RECOMP_FULLLOG_MAX_BYTES caps the file (default 16 MiB): at the cap, and again at
 * every start, fulllog.log rotates to fulllog.prev.log (one previous session kept,
 * like session.log). Every line is flushed (line-buffered), so a crash/force-close
 * loses at most the line being written.
 *
 * Safe to call before any init and from any thread: lazy init under one mutex.
 * High-frequency "this file/entry was served" events go through fulllog_serve(),
 * which dedupes per (kind, path, source) for the whole session: the first serve is
 * a line, repeats only bump a counter; an aggregate line is flushed periodically
 * and a per-entry serve-sum list at close. Errors/misses (fulllog_miss, io-err)
 * are always written, never deduped.
 */
#ifndef RECOMP_FULLLOG_H
#define RECOMP_FULLLOG_H
#include <stddef.h>
#include <stdint.h>

void fulllog_init(void);        /* idempotent; main.c calls it after chdir/builtin_env */
int fulllog_enabled(void);      /* 0 when RECOMP_FULLLOG=0; lazy, cheap after first call */
void fulllog_line(const char *cat, const char *fmt, ...);
void fulllog_flush(void);
/* aggregate + per-entry serve summary, then a closing line; idempotent, trylock-based
 * so the crash/signal paths can call it without deadlocking on a held fulllog mutex */
void fulllog_close(const char *why);

/* a file/entry actually loaded/served. kind: "whole-file", "chunk-entry",
 * "chunk-original", "chunk-bin", "fios-resolve", "module", ...; source: "base",
 * "mod:<name>", "update:00-update", "dlc:00-update", "original", ...; entry_size:
 * the file/entry's own size; served_bytes: bytes this call actually delivered;
 * extra: preformatted "k=v k=v" detail or NULL. First (kind,path,source) writes a
 * [serve] line; repeats only count (see header). */
void fulllog_serve(const char *kind, const char *path, const char *source,
                   uint64_t entry_size, uint64_t served_bytes, const char *extra);
/* a serve/load that failed or missed: always a [miss] line, never deduped */
void fulllog_miss(const char *kind, const char *path, const char *source, const char *extra);

/* quoting helpers for fulllog_line callers: escape " \ and control chars into out
 * (no surrounding quotes; the format string adds them). fulllog_hostq additionally
 * relativises a host path first (cwd / RECOMP_FS / NATIV_DATA / $HOME). */
const char *fulllog_q(const char *in, char *out, size_t n);
const char *fulllog_hostq(const char *in, char *out, size_t n);

#ifndef FULLLOG_IMPLEMENTATION
/* weak no-op fallbacks: a TU that includes this header but is linked without
 * fulllog.c (host tests including repatch.h/kernel.c) still links and runs;
 * the real build links fulllog.c (build.py) and its strong definitions win. */
__attribute__((weak)) void fulllog_init(void) {}
__attribute__((weak)) int fulllog_enabled(void) { return 0; }
__attribute__((weak)) void fulllog_line(const char *cat, const char *fmt, ...) { (void)cat; (void)fmt; }
__attribute__((weak)) void fulllog_flush(void) {}
__attribute__((weak)) void fulllog_close(const char *why) { (void)why; }
__attribute__((weak)) void fulllog_serve(const char *kind, const char *path, const char *source,
                                                       uint64_t entry_size, uint64_t served_bytes, const char *extra) {
	(void)kind; (void)path; (void)source; (void)entry_size; (void)served_bytes; (void)extra;
}
__attribute__((weak)) void fulllog_miss(const char *kind, const char *path, const char *source, const char *extra) {
	(void)kind; (void)path; (void)source; (void)extra;
}
__attribute__((weak)) const char *fulllog_q(const char *in, char *out, size_t n) {
	if (n) { size_t i = 0; if (in) while (in[i] && i + 1 < n) { out[i] = in[i]; i++; } out[i] = 0; }
	return out;
}
__attribute__((weak)) const char *fulllog_hostq(const char *in, char *out, size_t n) {
	return fulllog_q(in, out, n);
}
#endif

#endif
