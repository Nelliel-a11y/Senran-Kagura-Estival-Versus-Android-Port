/* Vita system calls on the host: file I/O (SceIofilemgr, at libkernel's sceIo* level) with Vita
 * paths mapped under RECOMP_FS, and the FIOS2 kernel's overlay resolver (SceFios2User). These are
 * the game's direct sceIo calls and, when a game's conf loads libfios2 (Sony's FIOS as recompiled
 * code), everything FIOS does: its scheduler threads end in exactly these calls. Errors are the
 * kernel's: SCE_ERROR_ERRNO_* (0x80010000 | the newlib errno), so FIOS turns them into its own
 * SCE_FIOS_ERROR_* codes the way it does on the console. */
#include <dirent.h>
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>   /* (strcasecmp) */
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "hle.h"
#include "guestwatch.h"
#include "addcont.h"   /* (DLC-01) the add-ons the player added */
#include "repatch.h"   /* (REPATCH-01) the player's data mods over app0: */
#include "settings.h"
#include "fulllog.h"   /* fulllog: structured full log (fulllog.log) */

/* ---- files: a Vita path "dev:rest" is <RECOMP_FS>/dev/rest on the host (app0: is the game's
 * install folder, ux0:data its data); "/dev/rest" (FIOS's own spelling) the same; a relative path
 * is the app's folder (fios.c maps them the same way) */
/* The console's file systems ignore case, as macOS's and Windows' do; Linux's don't. A path that isn't there as spelled
 * is matched one name at a time against what each folder holds, ignoring case, as far as the folders go (a file about
 * to be created keeps its own name). Killzone asks for game_data/MOVIES_KZV/..., its folder is Movies_KZV: on Linux its
 * title screen played no video and showed no logo. Only misses pay for it. */
void host_path_fold(char *buf, size_t root_len) {
	struct stat st;
	if (!stat(buf, &st) || root_len >= strlen(buf)) return;
	char *q = buf + root_len; while (*q == '/') q++;
	while (*q) {
		char *end = strchr(q, '/'), save = end ? *end : 0;
		if (end) *end = 0;
		if (stat(buf, &st)) {   /* this name isn't there as spelled: its folder's entry that matches it ignoring case */
			char *sl = q - 1; *sl = 0;
			DIR *d = opendir(buf); *sl = '/';
			struct dirent *e; int found = 0;
			if (d) { while ((e = readdir(d))) if (!strcasecmp(e->d_name, q) && strlen(e->d_name) == strlen(q)) { memcpy(q, e->d_name, strlen(q)); found = 1; break; } closedir(d); }
			if (!found) { if (end) *end = save; return; }
		}
		if (!end) return;
		*end = save; q = end + 1; while (*q == '/') q++;
	}
}
static const char *host_path_s(const char *p, char *buf, size_t n) {
	const char *root = getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs";
	if (*p != '/' && !strchr(p, ':')) { snprintf(buf, n, "%s/app0/%s", root, p); return buf; }
	while (*p == '/') p++;
	const char *colon = strchr(p, ':'), *slash = strchr(p, '/');
	if (colon && (!slash || colon < slash)) {
		const char *rest = colon + 1; while (*rest == '/') rest++;
		snprintf(buf, n, "%s/%.*s/%s", root, (int)(colon - p), p, rest);
	} else snprintf(buf, n, "%s/%s", root, p);
	for (char *q = buf + strlen(root); *q; q++) if (*q == '\\') *q = '/';   /* a separator on the console (exFAT forbids it in names): Uncharted saves "slot_000/saves\checkpoint.bin" */
	host_path_fold(buf, strlen(root));
	repatch_apply(buf, n, root, host_path_fold);   /* (REPATCH-01) a mod's file in the game's place */
	return buf;
}
static const char *host_path(uint32_t gp, char *buf, size_t n) { return host_path_s((char *)G(gp), buf, n); }
#define SCE_ENOENT 0x80010002u
#define SCE_EBADF 0x80010009u
#define SCE_EINVAL 0x80010016u
#define SCE_ENAMETOOLONG 0x8001005Bu
#define SCE_ENOTSUP 0x80010086u
/* a host errno as the kernel's error: newlib's numbering where it differs from the host's (the
 * BSD/Linux values agree with newlib up to ERANGE; ENOTEMPTY and ENAMETOOLONG don't) */
static uint32_t sce_err(int e) {
	switch (e) {
	case ENOTEMPTY: return 0x8001005Au;
	case ENAMETOOLONG: return SCE_ENAMETOOLONG;
	case ELOOP: return 0x8001005Cu;
	case ENOTSUP: return SCE_ENOTSUP;
	default: return e > 0 && e <= 34 ? 0x80010000u | (uint32_t)e : 0x80010005u;   /* EIO for the rest */
	}
}
/* app0: is mounted read-only on the console: a game can't write, create, delete, rename or make
 * folders there. Here it is the player's own copy of the game, so the same holds, and every delete
 * or rename the game asks for anywhere is logged. (Uncharted's whole app0 vanished during a gate
 * run on 2026-10-13, cause not found.) A host path is in app0 when it, or for one that doesn't
 * exist yet its folder, resolves under <RECOMP_FS>/app0 -- links and ".." included. */
int guest_path_readonly(const char *hp) {   /* (the player's mods too, REPATCH-01: <RECOMP_FS>/repatch) */
	static char app0[PATH_MAX], mods[PATH_MAX]; static int have = -1, have_mods;
	if (have < 0) {
		char p[1024]; const char *r = getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs";
		snprintf(p, sizeof p, "%s/repatch", r); have_mods = realpath(p, mods) != 0;
		snprintf(p, sizeof p, "%s/app0", r); have = realpath(p, app0) != 0;
	}
	if (!have && !have_mods) return 0;
	char rp[PATH_MAX];
	if (!realpath(hp, rp)) {
		char dir[1024]; snprintf(dir, sizeof dir, "%s", hp);
		char *sl = strrchr(dir, '/'); if (!sl) return 0;
		*sl = 0; if (!realpath(dir, rp)) return 0;
	}
	size_t n = strlen(app0), m = strlen(mods);
	return (have && !strncmp(rp, app0, n) && (rp[n] == 0 || rp[n] == '/')) || (have_mods && !strncmp(rp, mods, m) && (rp[m] == 0 || rp[m] == '/'));
}
static int readonly_refused(const char *what, const char *gp, const char *hp) {
	if (!guest_path_readonly(hp)) return 0;
	fprintf(stderr, "    %s %s: refused (app0 is read-only)\n", what, gp);
	return 1;
}
/* A file's descriptor is its host fd + 0x100, for the host fds handed out here (and kernel.c's standard streams):
 * the others are refused (EBADF). A handle closed twice used to close whatever host descriptor had reused the number
 * since: Killzone's sound streamer closes one of its files twice, and the second close took the room server's
 * connection to another player with it (a Vita's second close just fails). */
static uint8_t owned[4096];
uint32_t io_guest_fd(int fd) { if (fd >= 0 && fd < 4096) __atomic_store_n(&owned[fd], 1, __ATOMIC_RELEASE); return (uint32_t)fd + 0x100; }
/* RECOMP_ADDCONT_MARKERS="<add-on>/<file> ...": files a game opens to tell whether an add-on is owned, and never reads.
 * For an add-on the player added (addcont.h: its folder in addcont0) a game that checks it by such a file gets the file,
 * made empty when the add-on's copy lacks it; one not added stays missing, as on the console. Unit 13's Network Pass:
 * addcont0:UNIT13ONLINEPASS/unlock.dat, opened and closed at once */
