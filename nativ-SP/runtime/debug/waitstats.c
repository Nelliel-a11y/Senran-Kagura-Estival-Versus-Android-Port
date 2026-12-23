/*
 * RECOMP_WAIT_STATS=<presents> (1: every 300): where each thread's time goes, a report every that many presents. Blocked
 * in the kernel's waits (wait_on: semaphores, mutexes, condition variables, event flags, pipes), asleep in a delay, or
 * queued for the renderer's lock; and how late a woken thread ran after its waker signalled it. The thread nearest 100%
 * busy is what the frame waits on; the wake latency is what one hand-off between threads costs on this machine (a
 * pthread condition variable's: ~2 us on the M4 Pro and under winpthreads alike, 0.35 us with Windows' own, 2026-10-29).
 * Busy is the thread's own CPU time from the OS (a fiber parked in its switch, a vblank wait: whatever the blocking,
 * it isn't CPU); the waits and their latency are the kernel's alone. Two clock reads a wait, and only with it set.
 */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE   /* (glibc declares pthread_getname_np only then: without it every game's build failed on Linux) */
#endif
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "queue_census.h"
#include "perf_duty.h"   /* vc215: 2-big duty stops when freq already maxed */
#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

typedef struct { char name[32]; uint64_t cpu_at;   /* the CPU time at the window's start */
#ifdef _WIN32
	HANDLE h;
#elif defined(__APPLE__)
	mach_port_t port;
#else
	clockid_t cid;
#endif
	uint64_t born, waits, wait_ns, lat_n, lat_ns, lat_max, sleeps, sleep_ns, locks, lock_ns, idle_since, holds, hold_ns, hold_max; } WsThread;   /* holds: the renderer lock's outermost holds, and how long */   /* idle_since: a wait, sleep or lock queue under way (its time so far counts at a report) */
#define WS_MAX 256
static WsThread *ws_threads[WS_MAX]; static int ws_n; static pthread_mutex_t ws_m = PTHREAD_MUTEX_INITIALIZER;
static __thread WsThread *ws_me; static __thread char ws_name[32];
static uint64_t ws_start;   /* the report window's start */
static WsThread *me(void);
void waitstats_name(const char *n) { snprintf(ws_name, sizeof ws_name, "%s", n ? n : ""); if (ws_me) snprintf(ws_me->name, sizeof ws_me->name, "%s", ws_name); else me(); }   /* (and the thread counted from its start: a fiber may never wait in the kernel) */   /* (kernel.c: a guest thread's name, as it starts: winpthreads won't read a name back) */
static int ws_every = -1;

