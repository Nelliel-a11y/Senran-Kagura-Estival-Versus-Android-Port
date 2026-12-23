/* Senran v10: host thread placement (see thread_place.h).
 *
 * Why: on Nelliel's Unisoc T820 (little capacity 336, big 1024 -- a ~3x ratio) the
 * v9 combat drop was guest CPU/spin/contention, not the renderer: the serial
 * aq_worker translating every draw and the game's CpuFunc/GpuFunc threads (pinned
 * by the game to single Vita cores, 0x10000/0x20000) were free to land on little
 * cores or share a big one. Here each critical role gets its own big core:
 * aq_worker first (its slot is reserved when the topology is first read, so a
 * guest thread starting earlier cannot take it), then the window/present thread
 * and each single-core guest mask in the order they first ask. Two critical
 * threads are never pinned to the same single core; when the big cores run out
 * the role is pinned to the whole big set instead (the scheduler can still keep
 * it off the little cores) and the log says so.
 *
 * Senran v11: guest threads the game leaves on USER_ALL (0x70000), a multi-core mask or
 * unpinned (affinity 0, which the kernel reports as USER_ALL) are pinned to the big set
 * together -- not one core each. In v10 they were left alone and, with the big cores
 * reserved by the single-core pins, the scheduler pushed them (CRI's Server Manager among
 * them) onto little cores at ~1/3 capacity. The aq_worker's reserved core is excluded from
 * the shared set when there are at least two big cores, so the serial draw path keeps its
 * core to itself; the window/GpuFunc/CpuFunc cores stay in the set (the scheduler moves
 * movable threads off a busy pinned core). Helper threads (shader/pipeline build workers,
 * the fence poller) go to the little cores as in v8.
 *
 * Kill switches: RECOMP_THREAD_PLACE=0 (all), RECOMP_THREAD_PLACE_AQ=0,
 * RECOMP_THREAD_PLACE_GUEST=0 (all guest), RECOMP_THREAD_PLACE_GUEST_ALL=0 (only the
 * v11 multi-core/USER_ALL pinning; single-core pins stay), RECOMP_THREAD_PLACE_WINDOW=0,
 * RECOMP_WORKER_AFFINITY=0 (the little-core helpers, as before). Every decision
 * is logged once per role/mask: "place: ...". */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/resource.h>
#include "thread_place.h"
#include "thread_dyn.h"   /* v109 dynamic placement decision */
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <dirent.h>   /* vc215 census2big: /proc/self/task enumeration */
#ifdef __linux__
#include <sched.h>
#endif

static int env_off(const char *name) { const char *e = getenv(name); return e && *e == '0'; }
/* Senran v81 thread_mode=1 (Helio G80 / exactly 2 big cores, individually
 * selectable, default 0 = v80 placement): the serial aq_worker keeps one
 * big core to itself; window/present and every guest thread share the
 * other big core instead of single-core guest masks spilling onto the
 * aq core via the whole big set. Helpers stay on little cores. Any other
 * topology falls back to the normal placement. RECOMP_THREAD_MODE is set
 * by NativActivity from the saved thread_mode setting each launch. */
/* vc216 (Claude patch): count big cores from cpu_capacity over the
 * cpus this process may use (affinity-aware, same rule as
 * tp_init_locked: big = capacity above the lowest). Safe to call
 * before tp_init_locked; result cached by thread_mode(). */
static int tp_count_big_cores(void) {
	long cap[64], lo = -1; int n = 0, big = 0;
#ifdef __linux__
	cpu_set_t cur; int have_aff = !sched_getaffinity(0, sizeof cur, &cur);
#endif
	for (int i = 0; i < 64; i++) {
#ifdef __linux__
		if (have_aff && i < CPU_SETSIZE && !CPU_ISSET(i, &cur)) continue;
#endif
		char path[96]; snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpu_capacity", i);
		FILE *f = fopen(path, "r"); if (!f) continue;
		long v = 0; if (fscanf(f, "%ld", &v) == 1 && v > 0) { cap[n++] = v; if (lo < 0 || v < lo) lo = v; }
		fclose(f);
	}
	for (int i = 0; i < n; i++) if (cap[i] > lo) big++;
	return big;
}
static int thread_mode(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_THREAD_MODE");
		int m = e ? atoi(e) : 0; if (m < 0 || m > 3) m = 0;
		if (m == 3) {
			const char *keep = getenv("RECOMP_2BIG_DYNAMIC");
			int eff = thread_dyn_effective_mode(m, tp_count_big_cores(), keep && *keep == '1');
			if (eff != m) fprintf(stderr, "    place: 2BIG dynamic-2big -> Normal (vc216, RECOMP_2BIG_DYNAMIC=1 restores)\n");
			m = eff;
		}
		v = m;
	}
	return v;
}
static int thread_mode_g80(void) { return thread_mode() == 1; }
/* Senran v104 mode 2 (Normal+audio stabil, restored at Nelliel's request:
 * "stabilkan mode thread ketiga itu saja"). Evidence: v100 mode 2 (SDL era)
 * kept audio safe but flickered -- CRI Atom AudioOut / CRI Server Manager
 * were allowed onto ALL big cores including the aq/render core; T612
 * present dropped 227/repeat 343 + black flicker vs Normal 11/97.
 * v104 keeps the CRI protection, removes the cause: CRI threads are pinned
 * to the big cores EXCLUDING the aq core (and excluding the window/present
 * core too when >=3 big cores), with a best-effort nice -5; on exactly
 * 2 big cores (T612/G80) single-core guest masks also share the non-aq big
 * core (as mode 1) so nothing guest-side takes the serial aq core. No
 * banking/tail-replay/splice (v101, rejected). Default stays Normal. */
static int thread_mode_audio(void) { return thread_mode() == 2; }
/* Senran v109/v112 mode 3 Dynamic (J-Stars-style, own implementation):
 * CRI audio threads get the v104 aq-exclusion + nice -16 best-effort
 * (v112; the Cubeb/AAudio callback too, where identifiable); movable
 * USER_ALL guest threads are registered and a monitor promotes the
 * busiest onto a big core and evicts light movable threads to the little
 * set under the thread_dyn.h hysteresis/cooldown.
 * v115 (G85 v114 log: aq cpu6 alone, window/GpuFunc/CpuFunc/display/
 * CRI/movable all piled on cpu7, monitor evicted 3 light threads once
 * and never promoted; Normal was better because GpuFunc/CpuFunc get
 * the big set cpu6+cpu7 there): Dynamic initial placement now is
 *  - 2 big: aq big[0], window big[1], CRI not-aq nice -16, GpuFunc/
 *    CpuFunc limited-movable on the whole big set (monitor may pin the
 *    busiest to the cooler big core), other single-core guest threads
 *    on the non-aq core, light movable threads start on the little set
 *    and only the busiest (>=15%) is promoted to the non-aq core;
 *  - >=4 big: aq/window/GpuFunc/CpuFunc on separate reserved cores,
 *    movable start little, busiest promoted to a remaining big core,
 *    audio outside aq/window.
 * Every v115 branch is gated on thread_mode_dynamic(): Normal (0),
 * G80 2-big (1) and Normal+audio-stabil (2) placement code paths are
 * byte-for-byte the v114 ones. */