static void addcont_marker(const char *gp, const char *hp) {
	const char *m = getenv("RECOMP_ADDCONT_MARKERS");
	if (!m || strncasecmp(gp, "addcont0:", 9)) return;
	if (!addcont_path_installed(getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs", gp)) return;
	const char *rest = gp + 9; while (*rest == '/') rest++;
	const size_t n = strlen(rest);
	for (const char *p = m; *p; ) {
		while (*p == ' ' || *p == ',') p++;
		const size_t l = strcspn(p, " ,");
		if (l && l == n && !strncasecmp(p, rest, n)) {
			struct stat st; if (!stat(hp, &st)) return;
			char d[1024]; snprintf(d, sizeof d, "%s", hp);
			for (char *q = d + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(d, 0755); *q = '/'; }
			const int fd = open(hp, O_WRONLY | O_CREAT, 0644); if (fd >= 0) close(fd);
			fprintf(stderr, "    addcont: %s counts as owned (%s, empty)\n", gp, hp);
			return;
		}
		p += l;
	}
}
/* A game that offers the per-game "skip_mission_intros" option can use chapter_##.bik for replayed
 * mission briefings. Refusing only those sources follows the same clean missing-movie path it uses
 * for absent logo/legal videos, without suppressing story cinematics or weapon tutorials.
 * RECOMP_SKIP_MISSION_INTROS=0|1 overrides the saved option for tests. */
static int skip_mission_intro(const char *gp) {
	const char *e = getenv("RECOMP_SKIP_MISSION_INTROS");
	if (!(e ? atoi(e) != 0 : settings_game_option("skip_mission_intros") && settings_int("skip_mission_intros", 0))) return 0;
	char path[256]; size_t n = strlen(gp);
	if (n >= sizeof path) return 0;
	for (size_t i = 0; i <= n; i++) path[i] = gp[i] == '\\' ? '/' : gp[i];
	char *p = path;
	while (*p == '/') p++;
	if (!strncasecmp(p, "app0:", 5)) { p += 5; while (*p == '/') p++; }
	static const char prefix[] = "video/e3/chapter_";
	if (strncasecmp(p, prefix, sizeof prefix - 1)) return 0;
	p += sizeof prefix - 1;
	return p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' && !strcasecmp(p + 2, ".bik");
}
static void io_ring_note(const char *op, uint32_t fd, uint64_t off, uint32_t size, int64_t result, uint32_t lr, const char *path);   /* Senran v15, below */
/* Senran v118: per-entry Chunk overlay (repatch.h). An opened tpk/ChunkXX.tpk remembers its chunk and
 * whose whole file it is, so reads can overlay a mod's internal-path entry over just its byte range.
 * Set on every successful open (cleared for non-Chunk files, so a reused fd never inherits it), cleared
 * on close. */
static int16_t io_fd_chunk[4096], io_fd_chunk_src[4096]; static uint8_t io_fd_is_chunk[4096], io_fd_is_chunk_bin[4096];
static const char *io_fs_root(void) { return getenv("RECOMP_FS") ? getenv("RECOMP_FS") : "fs"; }
static void io_chunk_note_open(int fd, const char *hp, int readonly) {
	if (fd < 0 || fd >= 4096) return;
	int src = 0; const int chunk = readonly ? repatch_chunk_of_path(io_fs_root(), hp, host_path_fold, &src) : -1;
	io_fd_is_chunk[fd] = chunk >= 0; io_fd_is_chunk_bin[fd] = 0;
	io_fd_chunk[fd] = (int16_t)chunk; io_fd_chunk_src[fd] = (int16_t)src;
	if (chunk < 0 && readonly) {   /* v119: ChunkXX.bin table, patched for virtual entries */
		int bsrc = 0; const int bchunk = repatch_chunk_bin_of_path(io_fs_root(), hp, host_path_fold, &bsrc);
		if (bchunk >= 0) { io_fd_is_chunk[fd] = 1; io_fd_is_chunk_bin[fd] = 1;
			io_fd_chunk[fd] = (int16_t)bchunk; io_fd_chunk_src[fd] = (int16_t)bsrc; }
	}
	if (chunk >= 0) fprintf(stderr, "    repatch chunk: Chunk%02d.tpk open (whole file %s, per-entry overlay armed)\n",
	                        chunk, src >= repatch_mods(io_fs_root())->n ? "is the game's own" : "is a mod's/update's");
	{ const RepatchSet *ms = repatch_mods(io_fs_root()); char extra[1200], q[1000], srcb[128], cpath[64];
	  snprintf(cpath, sizeof cpath, "tpk/Chunk%02d.%s", chunk >= 0 ? chunk : 0, io_fd_is_chunk_bin[fd] ? "bin" : "tpk");
	  snprintf(extra, sizeof extra, "host=\"%s\" fd=%#x overlay_armed=%d", fulllog_hostq(hp, q, sizeof q), (uint32_t)fd + 0x100, io_fd_is_chunk[fd] ? 1 : 0);
	  if (io_fd_is_chunk[fd])
		  fulllog_serve("chunk-open", cpath,
		                io_fd_chunk_src[fd] < ms->n ? repatch_fl_source(ms->name[io_fd_chunk_src[fd]], 0, srcb, sizeof srcb) : "base",
		                0, 0, extra); }
}
/* fulllog per-fd state: what was opened, from where, and how much actually moved;
 * summarised on close ([io-sum]). Whole-file [serve] fires on the first read that
 * delivers bytes -- opened-but-never-read is requested, not loaded. */
static char *io_fl_guest[4096], *io_fl_host[4096];
static uint64_t io_fl_rd[4096], io_fl_wr[4096];
static uint32_t io_fl_rdc[4096], io_fl_wrc[4096], io_fl_err[4096];
static int io_fl_flags[4096]; static uint8_t io_fl_served[4096];
static const char *io_fl_source(const char *hp) {
	const char *r = strstr(hp, "/repatch/");
	if (r) {
		if (!strncmp(r + 9, "00-update/", 10)) return "update:00-update";
		static __thread char modsrc[96];
		const char *nm = r + 9, *sl = strchr(nm, '/');
		snprintf(modsrc, sizeof modsrc, "mod:%.*s", sl ? (int)(sl - nm) : 64, nm);
		return modsrc;
	}
	if (strstr(hp, "/app0/")) return "base";
	if (strstr(hp, "/addcont")) return "dlc:addcont";
	return "host";
}
static void io_fl_note_open(int fd, const char *gp, const char *hp, int flags) {
	if (fd < 0 || fd >= 4096) return;
	free(io_fl_guest[fd]); free(io_fl_host[fd]);
	io_fl_guest[fd] = strdup(gp ? gp : ""); io_fl_host[fd] = strdup(hp ? hp : "");
	io_fl_rd[fd] = io_fl_wr[fd] = 0; io_fl_rdc[fd] = io_fl_wrc[fd] = io_fl_err[fd] = 0;
	io_fl_flags[fd] = flags; io_fl_served[fd] = 0;
}
static void io_fl_note_rw(int h, int is_write, int64_t n) {
	if (h < 0 || h >= 4096) return;
	if (n < 0) { io_fl_err[h]++; return; }
	if (is_write) { io_fl_wr[h] += (uint64_t)n; io_fl_wrc[h]++; }
	else {
		io_fl_rd[h] += (uint64_t)n; io_fl_rdc[h]++;
		if (n > 0 && !io_fl_served[h] && io_fl_guest[h]) {
			io_fl_served[h] = 1;
			struct stat st; const uint64_t sz = fstat(h, &st) ? 0 : (uint64_t)st.st_size;
			char extra[1200], q[1000];
			snprintf(extra, sizeof extra, "host=\"%s\" fd=%#x flags=%#x",
			         fulllog_hostq(io_fl_host[h], q, sizeof q), (uint32_t)h + 0x100, io_fl_flags[h]);
			fulllog_serve("whole-file", io_fl_guest[h], io_fl_source(io_fl_host[h]), sz, (uint64_t)n, extra);
		}
	}
}
static void h_io_open(Cpu *c) {   /* (path, SCE_O_* flags, mode) -> fd */
	/* the console's TTYs (the C library's stdin/stdout/stderr): the host's standard streams */
	const char *gp = (char *)G(A0);
	if (!strncmp(gp, "tty", 3) && gp[3] >= '0' && gp[3] <= '9' && gp[4] == ':') {
		const int tfd = dup(gp[3] == '0' && (A1 & 3) == 1 ? 0 : gp[3] == '0' ? 1 : 2); const int te = errno;
		fulllog_line(tfd < 0 ? "io-err" : "io", "open guest=\"%s\" tty=1 flags=%#x result=%#x errno=%d lr=%#x",
		             gp, A1, tfd < 0 ? sce_err(te) : (uint32_t)tfd + 0x100, tfd < 0 ? te : 0, c->r[14]);
		RET(tfd < 0 ? sce_err(te) : io_guest_fd(tfd)); return; }
	char hp[1024]; host_path(A0, hp, sizeof hp);
	int fl = A1, mode = O_RDONLY;
	if ((fl & 3) == 2) mode = O_WRONLY; else if ((fl & 3) == 3) mode = O_RDWR;
	if (fl & 0x200) mode |= O_CREAT; if (fl & 0x400) mode |= O_TRUNC; if (fl & 0x100) mode |= O_APPEND; if (fl & 0x800) mode |= O_EXCL;
	if ((mode & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) && readonly_refused("open for writing", gp, hp)) {
		char q1[768], q2[768];
		fulllog_line("io-err", "open guest=\"%s\" host=\"%s\" flags=%#x result=%#x errno=%d why=readonly lr=%#x",
		             fulllog_q(gp, q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), A1, sce_err(EROFS), EROFS, c->r[14]);
		RET(sce_err(EROFS)); return; }
	if (mode == O_RDONLY && skip_mission_intro(gp)) {
		fprintf(stderr, "    open %s: skipped (setting \"skip_mission_intros\")\n", gp);
		char q1[768], q2[768];
		fulllog_line("io-err", "open guest=\"%s\" host=\"%s\" flags=%#x result=%#x errno=%d why=skip_mission_intros lr=%#x",
		             fulllog_q(gp, q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), A1, SCE_ENOENT, ENOENT, c->r[14]);
		RET(SCE_ENOENT); return;
	}
	if (mode == O_RDONLY) addcont_marker(gp, hp);
	int fd = -1;
	if (fd < 0) fd = open(hp, mode, 0644);
	int e = errno;
	if (fd >= 0) io_chunk_note_open(fd, hp, mode == O_RDONLY);   /* v118 */
	fprintf(stderr, "    open %s -> %s%s (fd %#x)\n", (char *)G(A0), hp, fd < 0 ? " (not found)" : "", fd < 0 ? 0 : (uint32_t)fd + 0x100);
	{ char q1[768], q2[768]; struct stat ost; const long long osz = fd >= 0 && !fstat(fd, &ost) ? (long long)ost.st_size : -1;
	  fulllog_line(fd < 0 ? "io-err" : "io", "open guest=\"%s\" host=\"%s\" source=%s flags=%#x mode=%#x result=%#x errno=%d size=%lld lr=%#x",
	               fulllog_q(gp, q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), io_fl_source(hp), A1, mode,
	               fd < 0 ? sce_err(e) : (uint32_t)fd + 0x100, fd < 0 ? e : 0, osz, c->r[14]);
	  if (fd >= 0) io_fl_note_open(fd, gp, hp, (int)A1); }
	io_ring_note("open", fd < 0 ? 0 : (uint32_t)fd + 0x100, 0, 0, fd < 0 ? -(int64_t)sce_err(e) : fd + 0x100, c->r[14], gp);
	RET(fd < 0 ? sce_err(e) : io_guest_fd(fd));
}
static int hfd(uint32_t fd) { const int h = fd >= 0x100 && fd < 0x100 + 4096 ? (int)(fd - 0x100) : -1; return h >= 0 && __atomic_load_n(&owned[h], __ATOMIC_ACQUIRE) ? h : -1; }
static void h_io_close(Cpu *c) {
	const int h = hfd(A0);
	if (h < 0 || !__atomic_exchange_n(&owned[h], 0, __ATOMIC_ACQ_REL)) {
		fprintf(stderr, "    close fd %#x: not open (closed twice?)\n", A0);
		fulllog_line("io-err", "close fd=%#x result=%#x errno=%d why=not-open lr=%#x", A0, SCE_EBADF, EBADF, c->r[14]);
		RET(SCE_EBADF); return; }   /* (nothing of ours to close) */
	io_fd_is_chunk[h] = 0; io_fd_is_chunk_bin[h] = 0;   /* v118: a reused fd must not inherit the Chunk overlay */
	const int r = close(h); const int e = errno;
	if (h < 4096 && io_fl_guest[h]) {
		char q1[768], q2[768];
		fulllog_line("io-sum", "close fd=%#x guest=\"%s\" host=\"%s\" source=%s flags=%#x read_bytes=%llu read_calls=%u write_bytes=%llu write_calls=%u errors=%u served=%d result=%#x errno=%d lr=%#x",
		             A0, fulllog_q(io_fl_guest[h], q1, sizeof q1), fulllog_hostq(io_fl_host[h], q2, sizeof q2),
		             io_fl_source(io_fl_host[h]), io_fl_flags[h],
		             (unsigned long long)io_fl_rd[h], io_fl_rdc[h], (unsigned long long)io_fl_wr[h], io_fl_wrc[h],
		             io_fl_err[h], io_fl_served[h], r < 0 ? SCE_EBADF : 0, r < 0 ? e : 0, c->r[14]);
		free(io_fl_guest[h]); free(io_fl_host[h]); io_fl_guest[h] = io_fl_host[h] = 0;
	} else fulllog_line(r < 0 ? "io-err" : "io", "close fd=%#x result=%#x errno=%d lr=%#x", A0, r < 0 ? SCE_EBADF : 0, r < 0 ? e : 0, c->r[14]);
	RET(r < 0 ? SCE_EBADF : 0);
}
/* the kernel's copy into guest memory doesn't fault on a page the texture watch made read-only, it
 * fails (EFAULT): the destination is opened around the call (guestwatch.h) */
/* RECOMP_HITCH_LOG (display.c): the guest's file reads -- calls, bytes and time in read(2)/pread(2) (here and
 * fios.c), and archive entries inflated at open (fios.c's PSARC path) -- taken per presented frame */
static uint64_t io_rd_bytes, io_rd_us, io_ar_bytes, io_ar_us; static uint32_t io_rd_calls, io_ar_calls;
void io_read_note(int64_t n, uint64_t us, int archive) {
	if (archive) { if (n > 0) __atomic_add_fetch(&io_ar_bytes, (uint64_t)n, __ATOMIC_RELAXED); __atomic_add_fetch(&io_ar_us, us, __ATOMIC_RELAXED); __atomic_add_fetch(&io_ar_calls, 1, __ATOMIC_RELAXED); }
	else { if (n > 0) __atomic_add_fetch(&io_rd_bytes, (uint64_t)n, __ATOMIC_RELAXED); __atomic_add_fetch(&io_rd_us, us, __ATOMIC_RELAXED); __atomic_add_fetch(&io_rd_calls, 1, __ATOMIC_RELAXED); }
}
void io_read_stats_take(uint64_t *rd_bytes, uint32_t *rd_calls, uint64_t *rd_us, uint64_t *ar_bytes, uint32_t *ar_calls, uint64_t *ar_us) {
	*rd_bytes = __atomic_exchange_n(&io_rd_bytes, 0, __ATOMIC_RELAXED); *rd_calls = __atomic_exchange_n(&io_rd_calls, 0, __ATOMIC_RELAXED); *rd_us = __atomic_exchange_n(&io_rd_us, 0, __ATOMIC_RELAXED);
	*ar_bytes = __atomic_exchange_n(&io_ar_bytes, 0, __ATOMIC_RELAXED); *ar_calls = __atomic_exchange_n(&io_ar_calls, 0, __ATOMIC_RELAXED); *ar_us = __atomic_exchange_n(&io_ar_us, 0, __ATOMIC_RELAXED);
}
static uint64_t io_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
/* Senran v15: the last file operations, in a ring, printed only by the stall watchdog
 * (main.c). The v14 stuck-loading log could not say what CRI last read -- pread's
 * fd/offset/size/result were never logged, and logging every one is the spam v14
 * removed. 32 entries, one mutex, no file writes in normal play. */
typedef struct { uint64_t t_us, off; int64_t result; uint32_t fd, size, lr; char op[8]; char path[64]; } IoRing;
static IoRing io_ring[32]; static int io_ring_w, io_ring_n;
static pthread_mutex_t io_ring_m = PTHREAD_MUTEX_INITIALIZER;
static void io_ring_note(const char *op, uint32_t fd, uint64_t off, uint32_t size, int64_t result, uint32_t lr, const char *path) {
	pthread_mutex_lock(&io_ring_m);
	IoRing *e = &io_ring[io_ring_w]; io_ring_w = (io_ring_w + 1) % 32; if (io_ring_n < 32) io_ring_n++;
	e->t_us = io_now_us(); e->off = off; e->result = result; e->fd = fd; e->size = size; e->lr = lr;
	snprintf(e->op, sizeof e->op, "%s", op);
	snprintf(e->path, sizeof e->path, "%s", path ? path : "");
	pthread_mutex_unlock(&io_ring_m);
}
void io_report_last(void) {   /* the stall watchdog (main.c) */
	pthread_mutex_lock(&io_ring_m);
	uint64_t now = io_now_us();
	for (int i = 0; i < io_ring_n; i++) { IoRing *e = &io_ring[(io_ring_w + 32 - io_ring_n + i) % 32];
		fprintf(stderr, "  stall: io %-6s fd %#x off %llu size %u -> %lld lr %#x %.1f s ago %s\n", e->op, e->fd,
		        (unsigned long long)e->off, e->size, (long long)e->result, e->lr, (now - e->t_us) / 1e6, e->path); }
	pthread_mutex_unlock(&io_ring_m);
}
static void h_io_read(Cpu *c) {
	uint64_t t0 = io_now_us(); const int h = hfd(A0);
	/* v118: a Chunk .tpk read overlays the mod entry bytes over the range just read; the position
	 * before the read is that range's start (only Chunk fds pay the lseek query) */
	const int is_chunk = h >= 0 && io_fd_is_chunk[h];
	const off_t pos = is_chunk ? lseek(h, 0, SEEK_CUR) : 0;
	gwatch_write_begin(A1, A2); ssize_t n = read(h, G(A1), A2); int e = errno;
	if (is_chunk && pos >= 0 && n >= 0) {   /* v119: bin patch / virtual fill past EOF */
		if (io_fd_is_chunk_bin[h]) { if (n > 0) repatch_chunk_bin_overlay(io_fs_root(), host_path_fold, io_fd_chunk[h], io_fd_chunk_src[h], (uint64_t)pos, G(A1), (size_t)n); }
		else {
			if (n > 0) repatch_chunk_overlay(io_fs_root(), host_path_fold, io_fd_chunk[h], io_fd_chunk_src[h], (uint64_t)pos, G(A1), (size_t)n);
			if ((uint32_t)n < A2) { const ssize_t host_n = n;
				n = (ssize_t)repatch_chunk_fill(io_fs_root(), host_path_fold, io_fd_chunk[h], io_fd_chunk_src[h], (uint64_t)pos, G(A1), (size_t)n, A2);
				if (n > host_n) lseek(h, pos + n, SEEK_SET);   /* v119: virtual bytes advance the position past host EOF */ }
		}
	}
	gwatch_write_end(A1, A2); io_read_note(n, io_now_us() - t0, 0);
	io_fl_note_rw(h, 0, n);
	if (n < 0) fulllog_line("io-err", "read fd=%#x off=%lld size=%u result=%#x errno=%d lr=%#x", A0, (long long)pos, A2, sce_err(e), e, c->r[14]);
	io_ring_note("read", A0, pos > 0 ? (uint64_t)pos : 0, A2, n < 0 ? -(int64_t)sce_err(e) : n, c->r[14], 0);
	RET(n < 0 ? sce_err(e) : (uint32_t)n);
}
static void h_io_write(Cpu *c) { gwatch_read_open(A1, A2); const int h = hfd(A0); ssize_t n = write(h, G(A1), A2); const int e = errno;
	io_fl_note_rw(h, 1, n);
	if (n < 0) fulllog_line("io-err", "write fd=%#x size=%u result=%#x errno=%d lr=%#x", A0, A2, sce_err(e), e, c->r[14]);
	RET(n < 0 ? sce_err(e) : (uint32_t)n); }
static void h_io_pread(Cpu *c) {   /* (fd, buf, size, SceOff offset: 8-aligned, so on the stack) */
	uint64_t off = RD64(c->r[13]);
	uint64_t t0 = io_now_us(); const int h = hfd(A0);
	gwatch_write_begin(A1, A2); ssize_t n = pread(h, G(A1), A2, (off_t)off); int e = errno;
	if (h >= 0 && io_fd_is_chunk[h] && n >= 0) {   /* v118 overlay + v119 bin patch/virtual fill */
		if (io_fd_is_chunk_bin[h]) { if (n > 0) repatch_chunk_bin_overlay(io_fs_root(), host_path_fold, io_fd_chunk[h], io_fd_chunk_src[h], off, G(A1), (size_t)n); }
		else {
			if (n > 0) repatch_chunk_overlay(io_fs_root(), host_path_fold, io_fd_chunk[h], io_fd_chunk_src[h], off, G(A1), (size_t)n);
			if ((uint32_t)n < A2) n = (ssize_t)repatch_chunk_fill(io_fs_root(), host_path_fold, io_fd_chunk[h], io_fd_chunk_src[h], off, G(A1), (size_t)n, A2);
		}
	}
	gwatch_write_end(A1, A2); io_read_note(n, io_now_us() - t0, 0);
	io_fl_note_rw(h, 0, n);
	if (n < 0) fulllog_line("io-err", "pread fd=%#x off=%llu size=%u result=%#x errno=%d lr=%#x", A0, (unsigned long long)off, A2, sce_err(e), e, c->r[14]);
	io_ring_note("pread", A0, off, A2, n < 0 ? -(int64_t)sce_err(e) : n, c->r[14], 0); RET(n < 0 ? sce_err(e) : (uint32_t)n);
}
static void h_io_pwrite(Cpu *c) { gwatch_read_open(A1, A2); const int h = hfd(A0); const uint64_t off = RD64(c->r[13]);
	ssize_t n = pwrite(h, G(A1), A2, (off_t)off); const int e = errno;
	io_fl_note_rw(h, 1, n);
	if (n < 0) fulllog_line("io-err", "pwrite fd=%#x off=%llu size=%u result=%#x errno=%d lr=%#x", A0, (unsigned long long)off, A2, sce_err(e), e, c->r[14]);
	RET(n < 0 ? sce_err(e) : (uint32_t)n); }   /* as pread */
static void h_io_lseek(Cpu *c) {   /* (fd, SceOff offset in r2:r3, whence on the stack) -> SceOff */
	const int lh = hfd(A0);
	if (lh >= 0 && io_fd_is_chunk[lh] && !io_fd_is_chunk_bin[lh] && (int)STK(0) == 2) {   /* v119 virtual END */
		struct stat lst; const uint64_t real = fstat(lh, &lst) ? 0 : (uint64_t)lst.st_size;
		const uint64_t vs = repatch_chunk_virtual_size(io_fs_root(), host_path_fold, io_fd_chunk[lh], io_fd_chunk_src[lh], real);
		if (vs) { const off_t o = lseek(lh, (off_t)(vs + (int64_t)((uint64_t)A2 | (uint64_t)A3 << 32)), SEEK_SET);
			if (o < 0) { const int e = errno; fulllog_line("io-err", "lseek fd=%#x off=%lld whence=%d virtual=1 result=%#x errno=%d lr=%#x", A0, (long long)((uint64_t)A2 | (uint64_t)A3 << 32), (int)STK(0), sce_err(e), e, c->r[14]); c->r[0] = sce_err(e); c->r[1] = 0xffffffffu; return; }
			c->r[0] = (uint32_t)o; c->r[1] = (uint32_t)((uint64_t)o >> 32); return; }
	}
	off_t o = lseek(hfd(A0), (off_t)((uint64_t)A2 | (uint64_t)A3 << 32), (int)STK(0));
	if (o < 0) { const int e = errno; fulllog_line("io-err", "lseek fd=%#x off=%lld whence=%d result=%#x errno=%d lr=%#x", A0, (long long)((uint64_t)A2 | (uint64_t)A3 << 32), (int)STK(0), sce_err(e), e, c->r[14]); c->r[0] = sce_err(e); c->r[1] = 0xffffffffu; return; }   /* a negative SceOff: the error, sign-extended */
	c->r[0] = (uint32_t)o; c->r[1] = (uint32_t)((uint64_t)o >> 32);
}
static void h_io_lseek32(Cpu *c) { const off_t o = lseek(hfd(A0), (int32_t)A1, (int)A2); const int e = errno;
	if (o < 0) fulllog_line("io-err", "lseek32 fd=%#x off=%d whence=%d result=%#x errno=%d lr=%#x", A0, (int32_t)A1, (int)A2, sce_err(e), e, c->r[14]);
	RET((uint32_t)o); }
/* SceDateTime: u16 year, month, day, hour, minute, second; u32 microsecond (UTC) */
static void put_date(uint32_t a, time_t t, long ns) {
	struct tm tm; gmtime_r(&t, &tm);
	WR16(a, (uint16_t)(tm.tm_year + 1900)); WR16(a + 2, (uint16_t)(tm.tm_mon + 1)); WR16(a + 4, (uint16_t)tm.tm_mday);
	WR16(a + 6, (uint16_t)tm.tm_hour); WR16(a + 8, (uint16_t)tm.tm_min); WR16(a + 10, (uint16_t)tm.tm_sec); WR32(a + 12, (uint32_t)(ns / 1000));
}
static time_t get_date(uint32_t a) {
	struct tm tm = {0};
	tm.tm_year = RD16(a) - 1900; tm.tm_mon = RD16(a + 2) - 1; tm.tm_mday = RD16(a + 4);
	tm.tm_hour = RD16(a + 6); tm.tm_min = RD16(a + 8); tm.tm_sec = RD16(a + 10);
	return timegm(&tm);
}
#ifdef __APPLE__
#define ST_TIME(s, w) (s)->st_##w##timespec
#elif defined(_WIN32)
#define ST_TIME(s, w) ((struct timespec){ (s)->st_##w##time, 0 })   /* (whole seconds) */
#else
#define ST_TIME(s, w) (s)->st_##w##tim
#endif
/* SceIoStat (0x58): st_mode (SCE_S_IFDIR 0x1000 / SCE_S_IFREG 0x2000 | the user rwx bits), st_attr
 * (SCE_SO_IFDIR 0x10 / SCE_SO_IFREG 0x20 | the hidden rwx bits), size, then the creation, access
 * and modification times */
static void put_stat(uint32_t st, struct stat *s) {
	int dir = S_ISDIR(s->st_mode);
	memset(G(st), 0, 0x58);
	WR32(st, (dir ? 0x1000 : 0x2000) | (s->st_mode & 0777));
	WR32(st + 4, (dir ? 0x10 : 0x20) | (s->st_mode & 7));
	WR64(st + 8, dir ? 0 : (uint64_t)s->st_size);
	put_date(st + 16, ST_TIME(s, c).tv_sec, ST_TIME(s, c).tv_nsec);
	put_date(st + 32, ST_TIME(s, a).tv_sec, ST_TIME(s, a).tv_nsec);
	put_date(st + 48, ST_TIME(s, m).tv_sec, ST_TIME(s, m).tv_nsec);
}
static void h_io_getstat(Cpu *c) {
	char hp[1024]; struct stat s; host_path(A0, hp, sizeof hp);
	if (stat(hp, &s) < 0) { int e = errno; fprintf(stderr, "    stat %s (not found)\n", (char *)G(A0));
		char q1[768], q2[768];
		fulllog_line("io-err", "stat guest=\"%s\" host=\"%s\" source=%s result=%#x errno=%d lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), io_fl_source(hp), sce_err(e), e, c->r[14]);
		RET(sce_err(e)); return; }
	{ int src = 0; const int chunk = repatch_chunk_of_path(io_fs_root(), hp, host_path_fold, &src);   /* v119 */
	  if (chunk >= 0) { const uint64_t vs = repatch_chunk_virtual_size(io_fs_root(), host_path_fold, chunk, src, (uint64_t)s.st_size);
		if (vs) s.st_size = (off_t)vs; } }
	{ char q1[768], q2[768];
	  fulllog_line("io", "stat guest=\"%s\" host=\"%s\" source=%s result=0 size=%lld dir=%d lr=%#x",
	               fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), io_fl_source(hp),
	               (long long)s.st_size, S_ISDIR(s.st_mode) ? 1 : 0, c->r[14]); }
	put_stat(A1, &s); RET(0);
}
static void h_io_getstat_fd(Cpu *c) {
	struct stat s; const int fh = hfd(A0);
	if (fstat(fh, &s) < 0) { fulllog_line("io-err", "stat-fd fd=%#x result=%#x errno=%d lr=%#x", A0, SCE_EBADF, EBADF, c->r[14]); RET(SCE_EBADF); return; }
	if (fh >= 0 && io_fd_is_chunk[fh] && !io_fd_is_chunk_bin[fh]) {   /* v119 */
		const uint64_t vs = repatch_chunk_virtual_size(io_fs_root(), host_path_fold, io_fd_chunk[fh], io_fd_chunk_src[fh], (uint64_t)s.st_size);
		if (vs) s.st_size = (off_t)vs; }
	fulllog_line("io", "stat-fd fd=%#x guest=\"%s\" result=0 size=%lld lr=%#x", A0,
	             fh >= 0 && fh < 4096 && io_fl_guest[fh] ? io_fl_guest[fh] : "", (long long)s.st_size, c->r[14]);
	put_stat(A1, &s); RET(0);
}
/* (path, SceIoStat *, SCE_CST_* bits): MODE 1 (the user rwx bits), SIZE 4 (truncate: FIOS's
 * FileTruncateSync), AT 0x10 / MT 0x20 (times); the creation time (CT 8) the host can't set */
static void h_io_chstat(Cpu *c) {
	char hp[1024]; host_path(A0, hp, sizeof hp);
	uint32_t st = A1, bits = A2;
	struct stat s;
	char q1[768], q2[768];
#define FL_CHSTAT_FAIL(e_) do { fulllog_line("io-err", "chstat guest=\"%s\" host=\"%s\" bits=%#x result=%#x errno=%d lr=%#x", \
	fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), bits, sce_err(e_), e_, c->r[14]); RET(sce_err(e_)); return; } while (0)
	if (stat(hp, &s) < 0) FL_CHSTAT_FAIL(errno);
	if ((bits & 0x35) && readonly_refused("chstat", (char *)G(A0), hp)) FL_CHSTAT_FAIL(EROFS);
	if (bits & 1 && chmod(hp, (s.st_mode & ~0777) | (RD32(st) & 0700) | 0044) < 0) FL_CHSTAT_FAIL(errno);
	if (bits & 4 && truncate(hp, (off_t)RD64(st + 8)) < 0) FL_CHSTAT_FAIL(errno);
	if (bits & 0x30) {
		struct timeval tv[2] = {{ST_TIME(&s, a).tv_sec, 0}, {ST_TIME(&s, m).tv_sec, 0}};
		if (bits & 0x10) tv[0].tv_sec = get_date(st + 32);
		if (bits & 0x20) tv[1].tv_sec = get_date(st + 48);
		if (utimes(hp, tv) < 0) FL_CHSTAT_FAIL(errno);
	}
	fulllog_line("io", "chstat guest=\"%s\" host=\"%s\" bits=%#x result=0 size=%lld lr=%#x",
	             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), bits,
	             bits & 4 ? (long long)RD64(st + 8) : (long long)s.st_size, c->r[14]);
	RET(0);
