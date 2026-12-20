/*
 * A game's add-ons (additional content, DLC): the ones the player added are the game's, no others (DLC-01). On the
 * console an add-on is installed as ux0:addcont/<title>/<add-on>/, seen by the game as addcont0:<add-on>/, and its
 * licence is the player's: sceAppUtilDrmOpen answers for it, and refuses one that isn't installed. Here an add-on the
 * player added (`vitarecomp add <its PKG or folder>`, decrypted with its own licence) lies in the library as
 * decrypted/<title>/addcont/<add-on>/, and every run's <RECOMP_FS>/addcont0 links there -- so "installed" is that
 * folder being there, for DrmOpen and for the files a game opens to tell whether it owns an add-on (io.c's
 * RECOMP_ADDCONT_MARKERS).
 * Before, every add-on any game asked for counted as owned, bought or not.
 * The add-on's name is the part of its content id after "_00-" (EP9000-PCSF00243_00-KZBOTZONE0000001: up to 16
 * characters, letters, digits and '_' -- SceAppUtilDrmAddcontId is 17 bytes with its NUL).
 *
 * Senran v131 (phone log importer128, 2026-12-18 17:07): the launcher listed hundreds of DLC folders in
 * fs/addcont0, but the game saw only the 4 PKG-imported ones (CU0001FAMITSU000, CU0002DENGEKI000,
 * CU0003GABASU0000, OVAORIGINALDRESS) -- every EVD* id it polled (1220 ids) answered "not installed", only
 * the base Chunk00-05 opened, and no update layer was in the repatch list. The folder lookup here was
 * exact-case stat() while the console's filesystem (and io.c's host_path_fold for ordinary paths) ignores
 * case: a DLC zip whose folder names differ in case from the ids the game asks for (e.g. lowercase
 * evdaar0000000001 vs EVDAAR0000000001) listed in the launcher yet was invisible to DrmOpen. Lookup now
 * falls back to a case-insensitive folder match in addcont0 (a ".off-<id>" folder never matches: turning a
 * DLC off in the launcher still hides it). addcont_summary() prints the installed state once at startup
 * (update layer, DLC on/off/other names, Chunk files) so a session.log proves what is actually there
 * instead of it being inferred from "not installed" lines.
 */
#ifndef ADDCONT_H
#define ADDCONT_H
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#define ADDCONT_ERROR_NOT_INSTALLED 0x80100604u   /* (the console's answer to an add-on that isn't installed) */

/* a plausible add-on name: 1..16 of [A-Za-z0-9_] (no path, nothing that walks out of addcont0) */
static inline int addcont_name_ok(const char *id, size_t n) {
	if (n == 0 || n > 16) return 0;
	for (size_t i = 0; i < n; i++) {
		const char c = id[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return 0;
	}
	return 1;
}

/* is <fs_root>/addcont0/<id> (id: its first n characters) an installed add-on, a folder? The console's
 * filesystem ignores case, so a folder whose name matches ignoring case counts too (v131, above); when
 * matched/matched_n are given they receive the folder's real name (for the log: exact or case-differing). */
static inline int addcont_installed_as(const char *fs_root, const char *id, size_t n, char *matched, size_t matched_n) {
	if (!addcont_name_ok(id, n)) return 0;
	char p[1024]; struct stat st;
	if (snprintf(p, sizeof p, "%s/addcont0/%.*s", fs_root, (int)n, id) >= (int)sizeof p) return 0;
	if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
		if (matched && matched_n) snprintf(matched, matched_n, "%.*s", (int)n, id);
		return 1;
	}
	char d[1024];
	if (snprintf(d, sizeof d, "%s/addcont0", fs_root) >= (int)sizeof d) return 0;
	DIR *dir = opendir(d); if (!dir) return 0;
	int found = 0; struct dirent *de;
	while ((de = readdir(dir))) {
		if (strlen(de->d_name) != n || strncasecmp(de->d_name, id, n)) continue;   /* ".off-<id>" never matches */
		if (snprintf(p, sizeof p, "%s/%s", d, de->d_name) >= (int)sizeof p) continue;
		if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
			if (matched && matched_n) snprintf(matched, matched_n, "%s", de->d_name);
			found = 1; break;
		}
	}
	closedir(dir);
	return found;
}
static inline int addcont_installed(const char *fs_root, const char *id, size_t n) {
	return addcont_installed_as(fs_root, id, n, 0, 0);
}