static int thread_mode_dynamic(void) { return thread_mode() == 3; }
static int audio_guest_name(const char *n) { return n && (!strcmp(n, "CRI Atom AudioOut") || !strcmp(n, "CRI Server Manager")); }
static int place_on(void) { static int v = -1; if (v < 0) v = !env_off("RECOMP_THREAD_PLACE"); return v; }

#ifdef __linux__
#define TP_MAXCPU 64
static pthread_mutex_t tp_m = PTHREAD_MUTEX_INITIALIZER;
static int tp_ready;                 /* topology read (under tp_m) */
static int tp_big[TP_MAXCPU], tp_nbig;       /* big cpu ids, capacity descending */
static long tp_cap[TP_MAXCPU];               /* per cpu id, -1 unknown */
static int tp_little[TP_MAXCPU], tp_nlittle;
static int tp_taken[TP_MAXCPU];              /* big slot index -> reserved for a critical role */
static int tp_aq_cpu = -2;                   /* -2 unassigned, -1 big set, else cpu id */
static int tp_window_cpu = -2;
static int tp_gpu_cpu = -2, tp_cpu_cpu = -2; /* v115 Dynamic >=4 big: reserved GpuFunc/CpuFunc cores */
static int tp_guest_cpu[3] = { -2, -2, -2 }; /* per Vita core mask index */
static int tp_little_logged;

/* read cpu_capacity for the cpus this process may use; big = above the lowest
 * capacity present. tp_m held. Logs the topology once. */
static void tp_init_locked(void) {
	if (tp_ready) return;
	tp_ready = 1;
	for (int i = 0; i < TP_MAXCPU; i++) tp_cap[i] = -1;
	cpu_set_t cur;
	if (sched_getaffinity(0, sizeof cur, &cur)) { fprintf(stderr, "    place: sched_getaffinity failed, thread placement off\n"); return; }
	long lo = -1, hi = -1; int n = 0;
	for (int i = 0; i < TP_MAXCPU && i < CPU_SETSIZE; i++) {
		if (!CPU_ISSET(i, &cur)) continue;
		char path[96]; snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpu_capacity", i);
		FILE *f = fopen(path, "r"); if (!f) continue;
		long v = -1; if (fscanf(f, "%ld", &v) == 1 && v > 0) { tp_cap[i] = v; n++; if (lo < 0 || v < lo) lo = v; if (v > hi) hi = v; }
		fclose(f);
	}
	if (n < 2 || lo == hi) { fprintf(stderr, "    place: cpu_capacity unavailable or uniform (%d cpus), thread placement off\n", n); return; }
	for (int i = 0; i < TP_MAXCPU; i++) {
		if (tp_cap[i] < 0) continue;
		if (tp_cap[i] == lo) tp_little[tp_nlittle++] = i;
		else tp_big[tp_nbig++] = i;
	}
	/* big cores best first: capacity descending, cpu id ascending */
	for (int a = 1; a < tp_nbig; a++) for (int b = a; b > 0; b--) {
		int x = tp_big[b - 1], y = tp_big[b];
		if (tp_cap[x] > tp_cap[y] || (tp_cap[x] == tp_cap[y] && x < y)) break;
		tp_big[b - 1] = y; tp_big[b] = x;
	}
	char line[512]; int len = snprintf(line, sizeof line, "    place: topology big [");
	for (int i = 0; i < tp_nbig && len < (int)sizeof line - 24; i++) len += snprintf(line + len, sizeof line - (size_t)len, "%scpu%d:%ld", i ? " " : "", tp_big[i], tp_cap[tp_big[i]]);
	len += snprintf(line + len, sizeof line - (size_t)len, "] little [");
	for (int i = 0; i < tp_nlittle && len < (int)sizeof line - 24; i++) len += snprintf(line + len, sizeof line - (size_t)len, "%scpu%d:%ld", i ? " " : "", tp_little[i], tp_cap[tp_little[i]]);
	snprintf(line + len, sizeof line - (size_t)len, "] thread_mode %s\n",
	         thread_mode_g80() && tp_nbig == 2 ? "g80-2big" : thread_mode_dynamic() ? (tp_nbig == 2 ? "dynamic-2big(v115 limited)" : tp_nbig >= 4 ? "dynamic-4big(v115 separate)" : "dynamic") : thread_mode_audio() ? "normal+audio-stabil" : "normal");
	fputs(line, stderr);
	/* reserve the aq_worker's slot up front: it is the serial draw path, and it
	 * starts later than the window and guest threads */
	if (tp_nbig && !env_off("RECOMP_THREAD_PLACE_AQ")) { tp_aq_cpu = tp_big[0]; tp_taken[0] = 1; }
	/* v115 Dynamic >=4 big cores: reserve window/GpuFunc/CpuFunc cores up
	 * front (aq already holds big[0]) so arrival order cannot steal them
	 * -- SceGxmDisplayQueue asks before GpuFunc/CpuFunc and used to take
	 * the third core, leaving CpuFunc on the whole big set. Dynamic
	 * only: Normal/audio-stabil slot allocation is untouched. */
	if (thread_mode_dynamic() && tp_nbig >= 4) {
		tp_window_cpu = tp_big[1]; tp_taken[1] = 1;
		tp_gpu_cpu = tp_big[2]; tp_taken[2] = 1;
		tp_cpu_cpu = tp_big[3]; tp_taken[3] = 1;
	}
}

int thread_place_big_cores(void) { pthread_mutex_lock(&tp_m); tp_init_locked(); int n = tp_nbig; pthread_mutex_unlock(&tp_m); return n; }
/* a free big core for a critical role, or -1 (none left: the big set). tp_m held. */
static int tp_take_locked(void) {
	for (int i = 0; i < tp_nbig; i++) if (!tp_taken[i]) { tp_taken[i] = 1; return tp_big[i]; }
	return -1;
}

static void tp_pin(const char *role, int cpu) {
	if (!tp_nbig) return;
	cpu_set_t set; CPU_ZERO(&set);
	if (cpu >= 0) CPU_SET(cpu, &set);
	else for (int i = 0; i < tp_nbig; i++) CPU_SET(tp_big[i], &set);
	if (sched_setaffinity(0, sizeof set, &set))
		fprintf(stderr, "    place: %s: affinity failed, left unpinned\n", role);
	else if (cpu >= 0)
		fprintf(stderr, "    place: %s -> cpu%d (capacity %ld)\n", role, cpu, tp_cap[cpu]);
	else
		fprintf(stderr, "    place: %s -> big set (%d cores, no free big core for it alone)\n", role, tp_nbig);
}