#undef FL_CHSTAT_FAIL
}
static void h_io_mkdir(Cpu *c) { char hp[1024]; host_path(A0, hp, sizeof hp); char q1[768], q2[768];
	if (readonly_refused("mkdir", (char *)G(A0), hp)) {
		fulllog_line("io-err", "mkdir guest=\"%s\" host=\"%s\" result=%#x errno=%d why=readonly lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), sce_err(EROFS), EROFS, c->r[14]);
		RET(sce_err(EROFS)); return; }
	const int r = mkdir(hp, 0755); const int e = errno;
	fulllog_line(r < 0 ? "io-err" : "io", "mkdir guest=\"%s\" host=\"%s\" result=%#x errno=%d lr=%#x",
	             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), r < 0 ? sce_err(e) : 0, r < 0 ? e : 0, c->r[14]);
	RET(r < 0 ? sce_err(e) : 0); }   /* (path, mode) */
static void h_io_rmdir(Cpu *c) {
	char hp[1024]; host_path(A0, hp, sizeof hp);
	char q1[768], q2[768];
	if (readonly_refused("rmdir", (char *)G(A0), hp)) {
		fulllog_line("io-err", "rmdir guest=\"%s\" host=\"%s\" result=%#x errno=%d why=readonly lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), sce_err(EROFS), EROFS, c->r[14]);
		RET(sce_err(EROFS)); return; }
	int r = rmdir(hp); const int e = errno; fprintf(stderr, "    rmdir %s -> %s%s\n", (char *)G(A0), hp, r < 0 ? " (failed)" : "");
	fulllog_line(r < 0 ? "io-err" : "io", "rmdir guest=\"%s\" host=\"%s\" result=%#x errno=%d lr=%#x",
	             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), r < 0 ? sce_err(e) : 0, r < 0 ? e : 0, c->r[14]);
	RET(r < 0 ? sce_err(e) : 0);
}
static void h_io_remove(Cpu *c) {
	char hp[1024]; host_path(A0, hp, sizeof hp);
	char q1[768], q2[768];
	if (readonly_refused("remove", (char *)G(A0), hp)) {
		fulllog_line("io-err", "remove guest=\"%s\" host=\"%s\" result=%#x errno=%d why=readonly lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), sce_err(EROFS), EROFS, c->r[14]);
		RET(sce_err(EROFS)); return; }
	int r = unlink(hp); const int e = errno; fprintf(stderr, "    remove %s -> %s%s\n", (char *)G(A0), hp, r < 0 ? " (failed)" : "");
	fulllog_line(r < 0 ? "io-err" : "io", "remove guest=\"%s\" host=\"%s\" result=%#x errno=%d lr=%#x",
	             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), r < 0 ? sce_err(e) : 0, r < 0 ? e : 0, c->r[14]);
	RET(r < 0 ? sce_err(e) : 0);
}
static void h_io_rename(Cpu *c) {   /* (old, new): both on one device, as the kernel requires (EXDEV otherwise) */
	char a[1024], b[1024]; host_path(A0, a, sizeof a); host_path(A1, b, sizeof b);
	char q1[640], q2[640], q3[640], q4[640];
	if (readonly_refused("rename from", (char *)G(A0), a) || readonly_refused("rename to", (char *)G(A1), b)) {
		fulllog_line("io-err", "rename guest=\"%s\" guest2=\"%s\" host=\"%s\" host2=\"%s\" result=%#x errno=%d why=readonly lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_q((char *)G(A1), q2, sizeof q2),
		             fulllog_hostq(a, q3, sizeof q3), fulllog_hostq(b, q4, sizeof q4), sce_err(EROFS), EROFS, c->r[14]);
		RET(sce_err(EROFS)); return; }
	int r = rename(a, b); const int e = errno; fprintf(stderr, "    rename %s -> %s%s\n", (char *)G(A0), (char *)G(A1), r < 0 ? " (failed)" : "");
	fulllog_line(r < 0 ? "io-err" : "io", "rename guest=\"%s\" guest2=\"%s\" host=\"%s\" host2=\"%s\" result=%#x errno=%d lr=%#x",
	             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_q((char *)G(A1), q2, sizeof q2),
	             fulllog_hostq(a, q3, sizeof q3), fulllog_hostq(b, q4, sizeof q4), r < 0 ? sce_err(e) : 0, r < 0 ? e : 0, c->r[14]);
	RET(r < 0 ? sce_err(e) : 0);
}
static void h_io_sync(Cpu *c) { sync(); fulllog_line("io", "sync device=\"%s\" flag=%#x result=0 lr=%#x", A0 ? (char *)G(A0) : "", A1, c->r[14]); RET(0); }   /* (device, flag) */
static void h_io_sync_fd(Cpu *c) { const int r = fsync(hfd(A0)); const int e = errno;
	fulllog_line(r < 0 ? "io-err" : "io", "sync-fd fd=%#x flag=%#x result=%#x errno=%d lr=%#x", A0, A1, r < 0 ? sce_err(e) : 0, r < 0 ? e : 0, c->r[14]);
	RET(r < 0 ? sce_err(e) : 0); }         /* (fd, flag) */