/* a guest path under addcont0: ("addcont0:UNIT13ONLINEPASS/unlock.dat") -> is the add-on it lies in installed? */
static inline int addcont_path_installed(const char *fs_root, const char *gp) {
	if (strncasecmp(gp, "addcont0:", 9)) return 0;
	const char *rest = gp + 9;
	while (*rest == '/') rest++;
	const size_t n = strcspn(rest, "/");
	return addcont_installed(fs_root, rest, n);
}

/* ---- v131: one startup summary of the addon/update state, into session.log (main.c) ---- */
static inline int addcont_cmp_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

/* Chunk*.tpk names in <dir>/tpk, sorted, space-joined into buf; returns how many (0: no such folder) */
static inline int addcont_chunk_list(const char *dir, char *buf, size_t buf_n) {
	if (buf_n) buf[0] = 0;
	char d[1024]; if (snprintf(d, sizeof d, "%s/tpk", dir) >= (int)sizeof d) return 0;
	DIR *td = opendir(d); if (!td) return 0;
	static char names[64][40]; int n = 0; struct dirent *de;
	while ((de = readdir(td)) && n < 64) {
		const size_t l = strlen(de->d_name);
		if (l < 10 || strncasecmp(de->d_name, "Chunk", 5) || strcasecmp(de->d_name + l - 4, ".tpk")) continue;
		snprintf(names[n++], sizeof names[0], "%.39s", de->d_name);
	}
	closedir(td);
	qsort(names, (size_t)n, sizeof names[0], addcont_cmp_names);
	size_t at = 0;
	for (int i = 0; i < n && at + 1 < buf_n; i++)
		at += (size_t)snprintf(buf + at, buf_n - at, "%s%s", i ? " " : "", names[i]);
	return n;
}

/* recursive file count + bytes under dir (bounded: depth 8, 200k entries; symlinks not followed) */
static inline void addcont_tree_stats(const char *dir, int depth, long *files, long long *bytes) {
	if (depth > 8 || *files > 200000) return;
	DIR *d = opendir(dir); if (!d) return;
	struct dirent *de;
	while ((de = readdir(d))) {
		if (de->d_name[0] == '.' && (de->d_name[1] == 0 || (de->d_name[1] == '.' && de->d_name[2] == 0))) continue;
		char p[1200]; struct stat st;
		if (snprintf(p, sizeof p, "%s/%s", dir, de->d_name) >= (int)sizeof p) continue;
		if (lstat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) addcont_tree_stats(p, depth + 1, files, bytes);
		else if (S_ISREG(st.st_mode)) { (*files)++; *bytes += (long long)st.st_size; }
	}
	closedir(d);
}

static inline void addcont_print_names(FILE *out, const char *what, char (*names)[72], int n) {
	for (int i = 0; i < n; i += 8) {
		fprintf(out, "    addon summary: %s names[%d..%d]:", what, i, i + 7 < n ? i + 7 : n - 1);
		for (int j = i; j < n && j < i + 8; j++) fprintf(out, " %s", names[j]);
		fprintf(out, "\n");
	}
}

/* Print what a run starts with: the update data layer (fs/repatch/00-update: present, on/off, files,
 * filename.bin, Chunk files, import meta), the DLC folders in fs/addcont0 (on/off/other, every name,
 * empty ones, ones carrying tpk/Fnames data), and the base game's Chunk files. Bounded work: one
 * directory scan plus stat()s, no file reads except the small .import.json. */