/* v115: pin the calling thread to an explicit cpu set (Dynamic paths
 * only; Normal keeps tp_pin / the v11 big-set code below). */
static void tp_pin_cpus(const char *role, const int *cpus, int n, const char *what) {
	cpu_set_t set; CPU_ZERO(&set); char list[160]; int len = 0; list[0] = 0;
	for (int i = 0; i < n; i++) { CPU_SET(cpus[i], &set);
		len += snprintf(list + len, sizeof list - (size_t)len, "%scpu%d", i ? " " : "", cpus[i]); }
	if (sched_setaffinity(0, sizeof set, &set))
		fprintf(stderr, "    place: %s: affinity failed, left unpinned\n", role);
	else
		fprintf(stderr, "    place: %s -> %s [%s]\n", role, what, list);
}
/* vc203 frame-chain nice (thread_dyn_frame_nice): Dynamic exactly-2-big
 * only, CRI keeps its proven -16 and the chain is raised toward it.
 * Best-effort like tp_pin_audio; refusal is logged, affinity unchanged.
 * RECOMP_FRAME_NICE=0 restores the old -4-for-everyone host priority. */
static void tp_frame_nice(const char *name) {
	if (!thread_mode_dynamic() || env_off("RECOMP_FRAME_NICE")) return;
	pthread_mutex_lock(&tp_m); tp_init_locked(); int nbig = tp_nbig; pthread_mutex_unlock(&tp_m);
	int want = thread_dyn_frame_nice(name, thread_mode(), nbig);
	if (!want) return;
	int before = getpriority(PRIO_PROCESS, 0);
	errno = 0; int rc = setpriority(PRIO_PROCESS, 0, want); int err = errno;
	int after = getpriority(PRIO_PROCESS, 0);
	fprintf(stderr, "    place: frame-chain '%s' priority nice %d->%d (want %d, dynamic 2-big) %s\n",
	        name ? name : "?", before, after, want,
	        rc ? (err == EPERM || err == EACCES ? "REFUSED (affinity only)" : "FAILED") : "ok");
}
/* vc203 job fibers (thread_dyn_fiber_job_critical): Deploy/Load/ADV
 * strands are host threads no guest placement ever touched. Called from
 * fiber_main and from fiber_park wake/restart, so a parked strand that
 * inherited little affinity is moved before it runs guest code again.
 * Repeat calls on the same strand+name are one pointer compare (names
 * are interned in kernel.c); a revived fiber with a new name re-checks. */
void thread_place_fiber(const char *name) {
	static __thread const char *last_name;
	static __thread int last_done;
	if (last_done && last_name == name) return;
	last_name = name; last_done = 1;
	if (!place_on() || !thread_mode_dynamic() || env_off("RECOMP_FIBER_BIG")) return;
	pthread_mutex_lock(&tp_m); tp_init_locked();
	int nbig = tp_nbig; int big[TP_MAXCPU]; memcpy(big, tp_big, sizeof big);
	pthread_mutex_unlock(&tp_m);
	if (!thread_dyn_fiber_job_critical(name, nbig)) return;
	char role[96]; snprintf(role, sizeof role, "fiber '%s' dynamic job-producer-critical", name);
	tp_pin_cpus(role, big, 2, "big set (queue fix, 2-big only, never little)");
	tp_frame_nice(name);
}
static void tp_dyn_register_kind(const char *name, int kind);
/* v104 mode 2 / v112 Dynamic: pin an audio thread to the big cores minus
 * the aq core (minus the window/present core too when >=3 big cores),
 * best-effort nice -5 (mode 2, unchanged) / -16 (Dynamic); unprivileged
 * Android may refuse, logged either way. */
static void tp_pin_audio(const char *name) {
	pthread_mutex_lock(&tp_m); tp_init_locked();
	int nbig = tp_nbig, aq_cpu = tp_aq_cpu, win_cpu = tp_window_cpu;
	int cpus[TP_MAXCPU]; memcpy(cpus, tp_big, sizeof cpus);
	pthread_mutex_unlock(&tp_m);
	if (!nbig) return;
	cpu_set_t set; CPU_ZERO(&set); int nset = 0; char list[128]; int len = 0; list[0] = 0;
	for (int i = 0; i < nbig; i++) {
		if (nbig >= 2 && cpus[i] == aq_cpu) continue;              /* never the aq/render core (v100 flicker cause) */
		if (nbig >= 3 && win_cpu >= 0 && cpus[i] == win_cpu) continue; /* keep present core clear when there is room */
		CPU_SET(cpus[i], &set); nset++;
		len += snprintf(list + len, sizeof list - (size_t)len, "%scpu%d", nset > 1 ? " " : "", cpus[i]);
	}
	if (!nset) return;
	int aff = sched_setaffinity(0, sizeof set, &set);
	int want_nice = thread_dyn_audio_nice(thread_mode());
	int nice_before = getpriority(PRIO_PROCESS, 0);
	errno = 0; int nice_rc = want_nice ? setpriority(PRIO_PROCESS, 0, want_nice) : 0; int nice_err = errno;
	int nice_after = getpriority(PRIO_PROCESS, 0);
	fprintf(stderr, "    place: audio '%s' %s -> big [%s] (aq cpu%d excluded%s) affinity %s priority nice %d->%d (want %d) %s\n",
	        name ? name : "?", thread_mode_dynamic() ? "dynamic v115" : "audio-stabil v104",
	        list, aq_cpu, nbig >= 3 && win_cpu >= 0 ? ", window core excluded" : "",
	        aff ? "FAILED" : "ok", nice_before, nice_after, want_nice,
	        nice_rc ? (nice_err == EPERM || nice_err == EACCES ? "REFUSED (affinity only)" : "FAILED") : "ok");
	tp_dyn_register_kind(name, TDYN_AUDIO);   /* protected: load accounting only, never evicted */
}


/* v109/v112 dynamic registry: movable guest threads (USER_ALL/multi-core)
 * plus protected audio/critical threads for load accounting. Monitor runs
 * in Dynamic mode on >=2 big cores (v112: 2-big included). */
