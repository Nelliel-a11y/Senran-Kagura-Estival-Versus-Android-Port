/* Synthetic bounded diagnostic of the real work-area lookup under contention.
 * It measures progress on this host; it does not assert a fairness guarantee. */
#define main existing_kernel_test_main
#include "kernel_test.c"
#undef main

enum { WORKERS = 4, ITERATIONS = 250000 };
static int start_flag;
typedef struct { int id, completed, wrong; uint64_t elapsed_us; } LookupJob;

static void *lookup_worker(void *arg) {
	LookupJob *j = arg;
	cur_tid = 0x40011000u + (uint32_t)j->id;
	while (!__atomic_load_n(&start_flag, __ATOMIC_ACQUIRE)) sched_yield();
	uint64_t start = mono_us();
	for (int i = 0; i < ITERATIONS; ++i) {
		Obj *o = by_work(0x1000, LWMUTEX);
		if (!o || o->work != 0x1000) ++j->wrong;
		++j->completed;
	}
	j->elapsed_us = mono_us() - start;
	return NULL;
}

int main(void) {
	pthread_t threads_local[WORKERS];
	LookupJob jobs[WORKERS] = {0};
	new_obj_at(LWMUTEX, 0, 0, 0x1000);
	for (int i = 0; i < WORKERS; ++i) {
		jobs[i].id = i;
		if (pthread_create(&threads_local[i], NULL, lookup_worker, &jobs[i])) return 2;
	}
	__atomic_store_n(&start_flag, 1, __ATOMIC_RELEASE);
	int failed = 0;
	for (int i = 0; i < WORKERS; ++i) {
		pthread_join(threads_local[i], NULL);
		printf("worker %d: %d/%d lookups, wrong=%d, elapsed_us=%llu\n", i,
		       jobs[i].completed, ITERATIONS, jobs[i].wrong,
		       (unsigned long long)jobs[i].elapsed_us);
		failed |= jobs[i].completed != ITERATIONS || jobs[i].wrong != 0;
	}
	/* by_work TLS cache: hit serves the same Obj; delete+recreate at the
	 * same work area must serve the NEWEST incarnation, never the cached
	 * deleted one; a duplicate create without delete also wins. */
	{
		uint64_t h0, m0, h1, m1;
		test_waitstats_on = 1;   /* vc203: hit/miss counters are Diagnostik-only */
		kernel_by_work_stats(&h0, &m0);
		Obj *a = by_work(0x2000, LWMUTEX);
		if (!a) { Obj *t = new_obj_at(LWMUTEX, 0, 2, 0x2000); obj_put(t); a = by_work(0x2000, LWMUTEX); }
		Obj *a2 = by_work(0x2000, LWMUTEX);
		failed |= !a || a2 != a;
		kernel_by_work_stats(&h1, &m1);
		printf("bywork cache: hits +%llu misses +%llu\n",
		       (unsigned long long)(h1 - h0), (unsigned long long)(m1 - m0));
		failed |= h1 <= h0;   /* second lookup was a hit (cache on by default) */
		obj_put(a2);
		obj_delete(a); unlink_work(a); obj_put(a);
		Obj *b = new_obj_at(LWMUTEX, 0, 2, 0x2000); obj_put(b);
		Obj *b2 = by_work(0x2000, LWMUTEX);
		failed |= !b2 || b2 == a || b2->deleted;
		Obj *dup = new_obj_at(LWMUTEX, 0, 2, 0x2000); obj_put(dup);
		Obj *d2 = by_work(0x2000, LWMUTEX);
		failed |= d2 != dup;   /* newest-first, cache invalidated by create */
		obj_put(b2); obj_put(d2);
		/* vc203 wider cache: cycling 16 work areas (CRI lock-pair shape)
		 * must mostly hit on the second cycle; the old 4-entry cache
		 * missed nearly all of them. Per-kind generation: LWCOND churn
		 * must not invalidate a cached LWMUTEX entry. */
		Obj *many[16];
		for (int i = 0; i < 16; i++) { many[i] = new_obj_at(LWMUTEX, 0, 2, 0x3000 + (uint32_t)i * 0x40); obj_put(many[i]); }
		for (int i = 0; i < 16; i++) { Obj *o = by_work(0x3000 + (uint32_t)i * 0x40, LWMUTEX); failed |= o != many[i]; obj_put(o); }
		kernel_by_work_stats(&h0, &m0);
		for (int i = 0; i < 16; i++) { Obj *o = by_work(0x3000 + (uint32_t)i * 0x40, LWMUTEX); failed |= o != many[i]; obj_put(o); }
		kernel_by_work_stats(&h1, &m1);
		printf("bywork 16-cycle: hits +%llu misses +%llu\n",
		       (unsigned long long)(h1 - h0), (unsigned long long)(m1 - m0));
		failed |= (h1 - h0) < 12;
		Obj *keep = by_work(0x2000, LWMUTEX); obj_put(keep);
		for (int i = 0; i < 8; i++) { Obj *cd = new_obj_at(LWCOND, 0, 0, 0x8000); unlink_work(cd); obj_delete(cd); obj_put(cd); }
		kernel_by_work_stats(&h0, &m0);
		Obj *again = by_work(0x2000, LWMUTEX);
		kernel_by_work_stats(&h1, &m1);
		failed |= again != keep || (h1 - h0) != 1;   /* cond churn did not evict the mutex entry */
		obj_put(again);
		test_waitstats_on = 0;
		/* vc203 objev lock-free counter: exact count, no klock */
		for (int i = 0; i < 1000; i++) objev_count(0x4002f001u);
		uint64_t evn = 0;
		for (int i = 0; i < OBJEV; i++)
			if (__atomic_load_n(&objev[i].uid, __ATOMIC_RELAXED) == 0x4002f001u)
				evn = __atomic_load_n(&objev[i].n, __ATOMIC_RELAXED);
		printf("objev lock-free: n=%llu\n", (unsigned long long)evn);
		failed |= evn != 1000;
	}
	/* Exercise the real handlers: disabled counters stay zero, enabled counters
	 * count both an entry and its return once per completed lookup. */
	Cpu c = {0};
	for (int enabled = 0; enabled < 2; ++enabled) {
		lwm_count_on = enabled;
		c.r[0] = 0x1000; c.r[1] = 1; c.r[2] = 0;
		h_lock_lwmutex(&c);
		failed |= c.r[0] != 0;
		c.r[0] = 0x1000; c.r[1] = 1;
		h_unlock_lwmutex(&c);
		failed |= c.r[0] != 0;
		uint64_t entered = __atomic_load_n(&main_thread.lw_lookup_enter, __ATOMIC_RELAXED);
		uint64_t returned = __atomic_load_n(&main_thread.lw_lookup_return, __ATOMIC_RELAXED);
		printf("counter %s: entered=%llu returned=%llu\n", enabled ? "on" : "off",
		       (unsigned long long)entered, (unsigned long long)returned);
		failed |= entered != (uint64_t)enabled || returned != (uint64_t)enabled;
	}
	return failed ? 1 : 0;
}