/* devctl (device, cmd, in, inlen, out (stack), outlen (stack)): 0x3001 is the free-space query
 * (SceIoDevInfo: max size, free size, cluster size) -- the host reports a roomy card; ioctl
 * (fd, cmd, ...): no command of a plain file is emulated. Both say what they were asked. */
static void h_io_devctl(Cpu *c) {
	uint32_t out = STK(0), outlen = STK(1);
	if (A1 == 0x3001 && out && outlen >= 0x18) {
		memset(G(out), 0, outlen); WR64(out, 32ull << 30); WR64(out + 8, 16ull << 30); WR32(out + 16, 32768);
		fulllog_line("io", "devctl device=\"%s\" cmd=%#x inlen=%u outlen=%u result=0 lr=%#x", A0 ? (char *)G(A0) : "?", A1, A3, outlen, c->r[14]);
		RET(0); return;
	}
	fprintf(stderr, "    devctl %s cmd %#x: not emulated\n", A0 ? (char *)G(A0) : "?", A1);
	fulllog_line("io-err", "devctl device=\"%s\" cmd=%#x inlen=%u outlen=%u result=%#x why=not-emulated lr=%#x", A0 ? (char *)G(A0) : "?", A1, A3, outlen, SCE_ENOTSUP, c->r[14]);
	RET(SCE_ENOTSUP);
}
static void h_io_ioctl(Cpu *c) { fprintf(stderr, "    ioctl fd %#x cmd %#x: not emulated\n", A0, A1);
	fulllog_line("io-err", "ioctl fd=%#x cmd=%#x result=%#x why=not-emulated lr=%#x", A0, A1, SCE_ENOTSUP, c->r[14]);
	RET(SCE_ENOTSUP); }