#define TP_DYN_MAX 64
static struct { pid_t tid; char name[48]; unsigned long long last_ticks; int kind; int dead; } tp_dyn[TP_DYN_MAX];
static int tp_dyn_n, tp_dyn_started;
static ThreadDynState tp_dyn_st;
static void tp_dyn_register_kind(const char *name, int kind) {
	if (!thread_mode_dynamic()) return;
	pthread_mutex_lock(&tp_m); tp_init_locked();
	int nbig = tp_nbig; pthread_mutex_unlock(&tp_m);
	if (nbig < 2) return;
	pid_t tid = (pid_t)syscall(SYS_gettid);
	pthread_mutex_lock(&tp_m);
	for (int i = 0; i < tp_dyn_n; i++) if (tp_dyn[i].tid == tid) {
		if (kind != TDYN_MOVABLE) tp_dyn[i].kind = kind;   /* protection wins */
		pthread_mutex_unlock(&tp_m); return;
	}
	if (tp_dyn_n < TP_DYN_MAX) {
		tp_dyn[tp_dyn_n].tid = tid; tp_dyn[tp_dyn_n].last_ticks = 0;
		tp_dyn[tp_dyn_n].kind = kind; tp_dyn[tp_dyn_n].dead = 0;
		snprintf(tp_dyn[tp_dyn_n].name, sizeof tp_dyn[0].name, "%s", name ? name : "?");
		tp_dyn_n++;
	}
	int start = !tp_dyn_started; tp_dyn_started = 1;
	pthread_mutex_unlock(&tp_m);
	if (start) {
		extern void *tp_dyn_monitor(void *);
		pthread_t th; if (!pthread_create(&th, 0, tp_dyn_monitor, 0)) pthread_detach(th);
		fprintf(stderr, "    place: dynamic monitor on v115 (2s sample, hysteresis pressure x3, 10s cooldown, 2-big: aq/window separate, GpuFunc/CpuFunc limited-movable big set + rebalance to cooler big core, movable start little, promote stranded>=15 to non-aq big, evict light<12 when hot>45; >=4-big: aq/window/GpuFunc/CpuFunc separate, promote busiest movable to remaining big, audio outside aq/window nice-16; top-threads log 10s, %d big cores)\n", nbig);
	}
}
static void tp_dyn_register(const char *name) { tp_dyn_register_kind(name, TDYN_MOVABLE); }
int thread_place_dynamic_on(void) { return thread_mode_dynamic(); }
void thread_place_audio_host(const char *name) {
	if (!thread_mode_dynamic() || !place_on()) return;   /* other modes unchanged */
	/* once per callback thread: the registry dedups, but affinity/nice
	 * must not be re-applied (and re-logged) on every audio callback */
	pid_t tid = (pid_t)syscall(SYS_gettid);
	pthread_mutex_lock(&tp_m);
	for (int i = 0; i < tp_dyn_n; i++) if (tp_dyn[i].tid == tid && tp_dyn[i].kind == TDYN_AUDIO) {
		pthread_mutex_unlock(&tp_m); return;
	}
	pthread_mutex_unlock(&tp_m);
	tp_pin_audio(name);
}
static unsigned long long tp_thread_ticks(pid_t tid, int *cpu_out) {
	char path[64]; snprintf(path, sizeof path, "/proc/self/task/%d/stat", (int)tid);
	FILE *f = fopen(path, "r"); if (!f) return 0;
	char buf[1024]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f);
	if (!n) return 0; buf[n] = 0;
	return thread_dyn_parse_stat(buf, cpu_out);   /* v114: shared, tested parser */
}
/* vc215 census2big (Dynamic exactly-2-big only, every ~10 s): the
 * monitor's bigload sums REGISTERED threads only -- vc215 battle median
 * ~110 points on G85 / ~90 on T612 while cpu_game_pct says the process
 * burns ~192 / ~176 points (24/22% of 8 cores), so ~80 points of CPU
 * (fiber strands, driver/Java/SDL threads, perf duty) were invisible
 * to every placement decision. Enumerate /proc/self/task, diff ticks
 * against the previous census, and log total vs registered vs
 * unregistered by affinity class plus the busiest unregistered names.
 * Read-only instrumentation; no affinity is changed here. */