int waitstats_on(void) {
	if (ws_every < 0) { extern int settings_int(const char *, int); const char *e = getenv("RECOMP_WAIT_STATS"); ws_every = e && *e && *e != '0' ? (atoi(e) > 1 ? atoi(e) : 300) : settings_int("diag_hitch", 0) ? 300 : 0; } /* v107 diag toggle */
	return ws_every;
}
uint64_t waitstats_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static uint64_t cpu_ns(WsThread *t) {   /* the thread's CPU time, user and system, from any thread */
#ifdef _WIN32
	FILETIME c, e, k, u; if (!t->h || !GetThreadTimes(t->h, &c, &e, &k, &u)) return 0;
	return ((((uint64_t)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((uint64_t)u.dwHighDateTime << 32) | u.dwLowDateTime)) * 100;
#elif defined(__APPLE__)
	thread_basic_info_data_t i; mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
	if (thread_info(t->port, THREAD_BASIC_INFO, (thread_info_t)&i, &n) != KERN_SUCCESS) return 0;
	return ((uint64_t)i.user_time.seconds + (uint64_t)i.system_time.seconds) * 1000000000ull + ((uint64_t)i.user_time.microseconds + (uint64_t)i.system_time.microseconds) * 1000ull;
#else
	struct timespec ts; if (clock_gettime(t->cid, &ts)) return 0; return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}
static WsThread *me(void) {
	if (!ws_me) {
		WsThread *t = calloc(1, sizeof *t); if (!t) return 0;
#ifdef _WIN32
		t->h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentThreadId());
#elif defined(__APPLE__)
		t->port = mach_thread_self();
#else
		pthread_getcpuclockid(pthread_self(), &t->cid);
#endif
		t->cpu_at = cpu_ns(t);
		char n[32] = ""; if (!ws_name[0]) pthread_getname_np(pthread_self(), n, sizeof n);
		snprintf(t->name, sizeof t->name, "%s", ws_name[0] ? ws_name : n[0] ? n : "(host)"); t->born = waitstats_now();
		pthread_mutex_lock(&ws_m); if (ws_n < WS_MAX) ws_threads[ws_n++] = t; pthread_mutex_unlock(&ws_m);
		ws_me = t;
	}
	return ws_me;
}
#define ADD(f, v) __atomic_add_fetch(&m->f, (v), __ATOMIC_RELAXED)
void waitstats_begin(uint64_t t0) { WsThread *m = me(); if (m) __atomic_store_n(&m->idle_since, t0, __ATOMIC_RELAXED); }   /* a wait, sleep or lock queue starts */
static uint64_t counted(WsThread *m, uint64_t t0, uint64_t now) {   /* its time inside this report window (an earlier window counted the rest), and it's over */
	__atomic_store_n(&m->idle_since, 0, __ATOMIC_RELAXED);
	const uint64_t s = __atomic_load_n(&ws_start, __ATOMIC_RELAXED); return now - (t0 > s ? t0 : s);
}
void waitstats_wait(uint64_t t0, uint64_t woken_at) {   /* a kernel wait that began at t0; woken_at: when its waker signalled (0: a timeout, a deletion) */
	WsThread *m = me(); if (!m) return; const uint64_t now = waitstats_now();
	ADD(waits, 1); ADD(wait_ns, counted(m, t0, now));
	if (woken_at) { const uint64_t l = now > woken_at ? now - woken_at : 0; ADD(lat_n, 1); ADD(lat_ns, l); if (l > m->lat_max) m->lat_max = l; }
}
static QueueCensus ws_queue; static pthread_mutex_t ws_queue_m = PTHREAD_MUTEX_INITIALIZER;
void waitstats_queue_edge(const char *waiter,const char *producer,uint32_t producer_tid,int kind,const char *object,
                          uint32_t uid,uint32_t work,uint32_t bits,uint32_t mode,int need,uint64_t blocked_ns){
    if(!waitstats_on()||!blocked_ns) return;
    pthread_mutex_lock(&ws_queue_m);
    queue_census_add(&ws_queue,waiter,producer,producer_tid,kind,object,uid,work,bits,mode,need,blocked_ns);
    pthread_mutex_unlock(&ws_queue_m);
}
static const char *ws_kind_name(int k){
    static const char *n[]={"?","sema","mutex","lwmutex","lwcond","evf","kcond","sevent","rwlock","msgpipe","callback","timer"};
    return k>=0&&k<12?n[k]:"?";
}
void waitstats_sleep(uint64_t t0) { WsThread *m = me(); if (!m) return; ADD(sleeps, 1); ADD(sleep_ns, counted(m, t0, waitstats_now())); }
void waitstats_held(uint64_t t0) { WsThread *m = me(); if (!m) return; const uint64_t d = waitstats_now() - t0; ADD(holds, 1); ADD(hold_ns, d); if (d > m->hold_max) m->hold_max = d; }   /* (gfx_dispatch.c: a hold of the renderer's lock ends) */
void waitstats_lock(uint64_t t0) { WsThread *m = me(); if (!m) return; ADD(locks, 1); ADD(lock_ns, counted(m, t0, waitstats_now())); }
static int by_busy(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return (x < y) - (x > y); }
void waitstats_present(void) {   /* display.c, each present: the report every ws_every */
	if (!waitstats_on()) return;
	static uint64_t frames;
	const uint64_t now = waitstats_now(), start = __atomic_load_n(&ws_start, __ATOMIC_RELAXED);
	if (!start) { __atomic_store_n(&ws_start, now, __ATOMIC_RELAXED); return; }
	if (++frames % (uint64_t)ws_every) return;
	const double win = (double)(now - start), nf = (double)ws_every;
	struct { double busy; int i; } rows[WS_MAX]; int nr = 0;
	pthread_mutex_lock(&ws_m);
	for (int i = 0; i < ws_n; i++) {
		WsThread *t = ws_threads[i]; const double span = (double)(now - (t->born > start ? t->born : start));
		if (span <= 0) continue;
		const uint64_t c = cpu_ns(t), used = c > t->cpu_at ? c - t->cpu_at : 0; t->cpu_at = c;
		rows[nr].busy = 100.0 * (used < span ? used : span) / span; rows[nr].i = i; nr++;
	}
	qsort(rows, (size_t)nr, sizeof rows[0], by_busy);
	fprintf(stderr, "    waits: %.0f presents in %.2f s (%.1f fps); per thread, busiest first: CPU busy%% | waits/frame, blocked ms/frame | sleeps ms/frame | renderer lock: queued/frame ms/frame, held/frame ms/frame max ms | wake latency avg/max us\n",
	        nf, win / 1e9, nf / (win / 1e9));
	for (int k = 0; k < nr && k < 14; k++) {
		WsThread *t = ws_threads[rows[k].i];
		fprintf(stderr, "    waits:   %-24s %5.1f%% | %6.1f %6.2f | %6.2f | %5.1f %6.2f, %6.1f %6.2f %6.2f | %6.1f %7.1f\n", t->name, rows[k].busy,
		        t->waits / nf, t->wait_ns / nf / 1e6, t->sleep_ns / nf / 1e6, t->locks / nf, t->lock_ns / nf / 1e6, t->holds / nf, t->hold_ns / nf / 1e6, t->hold_max / 1e6,
		        t->lat_n ? t->lat_ns / (double)t->lat_n / 1e3 : 0.0, t->lat_max / 1e3);
	}
	for (int i = 0; i < ws_n; i++) { WsThread *t = ws_threads[i]; t->waits = t->wait_ns = t->lat_n = t->lat_ns = t->lat_max = t->sleeps = t->sleep_ns = t->locks = t->lock_ns = t->holds = t->hold_ns = t->hold_max = 0; }
	pthread_mutex_unlock(&ws_m);
	/* Queue producer census: who actually released the longest waits.
	 * Diagnostic only; production (diag off) never records an edge. */
	pthread_mutex_lock(&ws_queue_m);
	{ int idx[12]; int nq = queue_census_top(&ws_queue, idx, 12);
	  if (nq) fprintf(stderr, "    queue: top waiter <- producer edges (blocked ms/frame):\n");
	  for (int k = 0; k < nq; k++) { QueueCensusEdge *e = &ws_queue.e[idx[k]];
		fprintf(stderr, "    queue:   '%s' <- '%s' tid %#x via %s '%s' uid %#x%s work %#x%s bits %#x mode %#x need %d | %.1f waits/fr %.2f ms/fr max %.2f ms\n",
			e->waiter, e->producer, e->producer_tid, ws_kind_name(e->kind), e->object, e->uid, e->uid_varies ? "*" : "", e->work, e->work_varies ? "*" : "", e->bits, e->mode, e->need,
			e->count / nf, e->blocked_ns / nf / 1e6, e->max_ns / 1e6); }
	  { /* vc203 completeness counter: accounted blocked ms/fr over all
	     * edges vs dropped; uid-keyed census dropped 2,244 edges/300 fr
	     * and hid ~90 of CpuFunc's 97.97 blocked ms/fr on G85. */
	    uint64_t acc = 0; int used = 0;
	    for (int i = 0; i < QC_SLOTS; i++) if (ws_queue.e[i].used) { acc += ws_queue.e[i].blocked_ns; used++; }
	    fprintf(stderr, "    queue:   census accounted %.2f ms/fr over %d edges, dropped %llu\n",
	            acc / nf / 1e6, used, (unsigned long long)ws_queue.dropped); }
	  { extern void kernel_by_work_stats(uint64_t *, uint64_t *); static uint64_t bw_h, bw_m; uint64_t h, mm;
	    kernel_by_work_stats(&h, &mm);
	    fprintf(stderr, "    queue:   bywork-cache hits %.1f/fr misses %.1f/fr (RECOMP_BYWORK_CACHE=0 off)\n",
	            (h - bw_h) / nf, (mm - bw_m) / nf); bw_h = h; bw_m = mm; }
	  queue_census_reset(&ws_queue); }
	pthread_mutex_unlock(&ws_queue_m);
	__atomic_store_n(&ws_start, now, __ATOMIC_RELAXED);
}