static inline void addcont_summary(const char *fs_root, FILE *out) {
	char p[1200]; struct stat st;
	/* base chunks */
	snprintf(p, sizeof p, "%s/app0", fs_root);
	char chunks[1024]; const int n_base = addcont_chunk_list(p, chunks, sizeof chunks);
	fprintf(out, "    addon summary: fs=%s base app0 chunks %d: %s\n", fs_root, n_base, n_base ? chunks : "(none)");
	/* update layer */
	snprintf(p, sizeof p, "%s/repatch/00-update", fs_root);
	if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
		char off[1200]; snprintf(off, sizeof off, "%s/repatch/00-update.off", fs_root);
		long files = 0; long long bytes = 0; addcont_tree_stats(p, 0, &files, &bytes);
		char fn[1200]; snprintf(fn, sizeof fn, "%.1100s/Fnames/filename.bin", p);
		const int have_fn = stat(fn, &st) == 0 && S_ISREG(st.st_mode);
		const int n_up = addcont_chunk_list(p, chunks, sizeof chunks);
		fprintf(out, "    addon summary: update layer PRESENT %s files=%ld bytes=%lld filename.bin=%s chunks %d: %s\n",
		        stat(off, &st) == 0 ? "OFF (.off marker)" : "ON", files, bytes,
		        have_fn ? "yes" : "no", n_up, n_up ? chunks : "(none)");
		char meta[1200]; snprintf(meta, sizeof meta, "%.1100s/.import.json", p);
		FILE *f = fopen(meta, "rb");
		if (f) { char line[256] = ""; if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0;
			fprintf(out, "    addon summary: update .import.json: %s\n", line); } fclose(f); }
	} else fprintf(out, "    addon summary: update layer ABSENT (no fs/repatch/00-update; base data only)\n");
	/* DLC folders */
	char d[1024]; snprintf(d, sizeof d, "%s/addcont0", fs_root);
	DIR *dir = opendir(d);
	if (!dir) { fprintf(out, "    addon summary: dlc addcont0 ABSENT (no DLC installed)\n"); return; }
	enum { CAP = 4096 };
	char (*on)[72] = malloc((size_t)CAP * sizeof *on), (*off)[72] = malloc((size_t)CAP * sizeof *off),
	     (*other)[72] = malloc((size_t)CAP * sizeof *other);
	if (!on || !off || !other) { free(on); free(off); free(other); closedir(dir); return; }
	int n_on = 0, n_off = 0, n_other = 0, n_empty = 0, n_data = 0; struct dirent *de;
	while ((de = readdir(dir))) {
		if (de->d_name[0] == '.' && (de->d_name[1] == 0 || (de->d_name[1] == '.' && de->d_name[2] == 0))) continue;
		if (snprintf(p, sizeof p, "%s/%s", d, de->d_name) >= (int)sizeof p) continue;
		const int is_dir = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
		if (is_dir && !strncmp(de->d_name, ".off-", 5) && addcont_name_ok(de->d_name + 5, strlen(de->d_name + 5))) {
			if (n_off < CAP) snprintf(off[n_off], sizeof off[0], "%.71s", de->d_name + 5);
			n_off++;
		} else if (is_dir && addcont_name_ok(de->d_name, strlen(de->d_name))) {
			if (n_on < CAP) snprintf(on[n_on], sizeof on[0], "%.71s", de->d_name);
			n_on++;
			DIR *sub = opendir(p); int any = 0;
			if (sub) { struct dirent *se; while ((se = readdir(sub))) if (se->d_name[0] != '.') { any = 1; break; } closedir(sub); }
			if (!any) n_empty++;
			char sub_p[1200];
			snprintf(sub_p, sizeof sub_p, "%.1100s/tpk", p);
			const int has_tpk = stat(sub_p, &st) == 0 && S_ISDIR(st.st_mode);
			snprintf(sub_p, sizeof sub_p, "%.1100s/Fnames/filename.bin", p);
			const int has_fn = stat(sub_p, &st) == 0 && S_ISREG(st.st_mode);
			if (has_tpk || has_fn) n_data++;
		} else {
			if (n_other < CAP) snprintf(other[n_other], sizeof other[0], "%.70s%s", de->d_name, is_dir ? "/" : "");
			n_other++;
		}
	}
	closedir(dir);
	fprintf(out, "    addon summary: dlc on=%d off=%d other=%d empty_on=%d with_tpk_or_filename=%d\n",
	        n_on, n_off, n_other, n_empty, n_data);
	qsort(on, (size_t)(n_on < CAP ? n_on : CAP), sizeof on[0], addcont_cmp_names);
	qsort(off, (size_t)(n_off < CAP ? n_off : CAP), sizeof off[0], addcont_cmp_names);
	qsort(other, (size_t)(n_other < CAP ? n_other : CAP), sizeof other[0], addcont_cmp_names);
	addcont_print_names(out, "dlc on", on, n_on < CAP ? n_on : CAP);
	addcont_print_names(out, "dlc off", off, n_off < CAP ? n_off : CAP);
	addcont_print_names(out, "addcont0 other", other, n_other < CAP ? n_other : CAP);
	free(on); free(off); free(other);
}

#endif