#define TP_CENSUS_MAX 320
static struct { pid_t tid; unsigned long long ticks; } tp_census_prev[TP_CENSUS_MAX];
static int tp_census_prev_n; static long tp_census_prev_s;
static void tp_census_2big(const int *big, int nbig, const int *little, int nlittle,
                           const pid_t *reg_tids, int nreg, long hz) {
	long now_s = (long)time(0);
	DIR *dir = opendir("/proc/self/task");
	if (!dir) return;
	struct { pid_t tid; unsigned long long ticks; int cpu; int aff; char name[32]; } cur[TP_CENSUS_MAX];
	int ncur = 0;
	struct dirent *de;
	while ((de = readdir(dir)) && ncur < TP_CENSUS_MAX) {
		pid_t tid = (pid_t)atoi(de->d_name);
		if (tid <= 0) continue;
		char path[64]; snprintf(path, sizeof path, "/proc/self/task/%d/stat", (int)tid);
		FILE *f = fopen(path, "r"); if (!f) continue;
		char buf[1024]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f);
		if (!n) continue;
		buf[n] = 0;
		int cpu = -1; unsigned long long ticks = thread_dyn_parse_stat(buf, &cpu);
		if (!ticks) continue;
		cur[ncur].tid = tid; cur[ncur].ticks = ticks; cur[ncur].cpu = cpu;
		const char *lp = strchr(buf, '('), *rp = strrchr(buf, ')');
		if (lp && rp && rp > lp + 1) snprintf(cur[ncur].name, sizeof cur[0].name, "%.*s",
		                                      (int)(rp - lp - 1), lp + 1);
		else snprintf(cur[ncur].name, sizeof cur[0].name, "?");
		/* affinity class: 0 big-only, 1 little-only, 2 mixed/unpinned */
		int any_big = 0, any_little = 0;
		cpu_set_t aff;
		if (!sched_getaffinity(tid, sizeof aff, &aff)) {
			for (int b = 0; b < nbig; b++) if (CPU_ISSET(big[b], &aff)) any_big = 1;
			for (int l = 0; l < nlittle; l++) if (CPU_ISSET(little[l], &aff)) any_little = 1;
		}
		cur[ncur].aff = any_big && !any_little ? 0 : any_little && !any_big ? 1 : 2;
		ncur++;
	}
	closedir(dir);
	long dt = now_s - tp_census_prev_s;
	if (tp_census_prev_n && dt > 0) {
		long tot = 0, reg = 0, unreg = 0, by_aff[3] = {0, 0, 0};
		int top[5] = {-1, -1, -1, -1, -1}; long top_pct[5] = {0, 0, 0, 0, 0};
		for (int i = 0; i < ncur; i++) {
			unsigned long long prev = 0; int found = 0;
			for (int j = 0; j < tp_census_prev_n; j++)
				if (tp_census_prev[j].tid == cur[i].tid) { prev = tp_census_prev[j].ticks; found = 1; break; }
			if (!found || cur[i].ticks < prev) continue;
			long pct = (long)((cur[i].ticks - prev) * 100 / (unsigned long long)(hz * dt));
			int is_reg = 0;
			for (int j = 0; j < nreg; j++) if (reg_tids[j] == cur[i].tid) { is_reg = 1; break; }
			tot += pct; by_aff[cur[i].aff] += pct;
			if (is_reg) reg += pct;
			else {
				unreg += pct;
				for (int k = 0; k < 5; k++) if (pct > top_pct[k]) {
					for (int m = 4; m > k; m--) { top[m] = top[m - 1]; top_pct[m] = top_pct[m - 1]; }
					top[k] = i; top_pct[k] = pct; break;
				}
			}
		}
		char line[900]; int len = snprintf(line, sizeof line,
			"    place: census2big threads %d total %ld%% registered %ld%% unregistered %ld%% (affinity big-only %ld%% little-only %ld%% mixed %ld%%) top-unreg:",
			ncur, tot, reg, unreg, by_aff[0], by_aff[1], by_aff[2]);
		for (int k = 0; k < 5 && top[k] >= 0 && len < (int)sizeof line - 80; k++)
			len += snprintf(line + len, sizeof line - (size_t)len, " '%s' tid%d %ld%% cpu%d %s;",
				cur[top[k]].name, (int)cur[top[k]].tid, top_pct[k], cur[top[k]].cpu,
				cur[top[k]].aff == 0 ? "big" : cur[top[k]].aff == 1 ? "little" : "mixed");
		fprintf(stderr, "%s\n", line);
	}
	tp_census_prev_n = 0;
	for (int i = 0; i < ncur && tp_census_prev_n < TP_CENSUS_MAX; i++) {
		tp_census_prev[tp_census_prev_n].tid = cur[i].tid;
		tp_census_prev[tp_census_prev_n].ticks = cur[i].ticks;
		tp_census_prev_n++;
	}
	tp_census_prev_s = now_s;
}
void *tp_dyn_monitor(void *arg) {
	(void)arg;
	thread_place_little_2big("dynamic monitor");   /* vc215: inherits window core otherwise */
	const long hz = sysconf(_SC_CLK_TCK) > 0 ? sysconf(_SC_CLK_TCK) : 100;
	long sample_no = 0;
	long rebalance_suppressed = 0;   /* vc215: limited pins not applied (big set kept) */
	for (;;) {
		struct timespec ts = {2, 0}; nanosleep(&ts, 0);
		pthread_mutex_lock(&tp_m); tp_init_locked();
		int nbig = tp_nbig, aq_cpu = tp_aq_cpu, win_cpu = tp_window_cpu, nd = tp_dyn_n;
		int nlittle = tp_nlittle;
		int big[TP_MAXCPU], little[TP_MAXCPU];
		memcpy(big, tp_big, sizeof big); memcpy(little, tp_little, sizeof little);
		struct { pid_t tid; char name[48]; unsigned long long last; int kind; } snap[TP_DYN_MAX];
		for (int i = 0; i < nd; i++) { snap[i].tid = tp_dyn[i].tid; snap[i].last = tp_dyn[i].last_ticks; snap[i].kind = tp_dyn[i].kind; snprintf(snap[i].name, sizeof snap[i].name, "%s", tp_dyn[i].name); }
		pthread_mutex_unlock(&tp_m);
		if (nbig < 2 || !nd) continue;
		int big_load[TP_MAXCPU] = {0};   /* per big slot, percent of one core over 2 s, all registered threads */
		ThreadDynThread th[TP_DYN_MAX];
		for (int i = 0; i < nd; i++) {
			int cpu = -1; unsigned long long ticks = tp_thread_ticks(snap[i].tid, &cpu);
			int pct = 0;
			if (ticks && snap[i].last && ticks >= snap[i].last)
				pct = (int)((ticks - snap[i].last) * 100 / (unsigned long long)(hz * 2));
			th[i].load_pct = pct; th[i].cpu = cpu; th[i].kind = snap[i].kind;
			/* v114: on_big from AFFINITY (where the thread may run), not the
			 * processor field (where it last ran -- an idle evicted thread
			 * could read as on-big and vice versa). big_load still sums by
			 * last-run cpu. */
			th[i].on_big = 0; th[i].pinned_cpu = -1;
			{ cpu_set_t aff; if (!sched_getaffinity(snap[i].tid, sizeof aff, &aff)) {
				int any_big = 0, any_little = 0, nallowed = 0, only = -1;
				for (int b = 0; b < nbig; b++) if (CPU_ISSET(big[b], &aff)) { any_big = 1; nallowed++; only = big[b]; }
				for (int l = 0; l < nlittle; l++) if (CPU_ISSET(little[l], &aff)) { any_little = 1; nallowed++; only = little[l]; }
				th[i].on_big = any_big && !any_little;
				if (nallowed == 1) th[i].pinned_cpu = only;   /* v115: limited rebalance candidate gate */
			  } else for (int b = 0; b < nbig; b++) if (big[b] == cpu) th[i].on_big = 1; }
			for (int b = 0; b < nbig; b++) if (big[b] == cpu) big_load[b] += pct;
			pthread_mutex_lock(&tp_m);
			for (int j = 0; j < tp_dyn_n; j++) if (tp_dyn[j].tid == snap[i].tid) {
				tp_dyn[j].last_ticks = ticks;
				tp_dyn[j].dead = ticks ? 0 : tp_dyn[j].dead + 1;
			}
			pthread_mutex_unlock(&tp_m);
		}
		/* prune threads gone for 2 samples so guest-thread churn cannot
		 * fill the registry (their tids may be reused by new threads) */
		pthread_mutex_lock(&tp_m);
		for (int j = tp_dyn_n - 1; j >= 0; j--) if (tp_dyn[j].dead >= 2) {
			tp_dyn[j] = tp_dyn[--tp_dyn_n];
		}
		pthread_mutex_unlock(&tp_m);
		ThreadDynPlan plan = thread_dyn_plan(th, nd, big, big_load, nbig, aq_cpu, win_cpu, nlittle);
		if (++sample_no % 5 == 1) {   /* v114: ~10 s top-threads proof line */
			int idx[TP_DYN_MAX]; for (int i = 0; i < nd; i++) idx[i] = i;
			for (int a = 0; a < nd; a++) for (int b = a + 1; b < nd; b++)
				if (th[idx[b]].load_pct > th[idx[a]].load_pct) { int t = idx[a]; idx[a] = idx[b]; idx[b] = t; }
			char line[1100]; int len = snprintf(line, sizeof line,
				"    place: dynamic top v115 (aq cpu%d win cpu%d bigload", aq_cpu, win_cpu);
			for (int b = 0; b < nbig && len < (int)sizeof line - 200; b++)
				len += snprintf(line + len, sizeof line - (size_t)len, " cpu%d=%d%%", big[b], big_load[b]);
			len += snprintf(line + len, sizeof line - (size_t)len,
				" pressure %d%% promote %d evict %d rebalance %d->cpu%d):",
				plan.pressure_pct, plan.promote, plan.nevict, plan.rebalance, plan.rebalance_cpu);
			for (int a = 0; a < nd && a < 8 && len < (int)sizeof line - 80; a++) { int i = idx[a];
				len += snprintf(line + len, sizeof line - (size_t)len, " '%s' tid%d %d%% cpu%d %s%s;",
					snap[i].name, (int)snap[i].tid, th[i].load_pct, th[i].cpu,
					th[i].kind == TDYN_AUDIO ? "audio" : th[i].kind == TDYN_CRITICAL ? "critical" : th[i].kind == TDYN_LIMITED ? "limited" : "movable",
					th[i].on_big ? "/big" : "/little"); }
			fprintf(stderr, "%s\n", line);
			if (nbig == 2) {   /* vc215: where the unregistered CPU goes */
				pid_t reg_tids[TP_DYN_MAX];
				for (int i = 0; i < nd; i++) reg_tids[i] = snap[i].tid;
				tp_census_2big(big, nbig, little, nlittle, reg_tids, nd, hz);
			}
		}
		if (!thread_dyn_should_move(&tp_dyn_st, plan.pressure_pct, (long)time(0))) continue;
		/* evict light movable threads to the little set first: on 2 big
		 * cores this is what frees the non-aq core for the busiest */
		for (int e = 0; e < plan.nevict; e++) {
			int i = plan.evict[e];
			cpu_set_t set; CPU_ZERO(&set);
			for (int l = 0; l < nlittle; l++) CPU_SET(little[l], &set);
			int rc = sched_setaffinity(snap[i].tid, sizeof set, &set);
			fprintf(stderr, "    place: dynamic evict '%s' tid%d (%d%%) big cpu%d -> little set (%d cores) %s (pressure %d%%, aq cpu%d protected)\n",
			        snap[i].name, (int)snap[i].tid, th[i].load_pct, th[i].cpu, nlittle,
			        rc ? "FAILED" : "ok", plan.pressure_pct, aq_cpu);
		}
		if (plan.rebalance >= 0 && !thread_dyn_limited_pin_allowed(thread_mode(), nbig,
		        getenv("RECOMP_DYN_REBALANCE") && getenv("RECOMP_DYN_REBALANCE")[0] == '1')) {
			/* vc215: keep GpuFunc/CpuFunc on the whole big set; the
			 * scheduler splits them at ms scale and the pin only
			 * ping-ponged on partial (registered-only) load. */
			rebalance_suppressed++;
			fprintf(stderr, "    place: dynamic rebalance suppressed '%s' tid%d (%d%%) cpu%d -/-> cpu%d pin (big set kept, scheduler balances; suppressed %ld, RECOMP_DYN_REBALANCE=1 restores v115 pin)\n",
			        snap[plan.rebalance].name, (int)snap[plan.rebalance].tid,
			        th[plan.rebalance].load_pct, th[plan.rebalance].cpu,
			        plan.rebalance_cpu, rebalance_suppressed);
		} else if (plan.rebalance >= 0) {   /* v115: limited GpuFunc/CpuFunc to the cooler big core (2-big only, plan-gated) */
			int i = plan.rebalance;
			cpu_set_t set; CPU_ZERO(&set); CPU_SET(plan.rebalance_cpu, &set);
			int rc = sched_setaffinity(snap[i].tid, sizeof set, &set);
			fprintf(stderr, "    place: dynamic rebalance limited '%s' tid%d (%d%%) cpu%d -> cpu%d (bigload", snap[i].name, (int)snap[i].tid, th[i].load_pct, th[i].cpu, plan.rebalance_cpu);
			for (int b = 0; b < nbig; b++) fprintf(stderr, " cpu%d=%d%%", big[b], big_load[b]);
			fprintf(stderr, ", pressure %d%%, hysteresis+cooldown) %s\n", plan.pressure_pct, rc ? "FAILED" : "ok");
		}
		if (plan.promote >= 0) {
			int i = plan.promote;
			cpu_set_t set; CPU_ZERO(&set); CPU_SET(plan.target_cpu, &set);
			/* v115: on 2 and >=4 big cores the promoted thread pins to
			 * exactly the chosen remaining big core (2-big: the non-aq
			 * core; >=4: coolest non-aq/window core), so it cannot drift
			 * back onto aq/window. 3-big keeps the v112 eligible set. */
			int nset = 1;
			if (nbig == 3) for (int b = 0; b < nbig; b++) {
				if (big[b] == aq_cpu || big[b] == plan.target_cpu) continue;
				if (big[b] == win_cpu) continue;
				CPU_SET(big[b], &set); nset++;
			}
			int rc = sched_setaffinity(snap[i].tid, sizeof set, &set);
			fprintf(stderr, "    place: dynamic promote busiest '%s' tid%d (%d%%) cpu%d -> big cpu%d (+%d eligible, aq cpu%d%s excluded) %s (pressure %d%%)\n",
			        snap[i].name, (int)snap[i].tid, th[i].load_pct, th[i].cpu, plan.target_cpu, nset - 1, aq_cpu,
			        nbig >= 3 && win_cpu >= 0 ? "/window" : "", rc ? "FAILED" : "ok", plan.pressure_pct);
		}
	}
	return 0;
}
void thread_place_aq(void) {
	if (!place_on() || env_off("RECOMP_THREAD_PLACE_AQ")) { fprintf(stderr, "    place: aq_worker unpinned (kill switch)\n"); return; }
	pthread_mutex_lock(&tp_m); tp_init_locked(); int cpu = tp_aq_cpu; pthread_mutex_unlock(&tp_m);
	tp_pin("aq_worker", cpu);
	tp_frame_nice("aq_worker");
	tp_dyn_register_kind("aq_worker", TDYN_CRITICAL);
}