/* ================= Senran v193 Mode performa (dari Gintama 4.2-4.6) =================
 * Setting freq_test, default OFF, berlaku setelah restart: busy ringan tiap
 * big core terdeteksi (jumlah thread = jumlah big core; cpu_capacity, lalu
 * scaling_max_freq, fallback 2 cpu terakhir dilog bukan klaim big) supaya
 * governor tidak menahan big core di lantai. Prioritas rendah nice +15,
 * placement thread game TIDAK diubah. Duty adaptif menurut rasio frekuensi
 * big core (scaling_cur_freq/scaling_max_freq), periode 15 ms:
 *  - <4 big core (G85/T612): persis tabel Gintama lama 5/10/20%
 *    (ratio<0.85 lantai 20%, <0.95 mid 10%, lain/tak-terbaca 5%).
 *  - >=4 big core (perf46, T820): duty HALUS anti GPU mentok/kedip --
 *    4 thread serempak 20% = beban 80% satu core + burst sinkron tiap
 *    15 ms mendorong governor/GPU mentok, FPS goyang + GPU kedip-kedip
 *    (bukti Nelliel T820 di Gintama). Di sini maks 8%/core (total 32%
 *    satu core): ratio<=0.70 8%, <=0.85 5%, <0.95 3%, lain 2%,
 *    tak-terbaca 3%; mulai 3%, naik maks +1 poin/detik, turun maks
 *    -2 poin/detik (bertahap, bukan lonjakan), fase spin tiap core
 *    digeser periode/jumlah supaya tidak burst bersamaan.
 * Pengaman: suhu maks >=48C atau baterai >=45C tiga sampel berurutan ->
 * duty 0 (BERHENTI-panas); >=46C/baterai >=43C -> duty dibatasi
 * (big4 3%, lain 5%); frame tidak maju >2 detik (pause/background) ->
 * duty 0. Supervisor 1 Hz di thread sendiri; log perf44/perf46/perf42
 * tiap perubahan state + tiap 10 detik = bukti engage di Kirim log.
 * RECOMP_PERF_MODE / RECOMP_FREQ_TEST env menang atas setting (A/B).
 * Di luar Android default mati kecuali env menyalakan (tes host). */