/* ---- directories: the descriptor is a slot of dirs[] + 0x100, as a file's is its host fd + 0x100 (a slot, not
 * dirfd: Windows' DIR has no descriptor) */
static DIR *dirs[4096]; static char *dir_path[4096];   /* (the path: entries are stat()ed by it) */
static char *dir_guest[4096]; static uint32_t dir_entries[4096]; static uint8_t dir_end_said[4096];   /* fulllog */
static pthread_mutex_t dir_lock = PTHREAD_MUTEX_INITIALIZER;
static void h_io_dopen(Cpu *c) {   /* (path) -> dfd */
	char hp[1024]; host_path(A0, hp, sizeof hp);
	DIR *d = opendir(hp); const int e = errno;
	char q1[768], q2[768];
	if (!d) {
		fulllog_line("io-err", "dopen guest=\"%s\" host=\"%s\" source=%s result=%#x errno=%d lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), io_fl_source(hp), sce_err(e), e, c->r[14]);
		RET(sce_err(e)); return; }
	pthread_mutex_lock(&dir_lock);
	int fd = 3; while (fd < 4096 && dirs[fd]) fd++;
	if (fd < 4096) { dirs[fd] = d; free(dir_path[fd]); dir_path[fd] = strdup(hp);
		free(dir_guest[fd]); dir_guest[fd] = strdup((char *)G(A0)); dir_entries[fd] = 0; dir_end_said[fd] = 0; }
	pthread_mutex_unlock(&dir_lock);
	if (fd >= 4096) { closedir(d);
		fulllog_line("io-err", "dopen guest=\"%s\" host=\"%s\" result=%#x errno=%d why=dir-table-full lr=%#x",
		             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), 0x80010018u, EMFILE, c->r[14]);
		RET(0x80010018u); return; }   /* EMFILE */
	fulllog_line("io", "dopen guest=\"%s\" host=\"%s\" source=%s result=%#x lr=%#x",
	             fulllog_q((char *)G(A0), q1, sizeof q1), fulllog_hostq(hp, q2, sizeof q2), io_fl_source(hp), (uint32_t)fd + 0x100, c->r[14]);
	RET((uint32_t)fd + 0x100);
}
static int dslot(uint32_t dfd) { return dfd >= 0x100 && dfd < 0x100 + 4096 ? (int)(dfd - 0x100) : -1; }
static DIR *dir_of(uint32_t dfd) { int fd = dslot(dfd); return fd >= 0 ? dirs[fd] : 0; }
/* (dfd, SceIoDirent *: SceIoStat, name[256], d_private, dummy) -> 1 an entry, 0 the end ("." and
 * ".." aren't entries on the Vita's file systems) */