void thread_place_window(void) {
	if (!place_on() || env_off("RECOMP_THREAD_PLACE_WINDOW")) return;
	pthread_mutex_lock(&tp_m); tp_init_locked();
	if (tp_window_cpu == -2) tp_window_cpu = tp_take_locked();
	int cpu = tp_window_cpu; pthread_mutex_unlock(&tp_m);
	tp_pin("window/present", cpu);
	tp_frame_nice("window/present");
	tp_dyn_register_kind("window/present", TDYN_CRITICAL);
}

void thread_place_guest(const char *name, uint32_t affinity) {
	uint32_t m = (affinity >> 16) & 7;
	if (!place_on() || env_off("RECOMP_THREAD_PLACE_GUEST")) return;
	if ((thread_mode_audio() || thread_mode_dynamic()) && audio_guest_name(name)) { tp_pin_audio(name); return; }   /* v109 dynamic: CRI priority + aq exclusion */
	tp_frame_nice(name);   /* vc203: Display/Cpu/Gpu -10, main/CThread -6 (Dynamic 2-big only) */
	if (m && !(m & (m - 1))) {   /* a single Vita core: its own big core, as in v10 */
		int idx = m == 1 ? 0 : m == 2 ? 1 : 2;
		/* v115 Dynamic GpuFunc/CpuFunc: limited-movable. 2-big: the
		 * whole big set (like Normal, where they ran better), monitor
		 * rebalances between the two big cores only. >=4 big: their
		 * own reserved cores, separate from aq/window. 3-big keeps
		 * the v114 path below. */
		if (thread_mode_dynamic() && name && (strstr(name, "GpuFunc") || strstr(name, "CpuFunc"))) {
			pthread_mutex_lock(&tp_m); tp_init_locked();
			int nbig = tp_nbig, aq_cpu = tp_aq_cpu, win_cpu = tp_window_cpu;
			int own = strstr(name, "GpuFunc") ? tp_gpu_cpu : tp_cpu_cpu;
			int cpus[TP_MAXCPU]; memcpy(cpus, tp_big, sizeof cpus);
			pthread_mutex_unlock(&tp_m);
			char role[128]; snprintf(role, sizeof role, "guest '%s' mask %#x dynamic limited-movable", name, affinity);
			if (nbig == 2) { tp_pin_cpus(role, cpus, 2, "big set"); tp_dyn_register_kind(name, TDYN_LIMITED); return; }
			if (nbig >= 4 && own >= 0) {
				tp_pin(role, own);
				fprintf(stderr, "    place: dynamic separate aq cpu%d window cpu%d %s cpu%d\n", aq_cpu, win_cpu, name, own);
				tp_dyn_register_kind(name, TDYN_LIMITED); return;
			}
			/* 3 big / unknown topology: fall through to v114 placement */
		}
		/* vc215 Dynamic exactly-2-big SceGxmDisplayQueue: whole big
		 * set instead of the non-aq core alone (thread_dyn.h: it
		 * holds the renderer lock 8.21 ms/frame while aq idles
		 * blocked on that lock, and CRI nice -16 shares cpu7). */
		if (thread_mode_dynamic() && !env_off("RECOMP_DQ_BIGSET")) {
			pthread_mutex_lock(&tp_m); tp_init_locked();
			int nbig = tp_nbig; int cpus[TP_MAXCPU]; memcpy(cpus, tp_big, sizeof cpus);
			pthread_mutex_unlock(&tp_m);
			if (thread_dyn_display_bigset(name, thread_mode(), nbig)) {
				char role[128]; snprintf(role, sizeof role, "guest '%s' mask %#x dynamic display-bigset", name, affinity);
				tp_pin_cpus(role, cpus, 2, "big set (vc215, flip not stuck behind CRI/window core)");
				tp_dyn_register_kind(name, TDYN_CRITICAL);
				return;
			}
		}
		/* v115 Dynamic >=4 big, other single-core guest threads
		 * (SceGxmDisplayQueue): a remaining free big core, else the
		 * big set excluding aq/window -- never the reserved cores
		 * alone. Protected (critical), never evicted. */
		if (thread_mode_dynamic()) {
			pthread_mutex_lock(&tp_m); tp_init_locked();
			if (tp_nbig >= 4) {
				int cpu = tp_take_locked();
				int aq_cpu = tp_aq_cpu, win_cpu = tp_window_cpu, nbig = tp_nbig;
				int cpus[TP_MAXCPU]; memcpy(cpus, tp_big, sizeof cpus);
				pthread_mutex_unlock(&tp_m);
				char role[96]; snprintf(role, sizeof role, "guest '%s' mask %#x", name ? name : "?", affinity);
				if (cpu >= 0) tp_pin(role, cpu);
				else {
					int set[TP_MAXCPU], nset = 0;
					for (int i = 0; i < nbig; i++) if (cpus[i] != aq_cpu && cpus[i] != win_cpu) set[nset++] = cpus[i];
					tp_pin_cpus(role, set, nset, "dynamic big set (aq/window excluded)");
				}
				tp_dyn_register_kind(name, TDYN_CRITICAL);
				return;
			}
			pthread_mutex_unlock(&tp_m);
		}
		pthread_mutex_lock(&tp_m); tp_init_locked();
		if ((thread_mode_g80() || thread_mode_audio() || thread_mode_dynamic()) && tp_nbig == 2 && tp_aq_cpu >= 0) {
			/* v81 G80 / v104 audio-stabil on 2 big cores: guest shares
			 * the non-aq big core with window; never the aq_worker's
			 * serial draw core. */
			tp_guest_cpu[idx] = tp_big[0] == tp_aq_cpu ? tp_big[1] : tp_big[0];
		} else if (tp_guest_cpu[idx] == -2) tp_guest_cpu[idx] = tp_take_locked();
		int cpu = tp_guest_cpu[idx]; pthread_mutex_unlock(&tp_m);
		char role[96]; snprintf(role, sizeof role, "guest '%s' mask %#x", name ? name : "?", affinity);
		tp_pin(role, cpu);
		tp_dyn_register_kind(name, TDYN_CRITICAL);   /* single-core: never evicted */
		return;
	}
	/* Senran v11: USER_ALL / multi-core / unpinned -- the big set together (minus the
	 * aq_worker's reserved core when there is another big core to share) */
	if (env_off("RECOMP_THREAD_PLACE_GUEST_ALL")) return;
	/* v115 Dynamic (2 and >=4 big cores): light movable threads START
	 * on the little set instead of piling onto the non-aq big core
	 * (G85 v114: every movable thread sat on cpu7 with window/GpuFunc/
	 * CpuFunc/CRI and the monitor could only evict a few light ones).
	 * The monitor promotes the busiest movable thread (>=15% stranded)
	 * to the remaining big core and evicts it back when it goes light.
	 * 3-big Dynamic and all other modes keep the v11 placement below. */
	if (thread_mode_dynamic() && name && !strcmp(name, "main") && !env_off("RECOMP_MAIN_BIG")) {
		/* vc202 queue fix: main produces the frame chain; do not strand
		 * it on little cores waiting for a >=15% promote that hysteresis
		 * may never grant. Critical registration = never evicted/moved.
		 * RECOMP_MAIN_BIG=0 restores the old movable-little path. */
		pthread_mutex_lock(&tp_m); tp_init_locked();
		int nbig = tp_nbig, aq_cpu = tp_aq_cpu, win_cpu = tp_window_cpu;
		int big[TP_MAXCPU]; memcpy(big, tp_big, sizeof big);
		pthread_mutex_unlock(&tp_m);
		int set[TP_MAXCPU]; int nset = thread_dyn_main_cpus(big, nbig, aq_cpu, win_cpu, set);
		if (nset > 0) {
			char role[128]; snprintf(role, sizeof role, "guest 'main' mask %#x dynamic producer-critical", affinity);
			tp_pin_cpus(role, set, nset, nbig == 2 ? "big set (queue fix, never little)" : "big set (aq/window excluded, queue fix)");
			tp_dyn_register_kind(name, TDYN_CRITICAL);
			return;
		}
	}
	if (thread_mode_dynamic() && name && !env_off("RECOMP_CTHREAD_BIG")) {
		/* vc203 queue fix (thread_dyn.h): CpuFunc's job workers are
		 * latency-bound producers on the critical path; on exactly
		 * 2 big cores they start producer-critical on the big set
		 * instead of stranded on little cores under a >=15% promote
		 * gate they can never reach. >=3 big cores (T820) fall
		 * through to the proven movable-little path unchanged.
		 * RECOMP_CTHREAD_BIG=0 restores the old movable-little path. */
		pthread_mutex_lock(&tp_m); tp_init_locked();
		int nbig = tp_nbig, aq_cpu = tp_aq_cpu, win_cpu = tp_window_cpu;
		int big[TP_MAXCPU]; memcpy(big, tp_big, sizeof big);
		pthread_mutex_unlock(&tp_m);
		if (thread_dyn_job_critical(name, nbig)) {
			int set[TP_MAXCPU]; int nset = thread_dyn_main_cpus(big, nbig, aq_cpu, win_cpu, set);
			if (nset > 0) {
				char role[128]; snprintf(role, sizeof role, "guest '%s' mask %#x dynamic job-producer-critical", name, affinity);
				tp_pin_cpus(role, set, nset, "big set (queue fix, 2-big only, never little)");
				tp_dyn_register_kind(name, TDYN_CRITICAL);
				return;
			}
		}
	}
	if (thread_mode_dynamic()) {
		pthread_mutex_lock(&tp_m); tp_init_locked();
		int nbig = tp_nbig, nlittle = tp_nlittle;
		int little[TP_MAXCPU]; memcpy(little, tp_little, sizeof little);
		pthread_mutex_unlock(&tp_m);
		if ((nbig == 2 || nbig >= 4) && nlittle > 0) {
			char role[128]; snprintf(role, sizeof role, "guest '%s' mask %#x dynamic movable", name ? name : "?", affinity);
			tp_pin_cpus(role, little, nlittle, "little set initially (promote busiest >=15%)");
			tp_dyn_register(name);
			return;
		}
	}
	pthread_mutex_lock(&tp_m); tp_init_locked();
	int nbig = tp_nbig, aq_cpu = tp_aq_cpu;
	int cpus[TP_MAXCPU]; memcpy(cpus, tp_big, sizeof cpus);
	pthread_mutex_unlock(&tp_m);
	if (!nbig) return;
	cpu_set_t set; CPU_ZERO(&set);
	int nset = 0;
	int audio_protected = 0; /* v104: CRI handled by tp_pin_audio above; others never enter aq core */
	for (int i = 0; i < nbig; i++) {
		if (!audio_protected && nbig >= 2 && cpus[i] == aq_cpu) continue;   /* the serial draw path keeps its core */
		CPU_SET(cpus[i], &set); nset++;
	}
	if (!nset) return;
	char role[96]; snprintf(role, sizeof role, "guest '%s' mask %#x", name ? name : "?", affinity);
	if (sched_setaffinity(0, sizeof set, &set))
		fprintf(stderr, "    place: %s: affinity failed, left unpinned\n", role);
	else
		fprintf(stderr, "    place: %s -> big set (%d of %d big cores%s)\n", role, nset, nbig,
		        audio_protected ? ", audio-protected" : nbig >= 2 && aq_cpu >= 0 ? ", aq core excluded" : "");
	tp_dyn_register(name);   /* v112: movable in dynamic mode (>=2 big cores) */
}