#include <errno.h>
#include <unistd.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <sched.h>
#include <sys/resource.h>
#endif
__attribute__((weak)) int settings_int(const char *key, int def) { (void)key; return def; }
uint64_t display_frames(void);

static int perf_mode_on(void) {
	const char *e = getenv("RECOMP_PERF_MODE");
	if (e && *e) return *e != '0';
	e = getenv("RECOMP_FREQ_TEST");
	if (e && *e) return *e != '0';
#ifdef __ANDROID__
	return settings_int("freq_test", 0) != 0;
#else
	return 0;
#endif
}
static int perf_read_long(const char *path, long *out) {
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	long v; int ok = fscanf(f, "%ld", &v) == 1;
	fclose(f);
	if (ok) *out = v;
	return ok;
}
#define PERF_MAXCPU 16
static int perf_ncpu(void) {
	long n = sysconf(_SC_NPROCESSORS_ONLN);
	if (n < 1) n = 1;
	if (n > PERF_MAXCPU) n = PERF_MAXCPU;
	return (int)n;
}
static long perf_cpu_freq_khz(int cpu) {
	char path[128]; long v;
	snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cpu);
	if (perf_read_long(path, &v)) return v;
	snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_cur_freq", cpu);
	if (perf_read_long(path, &v)) return v;
	return -1;
}
static double perf_batt_c = -1;
static double perf_temp_max(void) {
	double mx = -1;
	for (int i = 0; i < 64; i++) {
		char path[128]; long raw;
		snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/temp", i);
		if (!perf_read_long(path, &raw)) continue;
		double t = raw > 1000 ? raw / 1000.0 : (double)raw;
		if (t < -20 || t > 150) continue;
		if (t > mx) mx = t;
	}
	{ long raw;
	  if (perf_read_long("/sys/class/power_supply/battery/temp", &raw)) perf_batt_c = raw / 10.0; }
	return mx;
}
/* Duty permille (100 = 10%). */
static int perf_duty_permille = 100;
static int perf_busy_cpus[PERF_MAXCPU], perf_busy_n;
static int perf46_big4;
static int perf46_target_permille;
static uint64_t perf46_ticks, perf46_ramp_steps, perf46_cap_ticks, perf46_duty_sum;
static int perf46_duty_max;
static char perf_busy_src[64] = "belum-dideteksi";
static PerfDuty2Big perf_duty2;       /* vc215: exactly-2-big duty0 state */
static uint64_t perf_busy_cpu_ns;     /* vc215 atomic: busy threads' own CPU time (2-big only) */
static int perf_busy_on;              /* atomic */
static int perf_started;              /* atomic */
static int perf_big_cpus(int *out, int max) {
	int ncpu = perf_ncpu(); long val[PERF_MAXCPU], lo, hi;
	for (int pass = 0; pass < 2; pass++) {
		lo = -1; hi = -1;
		for (int i = 0; i < ncpu; i++) {
			char path[128]; long v = -1;
			if (pass == 0) {
				snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpu_capacity", i);
				perf_read_long(path, &v);
			} else {
				snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_max_freq", i);
				if (!perf_read_long(path, &v)) {
					snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", i);
					perf_read_long(path, &v);
				}
			}
			val[i] = v;
			if (v >= 0) { if (lo < 0 || v < lo) lo = v; if (v > hi) hi = v; }
		}
		if (hi > lo && lo >= 0) {
			int n = 0;
			for (int i = ncpu - 1; i >= 0 && n < max; i--) if (val[i] > lo) out[n++] = i;
			if (n > 0) {
				snprintf(perf_busy_src, sizeof perf_busy_src, "%s",
				         pass == 0 ? "cpu_capacity" : "scaling_max_freq");
				return n;
			}
		}
	}
	int n = 0;
	for (int i = ncpu - 1; i >= 0 && n < 2 && n < max; i--) out[n++] = i;
	snprintf(perf_busy_src, sizeof perf_busy_src, "fallback-2cpu-terakhir(big-tidak-terdeteksi)");
	return n;
}
static void *perf_busy_thread(void *arg) {
	int idx = (int)(intptr_t)arg, cpu = perf_busy_cpus[idx];
#if defined(__linux__) || defined(__ANDROID__)
	cpu_set_t set; CPU_ZERO(&set); CPU_SET(cpu, &set);
	int aff = sched_setaffinity(0, sizeof set, &set);
	setpriority(PRIO_PROCESS, 0, 15);
	char nm[16]; snprintf(nm, sizeof nm, "perf193busy%d", cpu);
	pthread_setname_np(pthread_self(), nm);
	fprintf(stderr, "    perf44: busy cpu%d affinity %s nice 15 duty adaptif %s periode 15ms%s\n",
	        cpu, aff == 0 ? "pinned" : "FAILED",
	        perf46_big4 ? "halus maks 8% bertahap (perf46)" : "5/10/20%",
	        perf_busy_n > 1 ? " fase digeser" : "");
#else
	(void)cpu;
#endif
	/* vc203 G85: phase stagger was >=4-big only, so the 2 big cores spun
	 * their duty bursts simultaneously and idled simultaneously -- the
	 * governor sees a square wave. Stagger every topology; duty/table
	 * unchanged. RECOMP_PERF_STAGGER=0 restores simultaneous bursts. */
	if (idx > 0 && perf_busy_n > 1 && !(getenv("RECOMP_PERF_STAGGER") && getenv("RECOMP_PERF_STAGGER")[0] == '0')) {
		long phase_ns = (long)(15000000L / perf_busy_n) * idx;
		struct timespec ts = { 0, phase_ns };
		nanosleep(&ts, 0);
	}
	volatile uint64_t acc = 0;
	while (__atomic_load_n(&perf_busy_on, __ATOMIC_RELAXED)) {
		int duty = __atomic_load_n(&perf_duty_permille, __ATOMIC_RELAXED);
		if (duty <= 0) { struct timespec ts = { 0, 50000000 }; nanosleep(&ts, 0); continue; }
		uint64_t t0 = waitstats_now(), until = t0 + (uint64_t)duty * 15000ull;
		/* vc215: measure the busy thread's OWN cpu (2-big only) so the
		 * log proves how much of the requested duty actually ran vs
		 * was preempted by the nice -10/-16 frame chain */
		struct timespec cpu0 = {0, 0};
		if (perf_busy_n == 2) clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu0);
		while (waitstats_now() < until) { for (int k = 0; k < 256; k++) acc += (uint64_t)k * 2654435761ull; }
		if (perf_busy_n == 2) {
			struct timespec cpu1; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu1);
			uint64_t used = (uint64_t)(cpu1.tv_sec - cpu0.tv_sec) * 1000000000ull
			              + (uint64_t)(cpu1.tv_nsec - cpu0.tv_nsec);
			__atomic_add_fetch(&perf_busy_cpu_ns, used, __ATOMIC_RELAXED);
		}
		uint64_t t1 = waitstats_now();
		uint64_t slept = 15000000ull > t1 - t0 ? 15000000ull - (t1 - t0) : 1000000ull;
		struct timespec ts = { 0, (long)slept };
		nanosleep(&ts, 0);
	}
	(void)acc;
	return 0;
}
static void *perf_supervisor(void *arg) {
	(void)arg;
	int freq_test = perf_mode_on();
	perf_busy_n = perf_big_cpus(perf_busy_cpus, PERF_MAXCPU);
	perf46_big4 = perf_busy_n >= 4;
	if (perf46_big4) __atomic_store_n(&perf_duty_permille, 30, __ATOMIC_RELAXED);
	fprintf(stderr, "    perf46 big4=%d busy_n=%d duty_awal=%d permille tabel=%s ramp=+10/-20 permille/detik stagger=%s\n",
	        perf46_big4, perf_busy_n, __atomic_load_n(&perf_duty_permille, __ATOMIC_RELAXED),
	        perf46_big4 ? "ratio<=0.70:80 <=0.85:50 <0.95:30 lain:20 tak-terbaca:30" : "lama 50/100/200 (tidak berubah)",
	        perf_busy_n > 1 ? "15ms/jumlah-core" : "tidak");
	fprintf(stderr, "    perf44 busy_cores=[");
	for (int i = 0; i < perf_busy_n; i++) fprintf(stderr, "%scpu%d", i ? " " : "", perf_busy_cpus[i]);
	fprintf(stderr, "] count=%d source=%s ncpu=%d freq_test=%d (busy thread = count bila freq_test=1)\n",
	        perf_busy_n, perf_busy_src, perf_ncpu(), freq_test);
	/* vc216 (Claude patch): busy threads off below 4 big cores */
	if (!perf_busy_allowed(freq_test, perf_busy_n,
	        getenv("RECOMP_PERF_BUSY_2BIG") && getenv("RECOMP_PERF_BUSY_2BIG")[0] == '1')) {
		if (freq_test) fprintf(stderr, "    perf44 busy OFF: big cores %d < 4 (vc216, RECOMP_PERF_BUSY_2BIG=1 restores)\n", perf_busy_n);
		return 0;
	}
	__atomic_store_n(&perf_busy_on, 1, __ATOMIC_RELAXED);
	for (int i = 0; i < perf_busy_n; i++) {
		pthread_t t;
		if (pthread_create(&t, 0, perf_busy_thread, (void *)(intptr_t)i) == 0) pthread_detach(t);
	}
	uint64_t t0 = waitstats_now();
	int hot = 0, tick = 0, perf_state = -1, still_s = 0;
	uint64_t last_frames = display_frames();
	for (;;) {
		struct timespec ts = { 1, 0 };
		nanosleep(&ts, 0);
		tick++;
		double t_s = (waitstats_now() - t0) / 1e9;
		double tmax = perf_temp_max();
		uint64_t fr = display_frames();
		if (fr == last_frames) still_s++; else { still_s = 0; last_frames = fr; }
		long fsum = 0, fmax = 0; int fn = 0;
		for (int i = 0; i < perf_busy_n; i++) { long v = perf_cpu_freq_khz(perf_busy_cpus[i]); char pp[128]; long mx = -1;
			snprintf(pp, sizeof pp, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_max_freq", perf_busy_cpus[i]); perf_read_long(pp, &mx);
			if (v > 0 && mx > 0) { fsum += v; fmax += mx; fn++; } }
		double ratio = fn && fmax ? (double)fsum / fmax : -1;
		int duty_lama = ratio < 0 ? 50 : ratio <= 0.85 ? 200 : ratio < 0.95 ? 100 : 50;
		int target = perf46_big4
			? (ratio < 0 ? 30 : ratio <= 0.70 ? 80 : ratio <= 0.85 ? 50 : ratio < 0.95 ? 30 : 20)
			: duty_lama;
		perf46_target_permille = target;
		int duty = target;
		int state = 1;
		if (tmax >= 48.0 || perf_batt_c >= 45.0) { if (++hot >= 3) { duty = 0; state = 2; } } else hot = 0;
		if (state == 1 && (tmax >= 46.0 || perf_batt_c >= 43.0)) { int cap = perf46_big4 ? 30 : 50; if (duty > cap) duty = cap; state = 3; }
		if (still_s > 2) { duty = 0; state = 4; }
		/* vc215 exactly-2-big: duty stops while the real load already
		 * holds big_freq_ratio >=0.98 (3 ticks), old table resumes
		 * below 0.95. Heat/pause states above still win. */
		if (perf_busy_n == 2 && state == 1) {
			int enabled = !(getenv("RECOMP_PERF_DUTY0_2BIG")
			                && getenv("RECOMP_PERF_DUTY0_2BIG")[0] == '0');
			duty = perf_duty_2big_step(&perf_duty2,
			        ratio < 0 ? -1 : (int)(ratio * 1000.0), duty, enabled);
		}
		if (perf46_big4) {
			perf46_ticks++;
			if (duty_lama > target) perf46_cap_ticks++;
			if (duty > 0) {
				int cur = __atomic_load_n(&perf_duty_permille, __ATOMIC_RELAXED);
				int ramped = duty > cur + 10 ? cur + 10 : duty < cur - 20 ? cur - 20 : duty;
				if (ramped != cur) perf46_ramp_steps++;
				duty = ramped;
			}
			perf46_duty_sum += (uint64_t)duty;
			if (duty > perf46_duty_max) perf46_duty_max = duty;
		}
		__atomic_store_n(&perf_duty_permille, duty, __ATOMIC_RELAXED);
		if (state != perf_state || tick % 10 == 0) { perf_state = state;
			fprintf(stderr, "    perf42 t=%.0fs state=%s duty=%.1f%% big_freq_ratio=%.2f temp_max=%.1fC batt=%.1fC frames=%llu perf46 big4=%d duty_permille=%d target_permille=%d avg_permille=%llu max_permille=%d ramp_steps=%llu cap_ticks=%llu ticks=%llu\n",
				t_s, state == 1 ? "jalan" : state == 2 ? "BERHENTI-panas" : state == 3 ? "duty-rendah-panas" : "pause",
				duty / 10.0, ratio, tmax, perf_batt_c, (unsigned long long)fr,
				perf46_big4, duty, perf46_target_permille,
				(unsigned long long)(perf46_ticks ? perf46_duty_sum / perf46_ticks : 0),
				perf46_duty_max,
				(unsigned long long)perf46_ramp_steps,
				(unsigned long long)perf46_cap_ticks,
				(unsigned long long)perf46_ticks);
			if (perf_busy_n == 2)   /* vc215 activation proof, 2-big only */
				fprintf(stderr, "    perf42b 2big duty0=%d hi_streak=%d duty0_ticks=%ld busy_cpu_actual=%llu permille/core (requested duty vs own cpu; RECOMP_PERF_DUTY0_2BIG=0 restores old table)\n",
					perf_duty2.duty0, perf_duty2.hi_streak, perf_duty2.duty0_ticks,
					(unsigned long long)(t_s > 0
						? __atomic_load_n(&perf_busy_cpu_ns, __ATOMIC_RELAXED) / (uint64_t)(t_s * 1e6) / 2
						: 0)); }
	}
}
void perf_mode_start(void) {
	int exp = 0;
	if (!__atomic_compare_exchange_n(&perf_started, &exp, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return;
	pthread_t t;
	if (pthread_create(&t, 0, perf_supervisor, 0) == 0) pthread_detach(t);
	else __atomic_store_n(&perf_started, 0, __ATOMIC_RELAXED);
}