static void h_io_dread(Cpu *c) {
	DIR *d = dir_of(A0);
	if (!d) { fulllog_line("io-err", "dread dfd=%#x result=%#x errno=%d lr=%#x", A0, SCE_EBADF, EBADF, c->r[14]); RET(SCE_EBADF); return; }
	struct dirent *e;
	do e = readdir(d); while (e && (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")));
	if (!e) {
		const int slot = dslot(A0);
		if (slot >= 0 && slot < 4096 && !dir_end_said[slot]) { dir_end_said[slot] = 1;
			char q1[768];
			fulllog_line("io", "dread-end dfd=%#x guest=\"%s\" entries=%u result=0 lr=%#x", A0,
			             fulllog_q(dir_guest[slot] ? dir_guest[slot] : "", q1, sizeof q1), dir_entries[slot], c->r[14]); }
		RET(0); return; }
	struct stat s; char ep[2048]; const char *dp = dir_path[dslot(A0)];
	snprintf(ep, sizeof ep, "%s/%s", dp ? dp : ".", e->d_name);
	if (stat(ep, &s) < 0) memset(&s, 0, sizeof s);
	{ const int slot = dslot(A0); char q1[512], q2[768];
	  if (slot >= 0 && slot < 4096) dir_entries[slot]++;
	  fulllog_line("io", "dread dfd=%#x guest=\"%s\" entry=\"%s\" size=%lld dir=%d result=1 lr=%#x", A0,
	               fulllog_q(slot >= 0 && slot < 4096 && dir_guest[slot] ? dir_guest[slot] : "", q2, sizeof q2),
	               fulllog_q(e->d_name, q1, sizeof q1), (long long)s.st_size, S_ISDIR(s.st_mode) ? 1 : 0, c->r[14]); }
	uint32_t priv = RD32(A1 + 0x158);   /* d_private is the caller's (an input on some devices): kept */
	put_stat(A1, &s);
	memset(G(A1 + 0x58), 0, 256); snprintf((char *)G(A1 + 0x58), 256, "%s", e->d_name);
	WR32(A1 + 0x158, priv);
	RET(1);
}
static void h_io_dclose(Cpu *c) {
	DIR *d = dir_of(A0);
	if (!d) { fulllog_line("io-err", "dclose dfd=%#x result=%#x errno=%d lr=%#x", A0, SCE_EBADF, EBADF, c->r[14]); RET(SCE_EBADF); return; }
	const int slot = dslot(A0); char q1[768];
	fulllog_line("io-sum", "dclose dfd=%#x guest=\"%s\" entries=%u result=0 lr=%#x", A0,
	             fulllog_q(slot >= 0 && slot < 4096 && dir_guest[slot] ? dir_guest[slot] : "", q1, sizeof q1),
	             slot >= 0 && slot < 4096 ? dir_entries[slot] : 0, c->r[14]);
	pthread_mutex_lock(&dir_lock); dirs[slot] = 0; pthread_mutex_unlock(&dir_lock);
	closedir(d); RET(0);
}

/* ---- the FIOS2 kernel's overlays (SceFios2Kernel's _sceFiosKernelOverlay* system calls, which the
 * libfios2 Unit 13 and Uncharted ship imports directly; a newer libfios2 -- Shovel Knight's,
 * Killzone's, the firmware's own -- calls SceFios2User's sceFiosOverlay*02 wrappers of the same
 * calls, which take the arguments flat). An overlay maps one path prefix (dst, the path the game
 * uses) onto another (src, where the files are) for a process; libfios2 resolves every path
 * through the table before it touches the file system. Types (SceFiosOverlayType): OPAQUE 0 --
 * every access goes to src; TRANSLUCENT 1 -- src when the file exists there, else dst; NEWER 2 --
 * the newer of the two (the host takes src when it exists); WRITABLE 3 -- translucent for reads,
 * src for writes. Lower orders resolve first; a resolve-with-range applies only the orders in
 * [min, max]. Killzone: Mercenary adds two: "cache:" -> its LocalCacheNGP folder (the asset lumps
 * the PSARC serves under that folder are opened as "cache:lumps/<name>.core") -- refused, its
 * asset lookup returns null and the game calls through a poisoned vtable. Error codes are FIOS's
 * (SCE_FIOS_ERROR_*: 0x80820000 + their order in libfios2's own name table: UNIMPLEMENTED 0,
 * BAD_PTR 6, PATH_TOO_LONG 0x18, BAD_OVERLAY 0x1a) and the kernel's copy checks' 0x8002710b, as
 * the firmware's SceFios2Kernel returns them. */
#define FIOS_UNIMPLEMENTED 0x80820000u
#define FIOS_BAD_PTR 0x80820006u
#define FIOS_PATH_TOO_LONG 0x80820018u
#define FIOS_BAD_OVERLAY 0x8082001Au
#define KERNEL_ILLEGAL_SIZE 0x8002710Bu
#define OVERLAY_POINT_MAX 292   /* SCE_FIOS_OVERLAY_POINT_MAX: dst and src are char[292] */
/* SceFiosOverlay: u8 type, u8 order, u16 dst_len, u16 src_len, u16 -, SceUID pid, id, char dst[292], src[292] (600 bytes) */
typedef struct { uint8_t type, order; int32_t id; char dst[OVERLAY_POINT_MAX], src[OVERLAY_POINT_MAX]; } Overlay;
#define MAX_OVERLAYS 64
static Overlay overlays[MAX_OVERLAYS];
static int n_overlays, next_overlay_id = 1;
static pthread_mutex_t overlay_lock = PTHREAD_MUTEX_INITIALIZER;
static __thread int overlays_disabled;   /* per thread, as the kernel keeps it (thread-local state) */
static uint32_t overlay_read(uint32_t gp, Overlay *o) {
	if (!gp) return FIOS_BAD_PTR;
	const uint8_t *b = G(gp);
	o->type = b[0]; o->order = b[1]; o->id = (int32_t)RD32(gp + 12);
	if (o->type > 3) return FIOS_BAD_OVERLAY;
	if (strnlen((char *)b + 16, OVERLAY_POINT_MAX) >= OVERLAY_POINT_MAX || strnlen((char *)b + 16 + OVERLAY_POINT_MAX, OVERLAY_POINT_MAX) >= OVERLAY_POINT_MAX) return FIOS_PATH_TOO_LONG;
	snprintf(o->dst, sizeof o->dst, "%s", (char *)b + 16); snprintf(o->src, sizeof o->src, "%s", (char *)b + 16 + OVERLAY_POINT_MAX);
	if (!o->dst[0] || !o->src[0]) return FIOS_BAD_OVERLAY;
	return 0;
}
static void overlay_write(uint32_t gp, const Overlay *o) {
	uint8_t *b = G(gp); memset(b, 0, 16 + 2 * OVERLAY_POINT_MAX);
	b[0] = o->type; b[1] = o->order;
	WR16(gp + 2, (uint16_t)strlen(o->dst)); WR16(gp + 4, (uint16_t)strlen(o->src)); WR32(gp + 12, (uint32_t)o->id);
	memcpy(b + 16, o->dst, strlen(o->dst)); memcpy(b + 16 + OVERLAY_POINT_MAX, o->src, strlen(o->src));
}
static Overlay *overlay_find(int32_t id) { for (int i = 0; i < n_overlays; i++) if (overlays[i].id == id) return &overlays[i]; return 0; }
/* add (overlay, out id) -- the table keeps its entries sorted by order, insertion order within one */
static uint32_t overlay_add(uint32_t ovp, uint32_t idp) {
	Overlay o; uint32_t e = overlay_read(ovp, &o);
	if (e) { fprintf(stderr, "    fios overlay add: refused (%#x)\n", e);
		fulllog_line("fios", "overlay-add result=%#x why=refused", e); return e; }
	pthread_mutex_lock(&overlay_lock);
	if (n_overlays == MAX_OVERLAYS) { pthread_mutex_unlock(&overlay_lock);
		fulllog_line("fios", "overlay-add dst=\"%s\" src=\"%s\" result=%#x why=table-full", o.dst, o.src, FIOS_BAD_OVERLAY);
		return FIOS_BAD_OVERLAY; }
	int at = n_overlays; while (at > 0 && overlays[at - 1].order > o.order) at--;
	memmove(&overlays[at + 1], &overlays[at], (size_t)(n_overlays - at) * sizeof o);
	o.id = next_overlay_id++; overlays[at] = o; n_overlays++;
	pthread_mutex_unlock(&overlay_lock);
	static const char *const types[] = {"opaque", "translucent", "newer", "writable"};
	fprintf(stderr, "    fios overlay %d: %s order %d: %s -> %s\n", o.id, types[o.type], o.order, o.dst, o.src);
	{ char q1[640], q2[640];
	  fulllog_line("fios", "overlay-add id=%d type=%s order=%d dst=\"%s\" src=\"%s\" result=0",
	               o.id, types[o.type], o.order, fulllog_q(o.dst, q1, sizeof q1), fulllog_q(o.src, q2, sizeof q2)); }
	if (idp) WR32(idp, (uint32_t)o.id);
	return 0;
}
static uint32_t overlay_modify(uint32_t ovp) {
	Overlay o; uint32_t e = overlay_read(ovp, &o);
	if (e) { fulllog_line("fios", "overlay-modify result=%#x why=refused", e); return e; }
	pthread_mutex_lock(&overlay_lock);
	Overlay *t = overlay_find(o.id);
	if (t) { *t = o; }   /* (a changed order is not re-sorted; no game of ours modifies one) */
	pthread_mutex_unlock(&overlay_lock);
	{ char q1[640], q2[640];
	  fulllog_line("fios", "overlay-modify id=%d type=%u order=%u dst=\"%s\" src=\"%s\" result=%#x",
	               o.id, o.type, o.order, fulllog_q(o.dst, q1, sizeof q1), fulllog_q(o.src, q2, sizeof q2),
	               t ? 0 : FIOS_BAD_OVERLAY); }
	return t ? 0 : FIOS_BAD_OVERLAY;
}
static uint32_t overlay_remove(int32_t id) {
	char dst[OVERLAY_POINT_MAX] = "", src[OVERLAY_POINT_MAX] = "";
	pthread_mutex_lock(&overlay_lock);
	Overlay *t = overlay_find(id);
	if (t) { snprintf(dst, sizeof dst, "%s", t->dst); snprintf(src, sizeof src, "%s", t->src);
		memmove(t, t + 1, (size_t)(&overlays[n_overlays] - (t + 1)) * sizeof *t); n_overlays--; }
	pthread_mutex_unlock(&overlay_lock);
	{ char q1[640], q2[640];
	  fulllog_line("fios", "overlay-remove id=%d dst=\"%s\" src=\"%s\" result=%#x", id,
	               fulllog_q(dst, q1, sizeof q1), fulllog_q(src, q2, sizeof q2), t ? 0 : FIOS_BAD_OVERLAY); }
	return t ? 0 : FIOS_BAD_OVERLAY;
}
static uint32_t overlay_info(int32_t id, uint32_t out) {
	if (!out) return FIOS_BAD_PTR;
	pthread_mutex_lock(&overlay_lock);
	Overlay *t = overlay_find(id);
	if (t) overlay_write(out, t);
	pthread_mutex_unlock(&overlay_lock);
	return t ? 0 : FIOS_BAD_OVERLAY;
}
/* the ids of the overlays whose order lies in [lo, hi], up to max of them; the count found */
static uint32_t overlay_list(int lo, int hi, uint32_t out, uint32_t max, uint32_t countp) {
	uint32_t n = 0;
	pthread_mutex_lock(&overlay_lock);
	for (int i = 0; i < n_overlays; i++) if (overlays[i].order >= lo && overlays[i].order <= hi) { if (out && n < max) WR32(out + 4 * n, (uint32_t)overlays[i].id); n++; }
	pthread_mutex_unlock(&overlay_lock);
	if (countp) WR32(countp, n);
	return 0;
}
/* does the overlay's dst prefix match path at a path-component boundary? (the prefix ends in ':' or
 * '/', or the path continues with '/' or ends) */
/* a path in the kernel's canonical spelling: no slashes right after the device's colon and no
 * doubled slashes ("app0:/game_data//x" and "app0:game_data/x" are the same file; Killzone adds its
 * overlays in the second spelling and opens in the first) */
static void path_canon(const char *in, char *out, size_t cap) {
	size_t n = 0; int after_colon = 0;
	for (const char *p = in; *p && n + 1 < cap; p++) {
		if (*p == '/' && (after_colon || (n && out[n - 1] == '/'))) continue;
		after_colon = *p == ':' && p == strchr(in, ':');   /* only the device's colon */
		out[n++] = *p;
	}
	out[n] = 0;
}
static int overlay_matches(const Overlay *o, const char *path, size_t *dl) {
	char d[OVERLAY_POINT_MAX]; path_canon(o->dst, d, sizeof d);
	*dl = strlen(d);
	if (strncmp(path, d, *dl)) return 0;
	char last = d[*dl - 1], next = path[*dl];
	return last == ':' || last == '/' || next == '/' || next == 0;
}
/* path, resolved through the overlays of orders [lo, hi] in order (an opaque or writable-for-write
 * overlay rewrites unconditionally; the others when the file exists under src); the rewritten
 * path is what the later overlays see */
static void overlay_apply(char *path, size_t cap, int write, int lo, int hi) {
	if (overlays_disabled || !n_overlays) return;
	char in[0x400]; snprintf(in, sizeof in, "%s", path);
	path_canon(in, path, cap);
	pthread_mutex_lock(&overlay_lock);
	for (int i = 0; i < n_overlays; i++) {
		const Overlay *o = &overlays[i]; size_t dl;
		if (o->order < lo || o->order > hi || !overlay_matches(o, path, &dl)) continue;
		const char *rest = path + dl; size_t sl = strlen(o->src);
		char cand[0x400];
		int join = rest[0] && rest[0] != '/' && o->src[sl - 1] != '/' && o->src[sl - 1] != ':';   /* "cache:" + "lumps/x" needs no slash; "ux0:data/kz" + "lumps/x" does */
		if (!rest[0] || (rest[0] == '/' && (o->src[sl - 1] == '/' || o->src[sl - 1] == ':'))) { if (rest[0] == '/') rest++; }
		snprintf(cand, sizeof cand, "%s%s%s", o->src, join ? "/" : "", rest);
		int use = o->type == 0 || (o->type == 3 && write);
		if (!use) { char hp[1024]; struct stat st; use = stat(host_path_s(cand, hp, sizeof hp), &st) == 0; }
		if (use) snprintf(path, cap, "%s", cand);
	}
	pthread_mutex_unlock(&overlay_lock);
	{ static int lf = -1; if (lf < 0) { const char *e = getenv("RECOMP_LOG_FIOS"); lf = e && *e && *e != '0'; }
	  if (lf && strcmp(in, path)) fprintf(stderr, "    fios resolve %s -> %s\n", in, path); }   /* v44: cached, =0 is off */
}
/* (pid, resolve for write, in path, SceFiosResolveWithRangeSyncSyscallArgs *: out path, max path,
 * min order (u8 at 8), max order (u8 at 9), the in path's size at 0xc, the out buffer's size at 0x10) */
static uint32_t resolve(uint32_t in, uint32_t out, uint32_t max, uint32_t outsize, int write, int lo, int hi) {
	if (in && strnlen((char *)G(in), 0x400) == 0x400) { fulllog_miss("fios-resolve", "", "fios", "result=0x8002710b why=path-too-long"); return KERNEL_ILLEGAL_SIZE; }   /* the kernel's 0x400-byte copy of it */
	if (outsize > 0x400) { fulllog_miss("fios-resolve", in ? (char *)G(in) : "", "fios", "result=0x8002710b why=outsize"); return KERNEL_ILLEGAL_SIZE; }
	if (!in || !out) { fulllog_miss("fios-resolve", "", "fios", "result=0x80820006 why=bad-ptr"); return FIOS_BAD_PTR; }
	size_t n = strlen((char *)G(in));
	if (n >= max) { fulllog_miss("fios-resolve", (char *)G(in), "fios", "result=0x80820018 why=path-too-long"); return FIOS_PATH_TOO_LONG; }
	char buf[0x400] = {0}; memcpy(buf, G(in), n);   /* the kernel resolves into a zeroed 0x400 buffer and copies out the caller's size */
	char inpath[0x400]; snprintf(inpath, sizeof inpath, "%s", buf);
	overlay_apply(buf, sizeof buf, write, lo, hi);
	if (strlen(buf) >= max) { fulllog_miss("fios-resolve", inpath, "fios", "result=0x80820018 why=resolved-too-long"); return FIOS_PATH_TOO_LONG; }
	memcpy(G(out), buf, outsize);
	{ char extra[1400], q[900];
	  snprintf(extra, sizeof extra, "resolved=\"%s\" write=%d orders=%d-%d overlays=%d disabled=%d",
	           fulllog_q(buf, q, sizeof q), write, lo, hi, n_overlays, overlays_disabled);
	  fulllog_serve("fios-resolve", inpath, strcmp(inpath, buf) ? "fios-overlay" : "fios-passthrough", 0, 0, extra); }
	return 0;
}
static void h_overlay_resolve_range(Cpu *c) { uint32_t a = A3; RET(resolve(A2, RD32(a), RD32(a + 4), RD32(a + 0x10), A1 != 0, RD8(a + 8), RD8(a + 9))); }
static void h_overlay_resolve(Cpu *c) { uint32_t a = A3; RET(resolve(A2, RD32(a), RD32(a + 4), RD32(a + 0xc), A1 != 0, 0, 255)); }   /* args: out path, max path, -, out size */
/* (pid, min order, max order, args: out ids, max ids, *actual count, out size) */
static void h_overlay_list(Cpu *c) { uint32_t a = A3; RET(overlay_list(A1 & 0xff, A2 & 0xff, RD32(a), RD32(a + 4), RD32(a + 8))); }
/* (scheduler count, partially resolved path, args): 1 only for a host0..9: path with several schedulers */
static void h_overlay_scheduler(Cpu *c) {
	const char *p = A1 ? (char *)G(A1) : "";
	RET((int32_t)A0 > 1 && !strncmp(p, "host", 4) && p[4] >= '0' && p[4] <= '9' && p[5] == ':');
}
static void h_overlay_set_disabled(Cpu *c) { overlays_disabled = A0 != 0; RET(0); }
static void h_overlay_is_disabled(Cpu *c) { RET(overlays_disabled); }
/* the process's own table: (overlay, out id) / (overlay) / (id, out) / (id); the ForProcess forms
 * (and the 02 wrappers) take the pid first */
static void h_overlay_add(Cpu *c) { RET(overlay_add(A0, A1)); }
static void h_overlay_add_proc(Cpu *c) { RET(overlay_add(A1, A2)); }
static void h_overlay_modify(Cpu *c) { RET(overlay_modify(A0)); }
static void h_overlay_modify_proc(Cpu *c) { RET(overlay_modify(A1)); }
static void h_overlay_info(Cpu *c) { RET(overlay_info((int32_t)A0, A1)); }
static void h_overlay_info_proc(Cpu *c) { RET(overlay_info((int32_t)A1, A2)); }
static void h_overlay_remove(Cpu *c) { RET(overlay_remove((int32_t)A0)); }
static void h_overlay_remove_proc(Cpu *c) { RET(overlay_remove((int32_t)A1)); }
/* the 02 wrappers take the arguments flat -- the resolver's output buffer size is its max path.
 * (pid, write, in, out, max path (stack), min order (stack), max order (stack)) */
static void h_overlay_resolve_range02(Cpu *c) { RET(resolve(A2, A3, STK(0), STK(0), A1 != 0, STK(1) & 0xff, STK(2) & 0xff)); }
/* (pid, min order, max order, out ids, max ids (stack), *actual count (stack)) */
static void h_overlay_list02(Cpu *c) { RET(overlay_list(A1 & 0xff, A2 & 0xff, A3, STK(0), STK(1))); }
/* the overlay directory handles: the firmware itself answers every one with SCE_FIOS_ERROR_UNIMPLEMENTED */
static void h_overlay_dh_open(Cpu *c) { if (A0) WR32(A0, 0);
	fulllog_line("fios", "overlay-dh-open result=%#x why=unimplemented lr=%#x", FIOS_UNIMPLEMENTED, c->r[14]);
	RET(FIOS_UNIMPLEMENTED); }
static void h_overlay_dh(Cpu *c) {
	fulllog_line("fios", "overlay-dh result=%#x why=unimplemented lr=%#x", FIOS_UNIMPLEMENTED, c->r[14]);
	RET(FIOS_UNIMPLEMENTED); }

const HleEntry hle_io[] = {
	{"sceIoOpen", h_io_open},
	{"sceIoClose", h_io_close},
	{"sceIoRead", h_io_read},
	{"sceIoWrite", h_io_write},
	{"sceIoPread", h_io_pread},
	{"sceIoPwrite", h_io_pwrite},
	{"sceIoLseek", h_io_lseek},
	{"sceIoLseek32", h_io_lseek32},
	{"sceIoGetstat", h_io_getstat},
	{"sceIoGetstatByFd", h_io_getstat_fd},
	{"sceIoChstat", h_io_chstat},
	{"sceIoMkdir", h_io_mkdir},
	{"sceIoRmdir", h_io_rmdir},
	{"sceIoRemove", h_io_remove},
	{"sceIoRename", h_io_rename},
	{"sceIoSync", h_io_sync},
	{"sceIoSyncByFd", h_io_sync_fd},
	{"sceIoDevctl", h_io_devctl},
	{"sceIoIoctl", h_io_ioctl},
	{"sceIoDopen", h_io_dopen},
	{"sceIoDread", h_io_dread},
	{"sceIoDclose", h_io_dclose},
	{"_sceFiosKernelOverlayResolveWithRangeSync", h_overlay_resolve_range},
	{"_sceFiosKernelOverlayResolveSync", h_overlay_resolve},
	{"_sceFiosKernelOverlayGetList", h_overlay_list},
	{"_sceFiosKernelOverlayGetRecommendedScheduler", h_overlay_scheduler},
	{"_sceFiosKernelOverlayThreadSetDisabled", h_overlay_set_disabled},
	{"_sceFiosKernelOverlayThreadIsDisabled", h_overlay_is_disabled},
	{"_sceFiosKernelOverlayAdd", h_overlay_add}, {"_sceFiosKernelOverlayAddForProcess", h_overlay_add_proc},
	{"_sceFiosKernelOverlayModify", h_overlay_modify}, {"_sceFiosKernelOverlayModifyForProcess", h_overlay_modify_proc},
	{"_sceFiosKernelOverlayGetInfo", h_overlay_info}, {"_sceFiosKernelOverlayGetInfoForProcess", h_overlay_info_proc},
	{"_sceFiosKernelOverlayRemove", h_overlay_remove}, {"_sceFiosKernelOverlayRemoveForProcess", h_overlay_remove_proc},
	{"_sceFiosKernelOverlayDHOpenSync", h_overlay_dh_open}, {"_sceFiosKernelOverlayDHReadSync", h_overlay_dh},
	{"_sceFiosKernelOverlayDHCloseSync", h_overlay_dh}, {"_sceFiosKernelOverlayDHStatSync", h_overlay_dh},
	{"_sceFiosKernelOverlayDHSyncSync", h_overlay_dh}, {"_sceFiosKernelOverlayDHChstatSync", h_overlay_dh},
	{"sceFiosOverlayResolveWithRangeSync02", h_overlay_resolve_range02}, {"sceFiosOverlayGetList02", h_overlay_list02},
	{"sceFiosOverlayGetRecommendedScheduler02", h_overlay_scheduler}, {"sceFiosOverlayThreadSetDisabled02", h_overlay_set_disabled},
	{"sceFiosOverlayThreadIsDisabled02", h_overlay_is_disabled}, {"sceFiosOverlayAddForProcess02", h_overlay_add_proc},
	{"sceFiosOverlayModifyForProcess02", h_overlay_modify_proc}, {"sceFiosOverlayGetInfoForProcess02", h_overlay_info_proc},
	{"sceFiosOverlayRemoveForProcess02", h_overlay_remove_proc},
	{0, 0},
};