void thread_place_little(const char *what) {
	if (!place_on() || env_off("RECOMP_WORKER_AFFINITY")) return;
	pthread_mutex_lock(&tp_m); tp_init_locked();
	int n = tp_nlittle; int cpus[TP_MAXCPU]; memcpy(cpus, tp_little, sizeof cpus);
	int log = !tp_little_logged; tp_little_logged = 1;
	pthread_mutex_unlock(&tp_m);
	if (!n) return;
	cpu_set_t set; CPU_ZERO(&set);
	for (int i = 0; i < n; i++) CPU_SET(cpus[i], &set);
	if (sched_setaffinity(0, sizeof set, &set)) { if (log) fprintf(stderr, "    place: %s: affinity to %d little cores failed\n", what, n); return; }
	if (log) fprintf(stderr, "    place: %s pinned to %d little cores (capacity %ld)\n", what, n, tp_cap[cpus[0]]);
}
/* vc215: helpers created by a pinned thread inherit its big-core
 * affinity (vis poller / fetch-bounds workers from aq_worker cpu6,
 * metrics sampler / dynamic monitor from window cpu7). Dynamic
 * exactly-2-big only: move them to the little set; every other
 * mode/topology (T820 normal, T612 v104 audio-stabil) is a no-op. */
void thread_place_little_2big(const char *what) {
	if (!place_on() || env_off("RECOMP_HELPER_LITTLE_2BIG")) return;
	pthread_mutex_lock(&tp_m); tp_init_locked();
	int nbig = tp_nbig, n = tp_nlittle;
	int cpus[TP_MAXCPU]; memcpy(cpus, tp_little, sizeof cpus);
	pthread_mutex_unlock(&tp_m);
	if (!thread_dyn_helper_little_2big(thread_mode(), nbig) || !n) return;
	cpu_set_t set; CPU_ZERO(&set);
	for (int i = 0; i < n; i++) CPU_SET(cpus[i], &set);
	if (sched_setaffinity(0, sizeof set, &set))
		fprintf(stderr, "    place: %s affinity to %d little cores FAILED (vc215 helper-little-2big)\n", what, n);
	else
		fprintf(stderr, "    place: %s -> little set (%d cores, vc215 helper-little-2big, was inherited big core)\n", what, n);
}
#else
void thread_place_aq(void) {}
void thread_place_window(void) {}
void thread_place_guest(const char *name, uint32_t affinity) { (void)name; (void)affinity; }
void thread_place_fiber(const char *name) { (void)name; }
void thread_place_little(const char *what) { (void)what; }
void thread_place_little_2big(const char *what) { (void)what; }
void thread_place_audio_host(const char *name) { (void)name; }
int thread_place_dynamic_on(void) { return thread_mode_dynamic(); }
#endif
