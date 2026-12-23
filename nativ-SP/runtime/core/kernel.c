/*
 * The Vita kernel's threads and synchronisation on host threads. A guest thread is a pthread
 * running the recompiled entry over its own Cpu (the recompiled code is re-entrant: all of its
 * state is the Cpu and guest memory). Semaphores, mutexes, lightweight mutexes and conditions,
 * event flags and simple events are one host object type (a pthread mutex guarding the object's
 * state and its wait queue), found by uid, or for the lightweight and SceUlt ones by the guest
 * work area's address.
 *
 * Semantics follow the firmware's thread manager (vitasdk's psp2/kernel headers for the codes and
 * structures; Vita3K's kernel read for the wake rules; libkernel's own user-mode halves of the
 * LwMutex calls disassembled for the error codes): every waiter is a queue entry of its own with
 * what it waits for, woken exactly when the kernel would wake it -- a SignalLwCond wakes one
 * waiter, SignalLwCondAll every one, an event flag's SetEventFlag walks its waiters in queue
 * order and each takes its own clear mode against the pattern the earlier ones left, a semaphore's
 * SignalSema grants the queue head first. The previous version shared one "wanted bits" word per
 * event flag between all its waiters and broadcast every condition signal, so a job system with
 * several workers on one flag or condition saw other workers' wakeups and lost its own.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* glibc: pthread_setname_np (thread_main names host threads after guest threads) */
#endif
#include <errno.h>
#include "events.h"
#include <limits.h>
#include <pthread.h>
#include <setjmp.h>   /* v73 fiber restart-in-place */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>   /* vc240: SYS_gettid, host TID registry ADPF produsen */
#include <time.h>
#include <unistd.h>
#include "hle.h"
#include "thread_place.h" /* Senran v10: single-core guest threads on distinct big cores */
#include "platform.h"
#include "fulllog.h"   /* fulllog: thread create/start/exit */

/* SceKernelThreadMgr's error codes (vitasdk psp2/kernel/error.h); the games compare against
 * SCE_KERNEL_ERROR_WAIT_TIMEOUT (all three do) and libkernel's own code against the mutex ones */
#define E_ILLEGAL_ADDR          0x80020006u
#define E_INVALID_ARGUMENT_SIZE 0x80020009u
#define E_ILLEGAL_PATTERN       0x8002000Du
#define E_ILLEGAL_COUNT         0x8002000Fu
#define E_ILLEGAL_MODE          0x80020010u
#define E_UID_CANNOT_FIND_BY_NAME 0x8002450Au
#define E_UNKNOWN_UID           0x80028001u
#define E_ALREADY_SENT          0x80028121u
#define E_WAIT_TIMEOUT          0x80028005u
#define E_WAIT_DELETE           0x80028006u
#define E_WAIT_CANCEL           0x80028007u   /* a wait ended by sceKernelCancelEventFlag */
#define E_UNKNOWN_THREAD_ID     0x80028021u
#define E_ILLEGAL_THREAD_ID     0x80028022u
#define E_NOT_DORMANT           0x80028028u
#define E_UNKNOWN_EVF_ID        0x800280E1u
#define E_EVF_MULTI             0x800280E2u   /* a second waiter on a flag created without SCE_EVENT_WAITMULTIPLE */
#define E_EVF_COND              0x800280E3u   /* PollEventFlag: the pattern isn't there */
#define E_UNKNOWN_SEMA_ID       0x80028101u
#define E_SEMA_ZERO             0x80028102u   /* PollSema: not enough */
#define E_SEMA_OVF              0x80028103u   /* SignalSema past the maximum */
#define E_UNKNOWN_MUTEX_ID      0x80028141u
#define E_MUTEX_RECURSIVE       0x80028142u   /* the owner locks a non-recursive mutex again */
#define E_MUTEX_LOCK_OVF        0x80028143u
#define E_MUTEX_UNLOCK_UDF      0x80028144u   /* unlocking more than is held */
#define E_MUTEX_FAILED_TO_OWN   0x80028145u   /* TryLock: someone else holds it */
#define E_MUTEX_NOT_OWNED       0x80028146u   /* unlock (or a condition wait) by a thread that doesn't hold it */
#define E_UNKNOWN_LW_MUTEX_ID   0x80028181u   /* the LwMutex codes are the mutex ones + 0x40 */
#define E_LW_MUTEX_NOT_OWNED    0x80028186u
#define E_UNKNOWN_COND_ID       0x800281A1u
#define E_WAIT_DELETE_MUTEX     0x800281A2u
#define E_WAIT_DELETE_COND      0x800281A4u
#define E_UNKNOWN_LW_COND_ID    0x800281C1u
#define E_WAIT_DELETE_LW_MUTEX  0x800281C2u
#define E_WAIT_DELETE_LW_COND   0x800281C3u
#define E_UNKNOWN_EVENT_ID      0x80028201u
#define E_EVENT_COND            0x80028202u   /* PollEvent: the pattern isn't there */
#define E_ILLEGAL_SIZE          0x8002000Bu
#define E_ILLEGAL_ATTR          0x8002000Eu
#define E_WAIT_CANCEL           0x80028007u   /* CancelMsgPipe woke the waiter */
#define E_UNKNOWN_CALLBACK_ID   0x800280A1u
#define E_UNKNOWN_RW_LOCK_ID    0x800281E1u
#define E_RW_LOCK_RECURSIVE     0x800281E2u   /* the writer locks a non-recursive lock again (or a reader asks to write) */
#define E_RW_LOCK_NOT_OWNED     0x800281E4u   /* an unlock by a thread holding nothing that way */
#define E_RW_LOCK_FAILED_TO_LOCK 0x800281E6u  /* TryLock: held the other way */
#define E_UNKNOWN_MSG_PIPE_ID   0x80028221u
#define E_MSG_PIPE_FULL         0x80028222u   /* TrySend: no room for it */
#define E_MSG_PIPE_EMPTY        0x80028223u   /* TryReceive: not there */
/* SceFiber's (psp2/fiber.h) */
#define E_FIBER_NULL            0x80590001u
#define E_FIBER_ALIGNMENT       0x80590002u
#define E_FIBER_RANGE           0x80590003u   /* a context under 512 bytes */
#define E_FIBER_INVALID         0x80590004u   /* context/size disagree, or not a fiber */
#define E_FIBER_PERMISSION      0x80590005u   /* a fiber's call from a thread, or a thread's from a fiber */
#define E_FIBER_STATE           0x80590006u   /* run or switched to while it runs */
/* wait_on's private return: the waiter left the queue to run its callbacks; the operation re-checks and waits again */
#define E_CB_RETRY              0x7fffffffu
/* Senran v22 private return: this strand's incarnation was killed (fiber re-init/clone/finalize
 * over it, thread restart/exit) while it was blocked. It must not consume the wake/grant/token it
 * was queued for; the dispatch boundary exits the host strand before guest code resumes, so the
 * guest never sees this value. Never a successful wake, never a fake timeout. */
#define E_DEAD_STRAND           0x7ffffffeu
/* SceUlt's (libult.suprx: 1 NULL, 2 ALIGNMENT, 3 RANGE, 6 STATE, 8 the try-call failure, read
 * off sceUltSemaphoreTryAcquire's returns; PERMISSION is the SDK's name for 5) */
#define E_ULT_RANGE             0x80810003u
#define E_ULT_PERMISSION        0x80810005u
#define E_ULT_BUSY              0x80810008u

/* ---- threads */
typedef struct Thread {
	uint32_t uid, entry, stack, stack_size, attr, affinity;
	int init_prio, prio;         /* 64 (highest) .. 191 for user threads; the default 160 */
	char name[32];
	Cpu *cpu;
	pthread_t th;
	int started, done, deleted;
	uint32_t status;
	uint32_t wait_type, wait_id; /* what it is blocked on (GetThreadInfo's status WAITING) */
	uint32_t tls, tls_keys;      /* its TLS block (TPIDRURO) and sceKernelGetTLSAddr's keys: a fiber running under it shares both */
	struct Fiber *fiber;         /* the fiber running in its place (fibers, below); 0 while the thread itself runs */
	struct Fiber *exec_fiber;    /* Senran v22: the one execution owner of the handoff channel (the fiber a Run/Switch/Attach last resumed, until it returns/switches/exits); a return from any other strand is a zombie and must not touch fgo/fret_arg */
	int run_active;              /* a host strand is parked in FiberRun/AttachAndRun on fcv: a second Run for this thread would share the one fgo channel */
	/* Senran v23: execution ownership of the guest Thread itself (firmware/Vita3K have one
	 * kernel thread = one strand; here several host strands share a tid). Exactly one strand
	 * (exec_owner_strand + exec_owner_fiber, in exec_owner_epoch) may run guest code or sit
	 * in an HLE wait as this thread; it keeps the token across an HLE block, and hands it
	 * over only at FiberRun/Return/Switch/Attach, thread start/exit and incarnation kill.
	 * A strand that wakes without the token waits at the dispatch boundary (kernel_exec_gate)
	 * before guest code resumes. run_caller_strand: the FiberRun caller the token returns to. */
	uintptr_t exec_owner_strand; struct Fiber *exec_owner_fiber; uint64_t exec_owner_epoch;   /* v53 bisect: kernel identity is v48 again (no fiber generation -- structs are never recycled, so pointer identity is incarnation identity) */
	int exec_waiters; uintptr_t run_caller_strand;
	uint64_t epoch;              /* incarnation epoch: bumped on thread restart/exit; waits registered under an older epoch are dead and grants skip them */
	pthread_cond_t *fcv; int fgo, fexit; uint32_t fret_arg;   /* the handoff back from its fiber: fgo set and fret_arg its argOnReturn; fexit: the fiber ended the thread */
	int cb_pending;              /* a callback it owns was notified (callbacks, below) */
	struct Obj *cb_head, *cb_tail; /* Senran v11: the callbacks it owns, in creation order (run_callbacks walks only these, not every kernel object) */
	int signal_pending, signal_waiters; /* Senran v23: ONE pending bool (Vita3K ThreadState::signal_pending). SendSignal wakes exactly one registered live waiter (its signalled flag, pending stays 0) or, with no waiter, sets pending; a send while pending is ALREADY_SENT. No directed+pending double queue. */
	struct { uintptr_t strand; struct Fiber *fiber; uint64_t epoch; int signalled; } signal_waiter[16]; /* registered WaitSignal strands with incarnation identity, so a killed clone cannot take the wake */
	pthread_mutex_t *wait_m; pthread_cond_t *wait_cv;   /* where it sleeps in a CB wait, for a notifier to wake it */
	/* the run-slot scheduler (RECOMP_SCHED=vita, below). It belongs to the guest thread, not to a
	 * host thread: a fiber's host thread runs as its thread, on the thread's slot */
	int s_state, s_depth, s_slot;  /* S_NONE, S_RUN (holds slot s_slot), S_READY (in the wait list), S_BLOCKED (gave its slot up to sleep; s_depth: nested brackets), S_EVICTED (lost its slot to the timer while running on) */
	uintptr_t s_owner_strand; struct Fiber *s_owner_fiber; /* Senran v23: the strand that owns the run slot / blocked state. The slot belongs to the Thread, but only its execution-owner strand may release, yield or re-take it; another strand of the tid must not touch s_state (it waits for the exec token instead). 0 strand = not yet claimed by the thread's own strand. */
	uintptr_t s_blocked_strand; struct Fiber *s_blocked_fiber; /* the strand whose sched_block_begin gave the slot up: only it may sched_block_end */
	uint64_t s_since;            /* S_RUN: when it got its slot (the quantum); S_READY: when it began to wait for one */
	uint64_t s_boundaries, s_seen, s_quiet;   /* boundaries passed; the count the timer last saw, and since when it has stood still */
	pthread_cond_t s_cv;         /* where it waits for a slot (initialised when it is admitted) */
	struct Thread *s_next;       /* the wait list */
	const char *in_hle;         /* the kernel handler it is inside right now (the stall dump) */
	unsigned lw_phase;          /* its lwmutex-handler phase (the stall dump; written through the lwm_ph macro) */
	uint64_t lw_lookup_enter, lw_lookup_return; /* opt-in lookup progress, read atomically by the stall dump */
} Thread;
#define MAX_THREADS 1024
static Thread threads[MAX_THREADS];
static int nthreads;
static Thread main_thread = { .uid = 0x40010003, .name = "main", .init_prio = 160, .prio = 160, .started = 1, .stack_size = 1u << 20 };
static pthread_mutex_t klock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t kcond = PTHREAD_COND_INITIALIZER;   /* thread ends */
static __thread uint32_t cur_tid = 0x40010003;              /* the main thread's */
uint32_t kernel_current_tid(void) { return cur_tid; }   /* the guest thread running here (main.c's import log) */
/* how far through the lwmutex handler the thread is; plain stores (no I/O, no allocation, no extra
 * locks) read only by the bounded stall dump (kernel_report_pcs). The quiet hot path has no other
 * observability -- the per-call fprintf phase traces exist only in the opt-in verbose mode
 * (RECOMP_LOG_LWMUTEX=1), so a quiet run can never stall on its own diagnostics. Phase map:
 *   0  idle (outside a lwmutex handler)          1 lock: entered, before lwmutex()
 *   2  lock: object known (lwmutex() returned)   3 lock: waiting for o->m
 *   4  lock: o->m held                           5 lock: queued in wait_on
 *   6  lock: mutex_lock returned                 7 lw_log: entered
 *   8  lw_log: object lookup done               21 unlock: entered
 *  22  unlock: inside mutex_unlock              23 unlock: mutex_unlock returned
 * A thread frozen at a phase names the span between that store and the next. */
#define lwm_ph (SELF()->lw_phase)
static int lwm_log_on(void) { static int on = -1; if (on < 0) on = getenv("RECOMP_LOG_LWMUTEX") != 0; return on; }
static uint32_t klock_held;                                 /* whose handler holds klock right now (the stall dump) */
static int lwm_count_on;                                    /* enabled once before guest threads start */
static void klock_take(void) { pthread_mutex_lock(&klock); klock_held = cur_tid; }
static void klock_give(void) { klock_held = 0; pthread_mutex_unlock(&klock); }
/* kernel-object event counts (N01b-7's A/B evidence), exact and always on: one count per
 * SignalSema/SetEvent call and object -- the loader's request-completion gates and the render-start
 * event counted even in a quiet run, whose log has no import lines to grep. Printed by the bounded
 * stall dump and the exit summary (kernel_report_obj_counts). */
#define OBJEV 256
/* vc203: this counter took the global klock on every SignalSema/SetEvent
 * -- the same mutex by_work misses and object creation bounce between
 * cores -- purely for a diagnostic count. Lock-free now: a slot is
 * claimed by CAS uid 0->uid (uids are never 0), counts are relaxed
 * atomic adds, lost is atomic. Same 8-probe bound and semantics; a
 * racing claim of a different uid just moves the probe on. */
typedef struct { uint32_t uid; uint64_t n; } ObjevEntry;
static ObjevEntry objev[OBJEV]; static uint64_t objev_lost;
static void objev_count(uint32_t uid) {
	unsigned h = (uid >> 1) & (OBJEV - 1);
	for (int i = 0; i < 8; i++) {
		ObjevEntry *e = &objev[(h + i) & (OBJEV - 1)];
		uint32_t cur = __atomic_load_n(&e->uid, __ATOMIC_ACQUIRE);
		if (cur == uid || (!cur && __atomic_compare_exchange_n(&e->uid, &cur, uid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))) {
			__atomic_add_fetch(&e->n, 1, __ATOMIC_RELAXED);
			return;
		}
	}
	__atomic_add_fetch(&objev_lost, 1, __ATOMIC_RELAXED);
}
void kernel_report_obj_counts(void) {
	for (int i = 0; i < OBJEV; i++) {
		uint64_t n = __atomic_load_n(&objev[i].n, __ATOMIC_RELAXED);
		if (n) fprintf(stderr, "  obj-events uid %#x n %llu\n",
		               __atomic_load_n(&objev[i].uid, __ATOMIC_RELAXED), (unsigned long long)n);
	}
	uint64_t lost = __atomic_load_n(&objev_lost, __ATOMIC_RELAXED);
	if (lost) fprintf(stderr, "  obj-events LOST %llu\n", (unsigned long long)lost);
}
static __thread Thread *cur_thread;                         /* 0 on the main thread */
static __thread struct Fiber *cur_fiber;                    /* on a fiber's host thread: the fiber (defined with the fibers, below) */
static __thread const char *my_fiber_name;                  /* vc203 queue census: this strand's fiber name (set in fiber_identity) */
static int fiber_dead(struct Fiber *f);                     /* v22: incarnation killed (finalize/clone/re-init) */
#define SELF() (cur_thread ? cur_thread : &main_thread)
/* vc240 ADPF produsen: registry host TID thread yang benar-benar menjalankan
 * guest main + CThread job producer, dicatat runtime saat thread lahir/mati
 * (bukan tebakan nama comm dari Java: fiber bernama CThread juga ada dan
 * strand-nya churn). PerfHint.java menerima daftar "main:tid,CThread:tid,..."
 * lewat display.c perfFrame(String) hanya saat versi berubah; session
 * dibuat ulang aman saat set berubah. Slot dikunci owner Thread*: restart
 * guest thread yang sama mengganti TID lama, thread_done mencabutnya. */
#define ADPF_PRODUCERS_MAX 8
static struct { Thread *owner; int tid; const char *role; } adpf_producers[ADPF_PRODUCERS_MAX];
static pthread_mutex_t adpf_m = PTHREAD_MUTEX_INITIALIZER;
static unsigned adpf_version;
static int host_tid(void) { return (int)syscall(SYS_gettid); }
static void adpf_register(Thread *owner, const char *role) {
	int tid = host_tid();
	if (tid <= 0) return;
	pthread_mutex_lock(&adpf_m);
	int slot = -1;
	for (int i = 0; i < ADPF_PRODUCERS_MAX; i++) {
		if (adpf_producers[i].owner == owner) { slot = i; break; }
		if (!adpf_producers[i].owner && slot < 0) slot = i;
	}
	if (slot >= 0 && (adpf_producers[slot].owner != owner || adpf_producers[slot].tid != tid)) {
		adpf_producers[slot].owner = owner;
		adpf_producers[slot].tid = tid;
		adpf_producers[slot].role = role;
		__atomic_add_fetch(&adpf_version, 1, __ATOMIC_RELEASE);
	}
	pthread_mutex_unlock(&adpf_m);
}
static void adpf_unregister(Thread *owner) {
	int tid = host_tid();
	pthread_mutex_lock(&adpf_m);
	for (int i = 0; i < ADPF_PRODUCERS_MAX; i++)
		if (adpf_producers[i].owner == owner && adpf_producers[i].tid == tid) {
			adpf_producers[i].owner = 0;
			adpf_producers[i].tid = 0;
			adpf_producers[i].role = 0;
			__atomic_add_fetch(&adpf_version, 1, __ATOMIC_RELEASE);
		}
	pthread_mutex_unlock(&adpf_m);
}
unsigned kernel_adpf_producer_version(void) { return __atomic_load_n(&adpf_version, __ATOMIC_ACQUIRE); }
unsigned kernel_adpf_producers(char *buf, int n) {   /* "main:tid,CThread:tid" + versi */
	pthread_mutex_lock(&adpf_m);
	unsigned v = adpf_version;
	int off = 0;
	if (n > 0) buf[0] = 0;
	for (int i = 0; i < ADPF_PRODUCERS_MAX && off < n - 1; i++)
		if (adpf_producers[i].tid > 0)
			off += snprintf(buf + off, (size_t)(n - off), "%s%s:%d",
			                off ? "," : "", adpf_producers[i].role, adpf_producers[i].tid);
	pthread_mutex_unlock(&adpf_m);
	return v;
}
static int strand_dead(void) { return cur_fiber && fiber_dead(cur_fiber); }   /* v53: v48 identity (no generation) */
/* vc203 queue census: a fiber strand used to be recorded under its owner
 * guest thread's name, hiding Deploy/Load/ADV job producers behind e.g.
 * CThread. Diagnostik labels now read "DeployThread@CThread". */
static void diag_strand_label(char *dst, size_t n) {
	if (cur_fiber && my_fiber_name) snprintf(dst, n, "%s@%s", my_fiber_name, SELF()->name);
	else snprintf(dst, n, "%s", SELF()->name);
}
/* ---- Senran v23: execution token + per-strand TLS keys 0x41/0x43 ----
 * TLS key 0x41 is the running fiber (libfiber's record; here the SceFiber guest address,
 * 0 on the thread itself) and 0x43 is libult's current-ULT pointer. Both live in the
 * Thread's shared tls_keys, so with several host strands per tid a blocked strand could
 * wake and read another strand's values. Each strand saves 0x43 when it hands over or
 * enters an HLE call and restores it (and rewrites 0x41 from its own identity) when it
 * next runs guest code as token owner. Module-export guest code is NOT wrapped: libult
 * legitimately sets 0x43 inside its own functions and the caller must observe it. */
static pthread_mutex_t exec_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t exec_cv = PTHREAD_COND_INITIALIZER;
static unsigned exec_gate_waits, exec_nonowner_enters;
static __thread uint32_t my_tls43; static __thread int my_tls43_valid;
static __thread uint32_t my_fiber_addr;   /* cur_fiber's guest SceFiber address (set in fiber_identity) */
static __thread int my_sched_depth;   /* this strand's sched_block_begin nesting (v23) */
static uintptr_t my_strand(void) { return (uintptr_t)pthread_self(); }
static int exec_is_owner(Thread *t) {
	if (__atomic_load_n(&t->exec_owner_epoch, __ATOMIC_ACQUIRE) != __atomic_load_n(&t->epoch, __ATOMIC_ACQUIRE)) return 0;
	if (__atomic_load_n(&t->exec_owner_fiber, __ATOMIC_ACQUIRE) != cur_fiber) return 0;
	/* a fiber strand is identified by its Fiber (its host strand is unknown to the
	 * resumer when a fresh incarnation is created); a thread strand by its host strand */
	return cur_fiber != 0 || __atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE) == my_strand();
}
static void exec_set_locked(Thread *t, uintptr_t strand, struct Fiber *f) {   /* exec_m held */
	__atomic_store_n(&t->exec_owner_epoch, __atomic_load_n(&t->epoch, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
	__atomic_store_n(&t->exec_owner_fiber, f, __ATOMIC_RELEASE);
	__atomic_store_n(&t->exec_owner_strand, strand, __ATOMIC_RELEASE);
	pthread_cond_broadcast(&exec_cv);
}
static void exec_transfer(Thread *t, uintptr_t strand, struct Fiber *f) {
	if (!t) return;
	pthread_mutex_lock(&exec_m); exec_set_locked(t, strand, f); pthread_mutex_unlock(&exec_m);
}
static void exec_clear(Thread *t) { exec_transfer(t, 0, 0); }
static void exec_clear_if_owner(Thread *t) {
	if (!t) return;
	pthread_mutex_lock(&exec_m);
	/* v24: fiber-first identity (exec_is_owner), not strand+fiber equality: a fresh
	 * fiber incarnation's owner strand is 0/stale until fiber_identity/the gate records
	 * the real one, and the old equality test then never cleared its token. */
	if (exec_is_owner(t)) exec_set_locked(t, 0, 0);
	pthread_mutex_unlock(&exec_m);
}
static uint32_t tls_keys_of(Thread *t) {
	if (!t->tls_keys) { t->tls_keys = guest_alloc(256 * 4, 16); memset(G(t->tls_keys), 0, 256 * 4); }
	return t->tls_keys;
}
static void tls_save43(Thread *t) {
	if (t->tls_keys) { my_tls43 = RD32(t->tls_keys + 4 * 0x43); my_tls43_valid = 1; }
}
static void tls_restore_strand(Thread *t) {   /* token owner, about to run guest code */
	if (!t->tls_keys) return;
	uint32_t want41 = cur_fiber ? my_fiber_addr : 0;
	if (RD32(t->tls_keys + 4 * 0x41) != want41) WR32(t->tls_keys + 4 * 0x41, want41);
	if (my_tls43_valid && RD32(t->tls_keys + 4 * 0x43) != my_tls43) WR32(t->tls_keys + 4 * 0x43, my_tls43);
}
void kernel_fiber_dead_exit(void);
static void sched_claim_if_blocked(void);   /* below, with the scheduler */
/* Before guest code resumes on this strand (HLE dispatch exit, thread/fiber entry):
 * a killed strand exits; the token owner proceeds; anyone else waits for the token,
 * giving its scheduler slot up meanwhile so the owner can run and hand over. */
void kernel_exec_gate(void) {
	kernel_fiber_dead_exit();
	Thread *t = SELF();
	if (exec_is_owner(t)) {
		/* v24: record this incarnation's real host strand (fiber_resume transferred
		 * the token with f->host_strand, which is 0 for a fresh/cloned fiber and was
		 * the DEAD incarnation's strand before the clone fix) so strand-keyed readers
		 * (exec_clear_if_owner, slot ownership, stall dump) name the live strand. */
		if (__atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE) != my_strand()) {
			pthread_mutex_lock(&exec_m);
			if (exec_is_owner(t)) exec_set_locked(t, my_strand(), cur_fiber);
			pthread_mutex_unlock(&exec_m);
		}
		sched_claim_if_blocked(); tls_restore_strand(t); return;
	}
	/* a free token (a fresh thread strand) is claimed without giving the scheduler
	 * slot up first: releasing it here would hand the core back to the starter
	 * before the new thread ever ran, inverting StartThread preemption */
	pthread_mutex_lock(&exec_m);
	if (!__atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE)
		&& !__atomic_load_n(&t->exec_owner_fiber, __ATOMIC_ACQUIRE) && !strand_dead()) {
		exec_set_locked(t, my_strand(), cur_fiber);
		pthread_mutex_unlock(&exec_m);
		sched_claim_if_blocked(); tls_restore_strand(t); return;
	}
	pthread_mutex_unlock(&exec_m);
	int b = sched_block_begin();
	pthread_mutex_lock(&exec_m);
	while ((__atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE)
		|| __atomic_load_n(&t->exec_owner_fiber, __ATOMIC_ACQUIRE))
		&& !exec_is_owner(t) && !strand_dead()) {
		t->exec_waiters++; exec_gate_waits++;
		if (exec_gate_waits <= 16)
			fprintf(stderr, "    exec: tid %#x strand %p fiber %p waits for token (owner strand %p fiber %p)\n",
				t->uid, (void *)my_strand(), (void *)cur_fiber,
				(void *)__atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE),
				(void *)__atomic_load_n(&t->exec_owner_fiber, __ATOMIC_ACQUIRE));
		pthread_cond_wait(&exec_cv, &exec_m);
		t->exec_waiters--;
	}
	if (!strand_dead()) exec_set_locked(t, my_strand(), cur_fiber);   /* claim, or record this incarnation's host strand */
	pthread_mutex_unlock(&exec_m);
	kernel_fiber_dead_exit();
	if (b) sched_block_end(); else sched_claim_if_blocked();
	tls_restore_strand(t);
}
/* HLE dispatch entry (main.c wraps host handlers only): save this strand's 0x43 so a
 * change by another strand while this one blocks cannot leak into it. A non-owner
 * entering dispatch already ran guest code without the token (a wake that raced a
 * transfer): counted/logged bounded, its HLE still runs (it may be the wake the owner
 * needs), and the gate on exit serialises it before guest code resumes. */
void kernel_exec_enter(void) {
	Thread *t = SELF();
	if (exec_is_owner(t)) { tls_save43(t); return; }
	if (__atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE) && !strand_dead()) {
		unsigned n = __atomic_add_fetch(&exec_nonowner_enters, 1, __ATOMIC_RELAXED);
		if (n <= 16) fprintf(stderr, "    exec: non-owner dispatch enter tid %#x strand %p fiber %p (owner %p/%p) #%u\n",
			t->uid, (void *)my_strand(), (void *)cur_fiber,
			(void *)__atomic_load_n(&t->exec_owner_strand, __ATOMIC_ACQUIRE),
			(void *)__atomic_load_n(&t->exec_owner_fiber, __ATOMIC_ACQUIRE), n);
	}
}
int waitstats_on(void); uint64_t waitstats_now(void); void waitstats_begin(uint64_t t0); void waitstats_wait(uint64_t t0, uint64_t woken_at); void waitstats_sleep(uint64_t t0); void waitstats_name(const char *n);
void waitstats_queue_edge(const char *,const char *,uint32_t,int,const char *,uint32_t,uint32_t,uint32_t,uint32_t,int,uint64_t);   /* (debug/waitstats.c queue census) */
uint32_t recomp_cur_tid(void) { return cur_tid; }           /* the calling host thread's guest uid (verify.c's RECOMP_WATCH_*) */
const char *recomp_cur_tname(void) { return SELF()->name; }

static Thread *thread_of(uint32_t uid) {   /* 0: the calling thread, as the kernel takes it */
	if (!uid || uid == cur_tid) return SELF();
	if (uid == main_thread.uid) return &main_thread;
	for (int i = 0; i < nthreads; i++) if (threads[i].uid == uid) return threads[i].deleted ? 0 : &threads[i];
	return 0;
}
static int cur_prio(void) { return SELF()->prio; }
static uint64_t mono_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }

/* ---- the scheduler (RECOMP_SCHED=vita; off by default). The Vita gives a game three cores and
 * schedules its threads strictly by priority: a lower-priority thread runs only while every
 * higher-priority runnable thread is blocked, and equal priorities share by round robin. Without
 * this the host runs every guest thread truly concurrently on all of its cores and applies no
 * priority at all, so a job chain whose order the game takes from its priorities can run in an
 * order the console never produces -- Unit 13's scripted enemy entrance (KynapseThread 160,
 * GOM_Worker and the Havok workers 144, the render and audio workers 160, FIOS 66, the display
 * queue 64) never happens on the host, after its door and ragdoll freezes turned out to be
 * sync-semantics bugs.
 *
 * The model: RECOMP_SCHED_CORES (default 3) run slots, slot i being core i (a thread's CPU
 * affinity mask, SCE_KERNEL_CPU_MASK_USER_0..2 = 0x10000 << i, says which it may use; 0 or
 * USER_ALL: any -- FIOS pins its I/O threads to core 2, libgxm its display queue to core 0). A
 * guest thread holds a slot while it runs guest code or a system call that doesn't sleep; it
 * gives the slot up before it sleeps (sched_block_begin: every wait in this file, the display's
 * vblank, input and audio waits) and waits for one again when it wakes (sched_block_end); it also
 * gives it up while the host does device work in its call (main.c's GXM observer rendering a
 * scene, display.c's present, ngs.c's mixing: the GPU's, display's and DSP's work on the
 * hardware -- billed to a CPU slot, the software renderer held one 100+ ms per scene, the timer
 * evicted the render worker mid-scene, and two of nine gate runs of Unit 13's menu came out a
 * black frame). Threads
 * waiting for a slot are in the wait list, by priority (64 highest .. 191 lowest), FIFO within
 * one; a released slot goes straight to the first waiter allowed on it (a handoff: nobody barges
 * in between). Preemption happens where the host can see a thread, at the system-call boundary
 * (main.c calls sched_yield_if_preempted before and after every import call): a strictly
 * higher-priority waiter takes the slot of the lowest-priority holder it may run on (the hardware
 * preempts the lowest-priority core), an equal-priority waiter takes it once the holder has had
 * its quantum (5 ms, RECOMP_SCHED_QUANTUM_US).
 *
 * The hardware also preempts a thread that never makes a system call (its timer interrupt); the
 * host can't stop a host thread in the middle of recompiled code. The monitor thread stands in
 * for the timer: a holder that hasn't passed a boundary for a whole quantum while a waiter is
 * entitled to its slot is evicted -- the slot goes to the waiter, and the evicted thread's host
 * thread, still running, joins the wait list at its next boundary. Without this Unit 13 stopped
 * for good on entering its level: the main thread, preempted inside a Havok job while holding
 * Havok's spinlock (a pure ldrex loop, no system call), waited for a slot that the Havok workers
 * spinning on that lock never gave back. (That preemption itself came from the main thread's
 * priority: the host's default 160, where the game's process parameters ask for 144
 * (sceUserMainThreadPriority 0x100000f0) -- the main thread takes its priority and affinity from
 * there under the scheduler.)
 *
 * Locking: sched_m is a leaf (nothing is taken under it), so giving a slot up (which never waits)
 * is safe under any host lock: wait_on does it with the object's mutex held, just before it sleeps.
 * Waiting for a slot is not: a thread waiting for a slot while holding an object's mutex would stop
 * every slot holder that touches the object (they would block on the mutex, keeping their slots),
 * so sched_block_end is only ever called with no host lock held -- wait_on drops the object's mutex
 * around it (its waiter stays queued meanwhile, and everything it re-checks afterwards is read
 * under the mutex again, so a wake in that gap isn't lost). A thread without a slot still runs host
 * code (the bookkeeping after a wake); only guest code needs a slot. RECOMP_SCHED_LOG=1 prints every
 * handoff and a once-a-second report (the holders, the longest waiter); =2 only the report. */
enum { S_NONE, S_RUN, S_READY, S_BLOCKED, S_EVICTED };
#define SCHED_MAX_CORES 16
int recomp_sched_on;                  /* main.c's dispatch tests it before calling in: nothing while off */
static int sched_cores = 3, sched_log;
static uint64_t sched_quantum = 5000; /* us */
/* round robin among equal priorities at system-call boundaries. The firmware's thread manager
 * (threadmgr.skprx) keeps no time-slice counter in its thread control block and exports nothing
 * like the PSP's RotateThreadReadyQueue: an equal-priority thread waits until the running one
 * blocks. RECOMP_SCHED_RR=0 gives that (run to block); the default keeps the 5 ms round robin
 * until an on-device test settles it. The timer eviction of a thread that makes no system call
 * at all stays either way (Unit 13's Havok spinlock needs it). */
static int sched_rr = 1;
static pthread_mutex_t sched_m = PTHREAD_MUTEX_INITIALIZER;
static Thread *sched_slot[SCHED_MAX_CORES];
static Thread *sched_head;            /* the wait list */
static int sched_best = INT_MAX;      /* the head's priority, read without the lock (the boundary's fast path) */
enum { W_BLOCK, W_PREEMPT, W_QUANTUM, W_EXIT, W_TIMER, W_AFFINITY };
static uint64_t sched_count[6];       /* handoffs by reason since the last report */
static const char *const sched_why[6] = { "block", "preempt", "quantum", "exit", "timer", "affinity" };
static int sched_state(Thread *t) { return __atomic_load_n(&t->s_state, __ATOMIC_RELAXED); }   /* the monitor may evict a holder under sched_m */
static int sched_allowed(Thread *t, int slot) {   /* affinity: core i is SCE_KERNEL_CPU_MASK_USER_i; slots past the console's three take anyone */
	uint32_t m = (t->affinity >> 16) & 7;
	return !m || slot >= 3 || (m >> slot) & 1;
}
static void sq_insert(Thread *t, int front) {   /* sched_m held: by priority, FIFO within one (front: ahead of its equals) */
	Thread **pp = &sched_head;
	while (*pp && ((*pp)->prio < t->prio || (!front && (*pp)->prio == t->prio))) pp = &(*pp)->s_next;
	t->s_next = *pp; *pp = t;
	__atomic_store_n(&t->s_state, S_READY, __ATOMIC_RELAXED); t->s_since = mono_us();
	__atomic_store_n(&sched_best, sched_head->prio, __ATOMIC_RELAXED);
}
static void sq_remove(Thread *t) {
	for (Thread **pp = &sched_head; *pp; pp = &(*pp)->s_next) if (*pp == t) { *pp = t->s_next; break; }
	t->s_next = 0;
	__atomic_store_n(&sched_best, sched_head ? sched_head->prio : INT_MAX, __ATOMIC_RELAXED);
}
static void sched_take(Thread *t, int slot) {   /* sched_m held */
	sched_slot[slot] = t; t->s_slot = slot; t->s_since = t->s_quiet = mono_us(); t->s_seen = t->s_boundaries;
	__atomic_store_n(&t->s_state, S_RUN, __ATOMIC_RELAXED);
}
static int sched_free_slot(Thread *t) { for (int i = 0; i < sched_cores; i++) if (!sched_slot[i] && sched_allowed(t, i)) return i; return -1; }
static Thread *sched_waiter_for(int slot) { for (Thread *w = sched_head; w; w = w->s_next) if (sched_allowed(w, slot)) return w; return 0; }
/* slot `slot` is free: to the first waiter allowed on it, woken here, or it stays free (sched_m
 * held). Invariant: a slot is free only while no waiter may run on it. */
static void sched_hand(int slot, Thread *from, int why) {
	Thread *n = sched_waiter_for(slot);
	if (!n) return;
	if (sched_log == 1) fprintf(stderr, "    sched: core %d %s(%d) -> %s(%d) [%s; waited %llu us]\n", slot, from->name, from->prio, n->name, n->prio,
	                            sched_why[why], (unsigned long long)(mono_us() - n->s_since));
	sched_count[why]++;
	sq_remove(n); sched_take(n, slot);
	pthread_cond_signal(&n->s_cv);
}
static void sched_release(Thread *t, int why) { int slot = t->s_slot; sched_slot[slot] = 0; sched_hand(slot, t, why); }   /* sched_m held, t in S_RUN */
static void sched_wait_turn(Thread *t) {   /* sched_m held */
	extern __thread int recomp_excl_valid;
	extern __thread uint32_t recomp_switch_seq; extern __thread int recomp_excl_drop_reason;
	recomp_excl_valid = 0;   /* the thread is about to yield the CPU: the firmware's scheduler clears the exclusive monitor on a context switch, so a strex after this point must fail and its loop retry (a stale ldrex value must never publish) */
	recomp_excl_drop_reason = 2; recomp_switch_seq++;   /* P0b diag: this drop site's tag + the switch sequence rt.h's staleness check compares */
	while (t->s_state != S_RUN) pthread_cond_wait(&t->s_cv, &sched_m);
}
static void sched_get_slot(Thread *t, int front) {   /* sched_m held: a free slot it may use (nobody waiting can use it), else the list */
	int slot = sched_free_slot(t);
	if (slot >= 0) sched_take(t, slot);
	else { sq_insert(t, front); sched_wait_turn(t); }
}
/* t enters the scheduler: a thread being started, by its starter (in the starter's call, so a
 * higher-priority thread preempts its starter at that call's boundary, as StartThread does on the
 * hardware); the main thread at start-up */
static int sched_is_owner_strand(Thread *t) {   /* v23: only the slot-owner strand touches s_state */
	/* v24 fiber-first: a fiber owner is identified by its Fiber alone (its host strand
	 * is 0/stale until the incarnation actually runs -- clone/resume record it later);
	 * strand equality would make the live fiber a non-owner of its own slot. */
	if (t->s_owner_fiber || cur_fiber) return t->s_owner_fiber == cur_fiber;
	if (!t->s_owner_strand) return 1;   /* unclaimed: the thread's own strand claims it */
	return t->s_owner_strand == my_strand();
}
static void sched_claim_owner(Thread *t) { t->s_owner_strand = my_strand(); t->s_owner_fiber = cur_fiber; }
static void sched_admit(Thread *t) {
	if (!recomp_sched_on) return;
	pthread_mutex_lock(&sched_m);
	pthread_cond_init(&t->s_cv, 0);
	t->s_depth = 0; t->s_next = 0; t->s_owner_strand = 0; t->s_owner_fiber = 0; t->s_blocked_strand = 0; t->s_blocked_fiber = 0;
	if (t == SELF() && !cur_fiber) sched_claim_owner(t);   /* the main thread admits itself; a starter admitting another leaves it unclaimed for that thread's own strand */
	int slot = sched_free_slot(t);
	if (slot >= 0) sched_take(t, slot); else sq_insert(t, 0);
	pthread_mutex_unlock(&sched_m);
}
static void sched_thread_start(Thread *t) {   /* on t's own host thread, before its guest code: until it holds a slot */
	if (!recomp_sched_on) return;
	pthread_mutex_lock(&sched_m); sched_claim_owner(t); sched_wait_turn(t); pthread_mutex_unlock(&sched_m);
}
/* v23: the exec-token gate acquired the token while the Thread's slot state was left
 * BLOCKED by the previous owner strand (killed/cloned while blocked): claim the blocked
 * state and take a slot before guest code runs. READY/RUN-by-another is left alone here:
 * that strand is queued/holding for the Thread and the gate's caller already released
 * its own slot; the state resolves when that strand exits or hands over. */
static void sched_claim_if_blocked(void) {
	if (!recomp_sched_on) return;
	Thread *t = SELF();
	if (sched_state(t) != S_BLOCKED) return;   /* fast path: no lock on the dispatch boundary */
	pthread_mutex_lock(&sched_m);
	if (t->s_state == S_BLOCKED && t->s_blocked_strand != my_strand()) {
		t->s_blocked_strand = my_strand(); t->s_blocked_fiber = cur_fiber; sched_claim_owner(t);
		t->s_depth = 1; my_sched_depth = 1;
		pthread_mutex_unlock(&sched_m);
		sched_block_end();
		return;
	}
	pthread_mutex_unlock(&sched_m);
}
/* v23: a killed strand exits holding the slot state: leave it BLOCKED (slot released)
 * so the next token owner's gate claims it, instead of leaking a RUN slot. */
static void sched_dead_strand_exit(void) {
	if (!recomp_sched_on) return;
	Thread *t = SELF();
	pthread_mutex_lock(&sched_m);
	if (sched_is_owner_strand(t) && (t->s_state == S_RUN || t->s_state == S_EVICTED)) {
		if (t->s_state == S_RUN) sched_release(t, W_BLOCK);
		__atomic_store_n(&t->s_state, S_BLOCKED, __ATOMIC_RELAXED);
		t->s_blocked_strand = my_strand(); t->s_blocked_fiber = cur_fiber;
	}
	pthread_mutex_unlock(&sched_m);
}
static void sched_thread_exit(Thread *t) {    /* t ends: its slot goes on */
	if (!recomp_sched_on) return;
	pthread_mutex_lock(&sched_m);
	if (sched_is_owner_strand(t)) {
		if (t->s_state == S_RUN) sched_release(t, W_EXIT);
		if (t->s_state == S_RUN || t->s_state == S_EVICTED || t->s_state == S_BLOCKED) __atomic_store_n(&t->s_state, S_NONE, __ATOMIC_RELAXED);
		t->s_owner_strand = 0; t->s_owner_fiber = 0; t->s_blocked_strand = 0; t->s_blocked_fiber = 0;
	}
	pthread_mutex_unlock(&sched_m);
}
/* before a sleep: give the slot up (safe under any host lock) -> 1 if sched_block_end must follow */
int sched_block_begin(void) {
	if (!recomp_sched_on) return 0;
	Thread *t = SELF();
	if (!sched_is_owner_strand(t)) return 0;   /* v23: another strand owns the slot: this strand's sleep must not release it */
	int s = sched_state(t);
	if (s == S_BLOCKED) {
		if (t->s_blocked_strand != my_strand() || t->s_blocked_fiber != cur_fiber) return 0;
		my_sched_depth++; t->s_depth = my_sched_depth; return 1;
	}
	if (s != S_RUN && s != S_EVICTED) return 0;   /* not a scheduled thread (a host thread; a unit test's helper) */
	pthread_mutex_lock(&sched_m);
	if (!sched_is_owner_strand(t)) { pthread_mutex_unlock(&sched_m); return 0; }
	sched_claim_owner(t);
	if (t->s_state == S_RUN) sched_release(t, W_BLOCK);   /* (evicted meanwhile: its slot is someone else's already) */
	__atomic_store_n(&t->s_state, S_BLOCKED, __ATOMIC_RELAXED);
	t->s_blocked_strand = my_strand(); t->s_blocked_fiber = cur_fiber;
	my_sched_depth = 1; t->s_depth = 1;
	pthread_mutex_unlock(&sched_m);
	return 1;
}
/* after the sleep: a slot again, behind the waiting threads of its own priority (a woken thread
 * goes to the end of its ready queue). Never with a host lock held (above). */
void sched_block_end(void) {
	Thread *t = SELF();
	if (t->s_state != S_BLOCKED) return;
	if (t->s_blocked_strand != my_strand() || t->s_blocked_fiber != cur_fiber) return;   /* v23: only the strand that gave the slot up takes it back */
	if (my_sched_depth > 0 && --my_sched_depth) { t->s_depth = my_sched_depth; return; }
	t->s_depth = 0;
	pthread_mutex_lock(&sched_m);
	sched_claim_owner(t);
	sched_get_slot(t, 0);
	t->s_blocked_strand = 0; t->s_blocked_fiber = 0;
	pthread_mutex_unlock(&sched_m);
	pthread_mutex_lock(&exec_m); pthread_cond_broadcast(&exec_cv); pthread_mutex_unlock(&exec_m);   /* a token waiter may be polling slot state */
}
/* the system-call boundary (main.c, before and after every import call; ChangeThreadPriority and
 * ChangeThreadCpuAffinityMask): the slot goes to a waiter that should have it (the model above) */
void sched_yield_if_preempted(void) {
	if (!recomp_sched_on) return;
	Thread *t = SELF();
	if (!sched_is_owner_strand(t)) return;   /* v23: a non-owner strand neither holds nor yields the slot */
	int s = sched_state(t);
	if (s == S_RUN) {
		t->s_boundaries++;   /* the monitor's sign of life: a holder whose count stands still for a quantum is running without system calls */
		int best = __atomic_load_n(&sched_best, __ATOMIC_RELAXED);
		if (best > t->prio && sched_allowed(t, t->s_slot)) return;   /* the common case: no waiter outranks or ties this thread */
	} else if (s != S_EVICTED) return;
	uint64_t now = mono_us();
	pthread_mutex_lock(&sched_m);
	int why = -1;
	if (t->s_state == S_EVICTED) why = W_TIMER;   /* the monitor took its slot while it ran on: now it waits like a preempted thread */
	else if (t->s_state == S_RUN && !sched_allowed(t, t->s_slot)) why = W_AFFINITY;
	else if (t->s_state == S_RUN) {
		Thread *w = sched_waiter_for(t->s_slot);
		if (w && w->prio < t->prio) {
			int lowest = t->prio;   /* the lowest priority among the holders of the cores w may use */
			for (int i = 0; i < sched_cores; i++) if (sched_slot[i] && sched_allowed(w, i) && sched_slot[i]->prio > lowest) lowest = sched_slot[i]->prio;
			if (lowest == t->prio || now - w->s_since >= sched_quantum) why = W_PREEMPT;
		} else if (w && w->prio == t->prio && sched_rr && now - t->s_since >= sched_quantum) why = W_QUANTUM;
	}
	if (why >= 0) {
		if (why != W_TIMER) sched_release(t, why);
		sched_get_slot(t, why != W_QUANTUM);   /* preempted: first among its equals again; its quantum used up: last */
	}
	pthread_mutex_unlock(&sched_m);
}
/* a priority change (ChangeThreadPriority): a waiting thread moves to the end of its new
 * priority's place in the list; then the caller passes a boundary (it may be outranked now) */
static void sched_set_prio(Thread *t, int prio) {
	if (!recomp_sched_on) { t->prio = prio; return; }
	pthread_mutex_lock(&sched_m);
	t->prio = prio;
	if (t->s_state == S_READY) { uint64_t since = t->s_since; sq_remove(t); sq_insert(t, 0); t->s_since = since; }
	pthread_mutex_unlock(&sched_m);
	sched_yield_if_preempted();
}
/* an affinity change (ChangeThreadCpuAffinityMask): the caller moves at once if its core is no
 * longer allowed (its boundary); another running thread moves at its next one */
static void sched_set_affinity(Thread *t, uint32_t mask) {
	if (t == SELF()) thread_place_guest(t->name, mask);
	if (!recomp_sched_on) { t->affinity = mask; return; }
	pthread_mutex_lock(&sched_m);
	t->affinity = mask;
	if (t->s_state == S_READY) { uint64_t since = t->s_since; sq_remove(t); sq_insert(t, 0); t->s_since = since; }
	for (int i = 0; i < sched_cores; i++) if (!sched_slot[i] && sched_waiter_for(i)) sched_hand(i, t, W_AFFINITY);   /* a free core it may now use */
	pthread_mutex_unlock(&sched_m);
	sched_yield_if_preempted();
}
/* the timer (sched_m held): a holder that passed no boundary for a quantum loses its slot to a
 * waiter that would have preempted it, the lowest-priority such holder first */
static void sched_tick(uint64_t now) {
	for (int i = 0; i < sched_cores; i++) {   /* s_quiet: since when a holder has passed no boundary */
		Thread *h = sched_slot[i];
		if (h && h->s_boundaries != h->s_seen) { h->s_seen = h->s_boundaries; h->s_quiet = now; }
	}
	for (;;) {
		Thread *victim = 0, *to = 0;
		for (Thread *w = sched_head; w && !victim; w = w->s_next)
			for (int i = 0; i < sched_cores; i++) {
				Thread *h = sched_slot[i];
				if (!h || !sched_allowed(w, i) || now - h->s_quiet < sched_quantum) continue;
				if (w->prio > h->prio || (victim && h->prio <= victim->prio)) continue;   /* w outranks or ties it (a tie: its quantum is over) */
				victim = h; to = w;
			}
		if (!victim) break;
		int slot = victim->s_slot;
		sched_slot[slot] = 0;
		__atomic_store_n(&victim->s_state, S_EVICTED, __ATOMIC_RELAXED);
		if (sched_log == 1) fprintf(stderr, "    sched: core %d %s(%d) evicted for %s(%d) [timer: no system call for %llu us]\n", slot, victim->name, victim->prio,
		                            to->name, to->prio, (unsigned long long)(now - victim->s_quiet));
		sched_count[W_TIMER]++;
		sq_remove(to); sched_take(to, slot); pthread_cond_signal(&to->s_cv);
	}
}
static void sched_report(uint64_t now) {   /* RECOMP_SCHED_LOG: who holds the slots, who has waited longest (sched_m held) */
	char line[1024]; int n = snprintf(line, sizeof line, "    sched: slots");
	for (int i = 0; i < sched_cores && n < (int)sizeof line - 64; i++) {
		Thread *t = sched_slot[i];
		n += t ? snprintf(line + n, sizeof line - n, " [%s(%d) %llu ms]", t->name, t->prio, (unsigned long long)(now - t->s_since) / 1000)
		       : snprintf(line + n, sizeof line - n, " [idle]");
	}
	int nready = 0; Thread *longest = 0;
	for (Thread *t = sched_head; t; t = t->s_next) { nready++; if (!longest || t->s_since < longest->s_since) longest = t; }
	if (longest && n < (int)sizeof line - 96)
		n += snprintf(line + n, sizeof line - n, "; %d ready, longest %s(%d) %llu ms", nready, longest->name, longest->prio, (unsigned long long)(now - longest->s_since) / 1000);
	if (n < (int)sizeof line - 128)
		snprintf(line + n, sizeof line - n, "; handoffs %llu block, %llu preempt, %llu quantum, %llu exit, %llu timer, %llu affinity",
		         (unsigned long long)sched_count[0], (unsigned long long)sched_count[1], (unsigned long long)sched_count[2],
		         (unsigned long long)sched_count[3], (unsigned long long)sched_count[4], (unsigned long long)sched_count[5]);
	memset(sched_count, 0, sizeof sched_count);
	fprintf(stderr, "%s\n", line);
}
static void *sched_monitor(void *p) {   /* a host thread (never scheduled): the timer every quantum, the report every second */
	(void)p;
	uint64_t next_report = mono_us() + 1000000;
	for (;;) {
		uint64_t tick = sched_quantum < 2000 ? sched_quantum / 2 : 1000;   /* a fraction of the quantum: an eviction comes within 1-2 ms of it running out */
		struct timespec ts = { 0, (long)tick * 1000 };
		nanosleep(&ts, 0);
		pthread_mutex_lock(&sched_m);
		uint64_t now = mono_us();
		sched_tick(now);
		if (sched_log && now >= next_report) { sched_report(now); next_report = now + 1000000; }
		pthread_mutex_unlock(&sched_m);
	}
	return 0;
}
static int priority_of(uint32_t p);
extern uint32_t process_param;
/* start-up (main.c, on the main thread before any guest code): RECOMP_SCHED=vita turns the
 * scheduler on, gives the main thread the priority and affinity the program's process parameters
 * ask for (SceProcessParam +0x14 sceUserMainThreadPriority, +0x28 sceUserMainThreadCpuAffinityMask:
 * pointers to the values, 0 for the defaults) and admits it */
void kernel_sched_init(void) {
	adpf_register(&main_thread, "main");   /* vc240: thread ini yang menjalankan guest entry (main.c) */
	lwm_count_on = getenv("RECOMP_LWM_COUNT") != NULL;
	const char *e = getenv("RECOMP_SCHED");
	/* the main thread's priority and affinity are the process parameters' (sceUserMainThreadPriority
	 * / ...CpuAffinityMask), scheduler or not: Unit 13 asks for 144 and the host ran it at 160, so
	 * its Havok workers (144) could preempt it -- impossible on hardware -- and GetThreadInfo on
	 * the main thread answered 160 */
	Thread *m = SELF();
	if (process_param && RD32(process_param + 4) == 0x32505350u) {   /* "PSP2" */
		uint32_t pp = RD32(process_param + 0x14), ap = RD32(process_param) >= 0x2c ? RD32(process_param + 0x28) : 0;
		if (pp) m->prio = m->init_prio = priority_of(RD32(pp));
		if (ap) m->affinity = RD32(ap);
	}
	thread_place_guest("main", m->affinity);
	exec_transfer(m, my_strand(), 0);   /* v23: the main strand owns the main Thread from the start */
	if (!e || strcmp(e, "vita")) return;
	if (getenv("RECOMP_SCHED_CORES")) sched_cores = atoi(getenv("RECOMP_SCHED_CORES"));
	if (sched_cores < 1) sched_cores = 1;
	if (sched_cores > SCHED_MAX_CORES) sched_cores = SCHED_MAX_CORES;
	if (getenv("RECOMP_SCHED_QUANTUM_US")) sched_quantum = strtoull(getenv("RECOMP_SCHED_QUANTUM_US"), 0, 0);
	if (sched_quantum < 100) sched_quantum = 100;
	sched_log = getenv("RECOMP_SCHED_LOG") ? atoi(getenv("RECOMP_SCHED_LOG")) : 0;
	if (getenv("RECOMP_SCHED_RR")) sched_rr = atoi(getenv("RECOMP_SCHED_RR")) != 0;
	recomp_sched_on = 1;
	sched_admit(m);
	fprintf(stderr, "scheduler: %d cores, strict priority, %llu us quantum%s; main thread priority %d affinity %#x\n", sched_cores,
	        (unsigned long long)sched_quantum, sched_rr ? "" : ", no round robin among equal priorities", m->prio, m->affinity);
	pthread_t th; pthread_create(&th, 0, sched_monitor, 0); pthread_detach(th);
}
static void thread_waits(uint32_t type, uint32_t id) { Thread *t = SELF(); t->wait_type = type; t->wait_id = id; }
/* a priority as sceKernelCreateThread/ChangeThreadPriority take it: 64..191, or relative to the
 * default (SCE_KERNEL_DEFAULT_PRIORITY 0x10000100 +- n, the default itself being 160) */
static int priority_of(uint32_t p) {
	int v = (int)p;
	if (v >= 0x10000000) v = v - 0x10000100 + 160;
	if (v < 1) v = 1; if (v > 255) v = 255;   /* out of range is an error on the firmware; keep the thread runnable here (no scheduler applies it) */
	return v;
}
static void h_get_thread_id(Cpu *c) { RET(cur_tid); }
#define PROCESS_ID 0x40000005u   /* the one process: its uid, as GetThreadInfo reports it too (libfios2 asks for it) */
static void h_get_process_id(Cpu *c) { RET(PROCESS_ID); }

/* thread event handlers (sceKernelRegisterThreadEventHandler): called on the starting or exiting
 * thread itself, as (type, threadId, arg, common); type 4 start, 8 exit */
typedef struct { uint32_t uid, thid, mask, handler, common; int live; } ThreadEvent;
static ThreadEvent tevents[16];
static int ntevents;
static void thread_event(Cpu *base, Thread *t, uint32_t type) {
	for (int i = 0; i < ntevents; i++) {
		ThreadEvent *e = &tevents[i];
		if (!e->live || !(e->mask & type)) continue;
		if (e->thid && e->thid != t->uid && thread_of(e->thid)) continue;   /* a specific other thread; anything else means all threads */
		extern GuestFn guest_lookup(uint32_t a);
		GuestFn f = guest_lookup(e->handler & ~1u);
		if (!f) continue;
		Cpu n = *base;
		n.r[0] = type; n.r[1] = t->uid; n.r[2] = 0; n.r[3] = e->common;
		n.r[13] = (base->r[13] - 512) & ~7u; n.r[14] = 0xfffffffe;
		f(&n);
	}
}
static void h_register_thread_event(Cpu *c) {   /* (name, thid, eventMask, handler, common) */
	klock_take();
	if (ntevents >= 16) { klock_give(); RET(0x80028060u); return; }   /* THREAD_EVENT_ERROR */
	ThreadEvent *e = &tevents[ntevents++];
	e->uid = 0x40030001 + 2 * (ntevents - 1); e->thid = A1; e->mask = A2; e->handler = A3; e->common = STK(0); e->live = 1;
	klock_give();
	RET(e->uid);
}
static void h_unregister_thread_event(Cpu *c) {
	for (int i = 0; i < ntevents; i++) if (tevents[i].uid == A0 && tevents[i].live) { tevents[i].live = 0; RET(0); return; }
	RET(0x80028061u);   /* UNKNOWN_THREAD_EVENT_ID */
}

static void h_create_thread(Cpu *c) {   /* (name, entry, priority, stack size, attr, affinity, opt) */
	klock_take();
	if (nthreads >= MAX_THREADS) { klock_give(); fprintf(stderr, "thread table full (%d)\n", MAX_THREADS);
		fulllog_line("thread", "create name=\"%s\" entry=%#x result=%#x why=table-full lr=%#x", A0 ? (char *)G(A0) : "?", A1, 0x80028020u, c->r[14]);
		RET(0x80028020u); return; }   /* THREAD_ERROR */
	Thread *t = &threads[nthreads];
	memset(t, 0, sizeof *t);
	t->uid = 0x40010100 + 2 * nthreads++;
	t->entry = A1;
	t->init_prio = t->prio = priority_of(A2);
	t->stack_size = A3 < 0x4000 ? 0x4000 : A3;
	t->stack = guest_alloc(t->stack_size, 4096);
	t->attr = STK(0); t->affinity = STK(1);
	snprintf(t->name, sizeof t->name, "%s", A0 ? (char *)G(A0) : "?");
	klock_give();
	fprintf(stderr, "    thread '%s' uid %#x entry %#x stack %#x+%#x prio %d affinity %#x\n", t->name, t->uid, t->entry, t->stack, t->stack_size, t->prio, t->affinity);
	{ char q[256]; fulllog_line("thread", "create name=\"%s\" uid=%#x entry=%#x stack=%#x stack_size=%#x prio=%d affinity=%#x attr=%#x result=%#x lr=%#x",
	                            fulllog_q(t->name, q, sizeof q), t->uid, t->entry, t->stack, t->stack_size, t->prio, t->affinity, t->attr, t->uid, c->r[14]); }
	RET(t->uid);
}
static void thread_done(Thread *t, uint32_t status) {
	adpf_unregister(t);   /* vc240: TID produsen mati dicabut sebelum done=1 membuka restart */
	{ char q[256]; fulllog_line("thread", "exit name=\"%s\" uid=%#x entry=%#x status=%#x",
	                            fulllog_q(t->name, q, sizeof q), t->uid, t->entry, status); }
	exec_clear_if_owner(t);   /* v23: a finished thread strand releases the token (a fiber ending the thread transfers it in fiber_thread_exits first) */
	sched_thread_exit(t);
	klock_take();
	t->status = status; t->done = 1;
	pthread_cond_broadcast(&kcond);
	klock_give();
}
static void *thread_main(void *p) {
	Thread *t = p;
	{	/* the guest thread's name on the host thread: profilers, samplers and /proc show it (15 chars on Linux) */
		char nm[16]; snprintf(nm, sizeof nm, "%s", t->name);
#ifdef __APPLE__
		pthread_setname_np(nm);
#else
		pthread_setname_np(pthread_self(), nm);
#endif
		if (waitstats_on()) waitstats_name(t->name);
	}
	plat_thread_guard();   /* room for the fault handlers on a stack overflow (platform.h) */
	recomp_runfast();   /* FPCR is per host thread */
	if (!strcmp(t->name, "CThread")) adpf_register(t, "CThread");   /* vc240: job producer aktual */
	cur_tid = t->uid; cur_thread = t;
	thread_place_guest(t->name, t->affinity);
	extern uint32_t tls_block(void);
	recomp_tpidruro = tls_block();
	extern GuestFn guest_lookup(uint32_t a);
	GuestFn f = guest_lookup(t->entry & ~1u);
	sched_thread_start(t);   /* admitted by its starter (spawn): runs once it has a slot */
	kernel_exec_gate();      /* v23: and once it holds the Thread's execution token */
	if (f) {
		thread_event(t->cpu, t, 4);
		f(t->cpu);
		thread_event(t->cpu, t, 8);
	} else { fprintf(stderr, "thread '%s': entry %#x is not recompiled code\n", t->name, t->entry);
		char q[256]; fulllog_line("thread", "start-failed name=\"%s\" uid=%#x entry=%#x why=entry-not-recompiled",
		                          fulllog_q(t->name, q, sizeof q), t->uid, t->entry); }
	thread_done(t, t->cpu->r[0]);
	return 0;
}
static void thread_kill_strands(Thread *t, struct Fiber *except);   /* v22, below */
static void spawn(Thread *t, Cpu *n) {
	t->cpu = n; t->started = 1;
	pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 16u << 20);   /* host stack: recompiled frames are big */
	pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);   /* nobody joins: WaitThreadEnd uses kcond */
	sched_admit(t);
	{ int e = pthread_create(&t->th, &at, thread_main, t);
	  char q[256];
	  fulllog_line("thread", "start name=\"%s\" uid=%#x entry=%#x result=%d%s", fulllog_q(t->name, q, sizeof q),
	               t->uid, t->entry, e, e ? " why=pthread_create-failed" : "");
	  if (e) fprintf(stderr, "thread '%s': pthread_create failed %d\n", t->name, e); }
}
static void h_start_thread(Cpu *c) {   /* (uid, arg size, arg block): the block is copied to the new stack */
	Thread *t = thread_of(A0);
	if (!t || t == &main_thread) {
		fulllog_line("thread", "start uid=%#x result=%#x why=unknown-thread lr=%#x", A0, E_UNKNOWN_THREAD_ID, c->r[14]);
		RET(E_UNKNOWN_THREAD_ID); return; }
	/* NOT_DORMANT only while it runs: a thread that ended (returned or sceKernelExitThread) is DORMANT again and
	 * starts anew, as the firmware's does (a game's worker thread started once per job; refused, every job after the
	 * first was dropped -- NIGHT-01 batch B). The old host thread is past thread_done and touches nothing of t (its
	 * Cpu block is reused here) */
	klock_take();
	const int running = t->started && !t->done;
	if (!running) { t->done = 0; t->status = 0; t->signal_pending = 0; t->signal_waiters = 0; memset(t->signal_waiter, 0, sizeof t->signal_waiter); __atomic_store_n(&t->cb_pending, 0, __ATOMIC_RELAXED); t->wait_type = t->wait_id = 0; t->fiber = 0; t->exec_fiber = 0; t->run_active = 0; t->fgo = t->fexit = 0;
		__atomic_add_fetch(&t->epoch, 1, __ATOMIC_SEQ_CST); exec_clear(t); t->run_caller_strand = 0; }   /* v23: restart releases any zombie's token; v20 audit: every start clears signal/callback state (Vita3K thread.cpp:220); v22: the epoch bump kills every wait a previous incarnation's strand still holds, so it cannot consume this incarnation's wake/grant or decrement its registry */
	klock_give();
	if (running) { char q[256];
		fulllog_line("thread", "start name=\"%s\" uid=%#x result=%#x why=not-dormant lr=%#x",
		             fulllog_q(t->name, q, sizeof q), t->uid, E_NOT_DORMANT, c->r[14]);
		RET(E_NOT_DORMANT); return; }
	thread_kill_strands(t, 0);   /* v22: no strand of the previous incarnation survives the restart */
	Cpu *n = t->cpu ? t->cpu : calloc(1, sizeof *n);
	memset(n, 0, sizeof *n);
	uint32_t sp = t->stack + t->stack_size - 16, size = A1;
	if (size && A2) { sp = (sp - size) & ~7u; memcpy(G(sp), G(A2), size); }
	n->r[0] = size; n->r[1] = size && A2 ? sp : 0;
	n->r[13] = sp & ~7u; n->r[14] = 0xfffffffe;
	n->fpscr = 0x03000000;
	spawn(t, n);
	RET(0);
}
/* run guest code on a new thread and wait for it (the loader runs a module's module_start that
 * way: some end it with sceKernelExitThread) -> its exit status */
uint32_t kernel_run_thread(const char *name, uint32_t entry) {
	klock_take();
	Thread *t = &threads[nthreads];
	memset(t, 0, sizeof *t);
	t->uid = 0x40010100 + 2 * nthreads++;
	t->entry = entry; t->stack_size = 0x40000; t->stack = guest_alloc(t->stack_size, 4096);
	t->init_prio = t->prio = 160;
	snprintf(t->name, sizeof t->name, "%s", name);
	klock_give();
	{ char q[256]; fulllog_line("module", "run-thread name=\"%s\" uid=%#x entry=%#x",
	                            fulllog_q(name, q, sizeof q), t->uid, entry); }
	Cpu *n = calloc(1, sizeof *n);
	n->r[13] = t->stack + t->stack_size - 16; n->r[14] = 0xfffffffe; n->fpscr = 0x03000000;
	spawn(t, n);
	klock_take();
	int b = 0;
	while (!t->done) { if (!b) b = sched_block_begin(); pthread_cond_wait(&kcond, &klock); }
	klock_give();
	if (b) sched_block_end();
	{ char q[256]; fulllog_line("module", "run-thread-returned name=\"%s\" uid=%#x entry=%#x status=%#x",
	                            fulllog_q(name, q, sizeof q), t->uid, entry, t->status); }
	return t->status;
}
static void fiber_thread_exits(void);   /* below: a fiber ending its thread releases the thread's host thread too */
static void h_exit_thread(Cpu *c) {
	Thread *t = cur_thread;
	fiber_thread_exits();
	if (t && !cur_fiber) exec_clear_if_owner(t);   /* v23 */
	if (!t) { fprintf(stderr, "main thread exited (%#x)\n", A0);
		fulllog_line("thread", "exit name=\"main\" status=%#x why=sceKernelExitThread", A0);
		fulllog_close("main-thread-exit");
		exit(0); }
	if (!cur_fiber) thread_kill_strands(t, 0);   /* v22: fibers left blocked by the exiting thread die with it */
	uint32_t status = A0;
	thread_event(c, t, 8);
	thread_done(t, status);
	pthread_exit(0);
}
static void h_exit_delete_thread(Cpu *c) { if (cur_thread) cur_thread->deleted = 1; h_exit_thread(c); }
static void h_delete_thread(Cpu *c) {
	Thread *t = thread_of(A0);
	if (!t || t == &main_thread) {
		fulllog_line("thread", "delete uid=%#x result=%#x why=unknown-thread lr=%#x", A0, E_UNKNOWN_THREAD_ID, c->r[14]);
		RET(E_UNKNOWN_THREAD_ID); return; }
	if (t->started && !t->done) { char q[256];
		fulllog_line("thread", "delete name=\"%s\" uid=%#x result=%#x why=not-dormant lr=%#x",
		             fulllog_q(t->name, q, sizeof q), t->uid, E_NOT_DORMANT, c->r[14]);
		RET(E_NOT_DORMANT); return; }   /* only a dormant thread can be deleted */
	t->deleted = 1;
	{ char q[256]; fulllog_line("thread", "delete name=\"%s\" uid=%#x result=0 lr=%#x",
	                            fulllog_q(t->name, q, sizeof q), t->uid, c->r[14]); }
	RET(0);
}
/* the *CB system calls (WaitSemaCB, WaitEventFlagCB, ...): while the thread sleeps, a notification
 * of a callback it owns wakes it to run the callback, then the wait goes on with the time left --
 * here the waiter leaves the queue and the operation starts over (E_CB_RETRY, see cb_call), as the
 * kernel's re-check after a callback does. Inside a callback a CB wait is a plain wait (no nesting). */
static __thread int cb_wait, in_callbacks;
static pthread_mutex_t cblock = PTHREAD_MUTEX_INITIALIZER;   /* a thread's cb_pending and its published sleeps */
static Thread *cb_thread(void) { return cb_wait && !in_callbacks ? SELF() : 0; }
/* Senran v14: every host thread sleeping in a CB wait registers its own sleep, keyed by the guest
 * Thread it runs as. Before, Thread carried one (wait_m, wait_cv) slot: a fiber and its thread --
 * or two fibers of one thread (LoadThread/CThread style job systems) -- in CB waits at once
 * overwrote each other's published sleep, and cb_wake broadcast only the last one published, so
 * the other waiter's callback wake was lost (it slept on in WaitEventFlagCB while its completion
 * callback sat notified: a candidate for the stuck-after-tutorial loading, CRI FS idle in CB
 * waits with the last pread done). cb_wake now broadcasts every registered sleep of the thread. */
typedef struct CbSleeper { Thread *t; pthread_mutex_t *m; pthread_cond_t *cv; struct Fiber *fiber; uint64_t epoch; struct CbSleeper *next; } CbSleeper;
static CbSleeper *cb_sleepers; static __thread CbSleeper *my_sleeper;
/* Senran v75 (RAM): a host strand that ever waited leaked its wait_cv cond
 * (~48 B) and its CbSleeper (~48 B) for the process lifetime -- combat churns
 * ~109k fiber incarnations/min (v74 log: fibers 284->320,650 in 2.93 min,
 * fiblive only 3-32, so the strands are NOT still running; the structs were
 * retained dead). Pool both at host-thread exit (pthread_key destructor) and
 * hand them to the next strand that needs one: pool size is bounded by peak
 * concurrent waiting strands, not by incarnations ever made. A sleeper is
 * pooled only unregistered (t==0 && next==0, the state cb_publish_locked's
 * unpublish leaves); a cond only at thread exit, when its only waiter (this
 * strand) is gone -- every wait on it loops on its predicate (wait_on,
 * kernel_cb_sleep), so a stale collected broadcast (cb_wake) landing on a
 * reused cond is a spurious wake the loop re-checks, never a lost/extra
 * grant. RECOMP_STRAND_POOL=0: old behaviour exactly (fresh alloc, leaked at
 * exit). Env is read at alloc/exit, not cached, so a test process can pick. */
static int strand_pool_on(void) { const char *e = getenv("RECOMP_STRAND_POOL"); return !(e && *e && *e == '0'); }
static pthread_mutex_t strand_pool_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t *strand_cv_pool;      /* free list, linked through the cond's first word (re-init on reuse) */
static CbSleeper *strand_sleeper_pool;      /* free list through CbSleeper.next (t stays 0) */
static pthread_key_t strand_cv_key, strand_sleeper_key; static pthread_once_t strand_pool_once = PTHREAD_ONCE_INIT;
static void strand_cv_destructor(void *v) {
	if (!v || !strand_pool_on()) return;   /* pool off: leaked, as before v75 */
	pthread_mutex_lock(&strand_pool_m);
	*(pthread_cond_t **)v = strand_cv_pool; strand_cv_pool = (pthread_cond_t *)v;
	pthread_mutex_unlock(&strand_pool_m);
}
static void strand_sleeper_destructor(void *v) {
	CbSleeper *sl = v;
	if (!sl || !strand_pool_on()) return;
	if (sl->t || sl->next) return;   /* still registered at exit: never pool a live registry node (leaked, as before) */
	sl->m = 0; sl->cv = 0; sl->fiber = 0; sl->epoch = 0;
	pthread_mutex_lock(&strand_pool_m);
	sl->next = strand_sleeper_pool; strand_sleeper_pool = sl;
	pthread_mutex_unlock(&strand_pool_m);
}
static void strand_pool_keys_init(void) {
	pthread_key_create(&strand_cv_key, strand_cv_destructor);
	pthread_key_create(&strand_sleeper_key, strand_sleeper_destructor);
}
static CbSleeper *strand_sleeper_alloc(void) {   /* cblock held (cb_publish_locked); pool mutex is a leaf under it */
	pthread_once(&strand_pool_once, strand_pool_keys_init);
	CbSleeper *sl = 0;
	if (strand_pool_on()) {
		pthread_mutex_lock(&strand_pool_m);
		sl = strand_sleeper_pool; if (sl) strand_sleeper_pool = sl->next;
		pthread_mutex_unlock(&strand_pool_m);
	}
	if (!sl) sl = calloc(1, sizeof *sl); else memset(sl, 0, sizeof *sl);
	pthread_setspecific(strand_sleeper_key, sl);   /* pooled (or leaked, pool off) when this host thread exits */
	return sl;
}
/* Senran v15: kernel_cb_sleep (DelayThreadCB) used to publish only through the old
 * Thread.wait_m/wait_cv slot, never into this registry -- and cb_wake broadcasts the
 * registry, falling back to the slot only when no registered sleep matches. So a
 * DelayThreadCB sleeper whose guest thread also had a fiber in a registered CB wait
 * never got its callback wake (it slept to its deadline instead; CRI's server threads
 * DelayThreadCB in a loop). cb_sleep now registers like every other CB wait, via the
 * _locked form because it already holds cblock as its wait mutex. */
static void cb_publish_locked(Thread *t, pthread_mutex_t *m, pthread_cond_t *cv) {   /* cblock held */
	if (m) {
		if (!my_sleeper) my_sleeper = strand_sleeper_alloc();   /* v75: pooled at strand exit */
		my_sleeper->t = t; my_sleeper->m = m; my_sleeper->cv = cv; my_sleeper->fiber = cur_fiber;
		my_sleeper->epoch = __atomic_load_n(&t->epoch, __ATOMIC_ACQUIRE);
		my_sleeper->next = cb_sleepers; cb_sleepers = my_sleeper;
		t->wait_m = m; t->wait_cv = cv;   /* kept for any reader of the old slot */
	} else if (my_sleeper) {
		CbSleeper **pp = &cb_sleepers;
		while (*pp && *pp != my_sleeper) pp = &(*pp)->next;
		if (*pp) *pp = my_sleeper->next;
		if (t && t->wait_cv == my_sleeper->cv) { t->wait_m = 0; t->wait_cv = 0; }   /* Senran v15: no stale fallback slot */
		my_sleeper->t = 0; my_sleeper->m = 0; my_sleeper->cv = 0; my_sleeper->next = 0;
	}
}
static void cb_publish(Thread *t, pthread_mutex_t *m, pthread_cond_t *cv) {   /* o->m held by the caller: cblock is a leaf for the waiter */
	pthread_mutex_lock(&cblock);
	cb_publish_locked(t, m, cv);
	pthread_mutex_unlock(&cblock);
}
static int cb_pending(Thread *t) { return __atomic_load_n(&t->cb_pending, __ATOMIC_ACQUIRE); }
/* a wait's deadline from the guest's *timeout (microseconds; 0 pointer: forever); on return the
 * kernel writes the time left back into *timeout (0 after a timeout), as the PSP's did */
static int deadline(uint32_t timeout_p, struct timespec *ts) {
	if (!timeout_p) return 0;
	uint32_t us = RD32(timeout_p);
	clock_gettime(CLOCK_REALTIME, ts);
	ts->tv_sec += us / 1000000; ts->tv_nsec += (us % 1000000) * 1000;
	if (ts->tv_nsec >= 1000000000) { ts->tv_sec++; ts->tv_nsec -= 1000000000; }
	return 1;
}
static void timeout_left(uint32_t timeout_p, int timed, const struct timespec *ts) {
	if (!timeout_p || !timed) return;
	struct timespec now; clock_gettime(CLOCK_REALTIME, &now);
	int64_t left = (int64_t)(ts->tv_sec - now.tv_sec) * 1000000 + (ts->tv_nsec - now.tv_nsec) / 1000;
	WR32(timeout_p, left > 0 ? (uint32_t)left : 0);
}
static void h_wait_thread_end(Cpu *c) {   /* (uid, *status, *timeout) -> 0, the status through the pointer */
	Thread *t = thread_of(A0);
	if (!t || t == &main_thread) { RET(E_UNKNOWN_THREAD_ID); return; }
	struct timespec ts; int timed = deadline(A2, &ts);
	thread_waits(9, A0);
	Thread *me = cb_thread();   /* WaitThreadEndCB: a notified callback interrupts (kcond is broadcast by the notifier) */
	klock_take();
	if (me) cb_publish(me, &klock, &kcond);
	int b = 0;   /* the slot is given up only if it actually sleeps, and taken back once klock is released */
	while (!t->done && !(me && cb_pending(me)) && !strand_dead()) {
		if (!b) b = sched_block_begin();
		if (timed ? pthread_cond_timedwait(&kcond, &klock, &ts) == ETIMEDOUT : pthread_cond_wait(&kcond, &klock) != 0) break;
	}
	if (me) cb_publish(me, 0, 0);
	int done = t->done;
	klock_give();
	thread_waits(0, 0);
	if (b) sched_block_end();
	if (!done && strand_dead()) { RET(E_DEAD_STRAND); return; }
	if (!done && me && cb_pending(me)) { timeout_left(A2, timed, &ts); RET(E_CB_RETRY); return; }
	if (!done) { if (A2) WR32(A2, 0); RET(E_WAIT_TIMEOUT); return; }
	timeout_left(A2, timed, &ts);
	if (A1) WR32(A1, t->status);
	RET(0);
}
/* _sceKernelWaitSignal / sceKernelSendSignal (SceThreadmgr): the per-thread signal a thread parks
 * on -- the firmware's SceUlt parks its worker threads on this pair (Vita3K SceThreadmgr.cpp
 * _sceKernelWaitSignal -> ThreadState::wait_for_signal, thread.cpp: a signal sent before ends the
 * wait at once and is consumed by it; sceKernelSendSignal(uid) errors on uid 0 or an unknown
 * thread). (unknown, delay, *timeout): the delay is unused on the reference too; no timeout = a
 * wait that only a signal ends. Observed use: libult's worker thunk calls it as (0, 0, 0). */
static unsigned signal_already_sent;
static unsigned signal_log_n;
static unsigned signal_multi_waiter;   /* v23: parks/sends that saw >1 live waiter on one tid (firmware: impossible) */
/* Senran v20: ring of the LAST signal events (v19 logged only the first 200, exhausted at
 * log line 2098, long before the tutorial transition -- so whether the Deploy enqueue ever
 * sent a signal, and to which strand, was unobservable). Recorded for every tid, dumped by
 * the stall watchdog: kind 0=SendSignal, 1=WaitSignal return, 2=WaitSignal park. */
#define SIGNAL_RING 256
static struct { unsigned seq; uint64_t ms; int kind; uint32_t tid, lr, pc, fiber_addr; uintptr_t strand; int waiters; uint32_t result; } signal_ring[SIGNAL_RING];
static unsigned signal_ring_seq;
static pthread_mutex_t signal_ring_m = PTHREAD_MUTEX_INITIALIZER;
static void signal_ring_rec(int kind, uint32_t tid, uintptr_t strand, int waiters, uint32_t result, uint32_t lr) {
	extern __thread uint32_t recomp_last_pc;
	pthread_mutex_lock(&signal_ring_m);
	unsigned s = signal_ring_seq++;
	signal_ring[s % SIGNAL_RING] = (typeof(signal_ring[0])){ s, mono_us() / 1000, kind, tid, lr, recomp_last_pc, cur_fiber ? my_fiber_addr : 0, strand, waiters, result };
	pthread_mutex_unlock(&signal_ring_m);
}
void kernel_signal_ring_dump(void) {
	static typeof(signal_ring) snap; unsigned total;
	pthread_mutex_lock(&signal_ring_m);
	memcpy(snap, signal_ring, sizeof snap); total = signal_ring_seq;
	pthread_mutex_unlock(&signal_ring_m);
	unsigned n = total < SIGNAL_RING ? total : SIGNAL_RING;
	fprintf(stderr, "  stall: signal ring last %u of %u events (already_sent %u multi_waiter %u exec_gate_waits %u nonowner_enters %u)\n", n, total, signal_already_sent, signal_multi_waiter, exec_gate_waits, exec_nonowner_enters);
	for (unsigned i = total - n; i < total; i++) {
		typeof(signal_ring[0]) *e = &snap[i % SIGNAL_RING];
		fprintf(stderr, "  stall: signal #%u t=%llums %s tid %#x strand %p fiber %#x waiters %d result %#x lr %#x pc %#x\n",
		        e->seq, (unsigned long long)e->ms, e->kind == 0 ? "send" : e->kind == 1 ? "wait-ret" : "wait-park",
		        e->tid, (void *)e->strand, e->fiber_addr, e->waiters, e->result, e->lr, e->pc);
	}
}
/* Senran v19: NO rescue/spurious wake, ever. v17 periodic wake and v18 one-shot rescue both
 * returned from WaitSignal without a libult packet for that strand and libult asserted
 * packet != NULL (Queue.h:825) -- v18 log proves the Deploy packet existed and dispatched
 * on the rescue wake, then a later wake without a packet killed it. Firmware invariant:
 * WaitSignal returns 0 only when a signal was directed to THIS strand (or was pending
 * before it waited); a broadcast/CB race rechecks and keeps waiting, never a false
 * WAIT_TIMEOUT on an untimed wait. SendSignal directs its wake to exactly one registered
 * waiter strand of the target tid (fiber strands of one guest tid share the Thread here,
 * unlike libfiber where one kernel thread runs one fiber); pending only when no waiter. */
static uintptr_t signal_strand(void) { return (uintptr_t)pthread_self(); }
/* Senran v22: a registered WaitSignal strand is live only in its own incarnation: same thread
 * epoch, and its fiber (if any) not killed. SendSignal directs to the first LIVE waiter; a dead
 * registration is skipped, never woken with the packet. */
static int signal_waiter_live(Thread *t, int i) {
	return t->signal_waiter[i].epoch == __atomic_load_n(&t->epoch, __ATOMIC_ACQUIRE)
		&& !(t->signal_waiter[i].fiber && fiber_dead(t->signal_waiter[i].fiber));
}
static int signal_first_live(Thread *t) {
	for (int i = 0; i < t->signal_waiters && i < 16; i++) if (signal_waiter_live(t, i)) return i;
	return -1;
}
static int signal_live_waiters(Thread *t) {
	int n = 0;
	for (int i = 0; i < t->signal_waiters && i < 16; i++) if (signal_waiter_live(t, i)) n++;
	return n;
}
static int signal_my_index(Thread *t, uintptr_t me_strand) {   /* v53: v48 match (strand+fiber); v51's epoch/gen registry match is reverted with the lost-wake fix */
	for (int i = 0; i < t->signal_waiters && i < 16; i++)
		if (t->signal_waiter[i].strand == me_strand && t->signal_waiter[i].fiber == cur_fiber) return i;
	return -1;
}
static void h_wait_signal(Cpu *c) {
	/* Senran v20: the firmware SVC is a full barrier; libult's idle registration (a plain
	 * guest store before this call) must be visible to a producer deciding whether to
	 * SendSignal, and the queue state it checked before parking must not be reordered
	 * past the park. Our HLE call was not a barrier. */
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	Thread *t = SELF();
	uintptr_t me_strand = signal_strand();
	struct timespec ts; int timed = deadline(A2, &ts);
	klock_take();
	int got = 0, cb = 0;
	if (strand_dead()) { klock_give(); RET(E_DEAD_STRAND); return; }   /* v22: a killed incarnation consumes nothing */
	/* v23 one pending bool: a pending signal is consumed at entry only when no earlier
	 * live waiter is registered for it (that waiter takes it, packet-safe). */
	if (t->signal_pending && signal_first_live(t) < 0) { t->signal_pending = 0; got = 1; }   /* v53: one pending bool again (v51 count reverted) */
	else {
		thread_waits(4, 0x00010221u);
		Thread *me = cb_thread();
		if (me) cb_publish(me, &klock, &kcond);
		int my_idx = -1;
		if (t->signal_waiters < 16) {
			my_idx = t->signal_waiters;
			t->signal_waiter[my_idx].strand = me_strand;
			t->signal_waiter[my_idx].fiber = cur_fiber;
			t->signal_waiter[my_idx].epoch = __atomic_load_n(&t->epoch, __ATOMIC_ACQUIRE);
			t->signal_waiter[my_idx].signalled = 0;
		}
		t->signal_waiters++;
		if (signal_live_waiters(t) > 1) {
			signal_multi_waiter++;
			if (signal_multi_waiter <= 16)
				fprintf(stderr, "    signal: multi-waiter tid %#x waiters %d (firmware has one strand)\\n", t->uid, t->signal_waiters);
		}
		signal_ring_rec(2, t->uid, me_strand, t->signal_waiters, 0, c->r[14]);
		int b = 0, timed_out = 0;
		while (!timed_out && !(me && cb_pending(me)) && !strand_dead()) {
			my_idx = signal_my_index(t, me_strand);
			if (my_idx >= 0 && t->signal_waiter[my_idx].signalled) { got = 1; break; }
			if (t->signal_pending) { int fl = signal_first_live(t); if (fl >= 0 && fl == my_idx) { t->signal_pending = 0; got = 1; break; } }
			if (!b) b = sched_block_begin();
			if (timed) { if (pthread_cond_timedwait(&kcond, &klock, &ts) == ETIMEDOUT) timed_out = 1; }
			else pthread_cond_wait(&kcond, &klock);
		}
		/* a wake that arrived as we timed out / CB-woke is ours: take it rather than
		 * strand the packet it announced */
		my_idx = signal_my_index(t, me_strand);
		if (!got && !strand_dead() && my_idx >= 0 && t->signal_waiter[my_idx].signalled) got = 1;
		/* v22/v23: killed while signalled: do not consume it. The signal returns to the
		 * one pending bool (next live waiter or next wait takes it), packet-safe. */
		if (strand_dead() && my_idx >= 0 && t->signal_waiter[my_idx].signalled) {
			t->signal_waiter[my_idx].signalled = 0;
			t->signal_pending = 1;   /* v53: back to the one pending bool (v51 unconditional count reverted) */
			pthread_cond_broadcast(&kcond);
		}
		if (me) cb_publish(me, 0, 0);
		my_idx = signal_my_index(t, me_strand);
		if (my_idx >= 0) {   /* FIFO removal: shift, never a hole at [0] */
			for (int j = my_idx + 1; j < t->signal_waiters && j < 16; j++) t->signal_waiter[j - 1] = t->signal_waiter[j];
			if (t->signal_waiters <= 16 && t->signal_waiters > 0) memset(&t->signal_waiter[t->signal_waiters - 1], 0, sizeof t->signal_waiter[0]);
		}
		if (t->signal_waiters > 0) t->signal_waiters--;   /* v53: v48 unconditional decrement (v51 not-found guard reverted) */
		if (t->signal_pending) pthread_cond_broadcast(&kcond);   /* the next live waiter takes it */
		cb = !got && !strand_dead() && me && cb_pending(me);
		klock_give();
		thread_waits(0, 0);
		if (b) sched_block_end();
		signal_ring_rec(1, t->uid, me_strand, t->signal_waiters, got ? 0 : cb ? E_CB_RETRY : E_WAIT_TIMEOUT, c->r[14]);
		if (!strcmp(t->name, "CThread") && signal_log_n++ < 200)
			fprintf(stderr, "    signal: WaitSignal tid %#x strand %p -> %s\n", t->uid, (void *)me_strand, got ? "signal" : cb ? "cb-retry" : "timeout");
		if (strand_dead() && !got) { RET(E_DEAD_STRAND); return; }
		if (cb) { timeout_left(A2, timed, &ts); RET(E_CB_RETRY); return; }
		if (!got) { if (A2) WR32(A2, 0); RET(E_WAIT_TIMEOUT); return; }
		timeout_left(A2, timed, &ts);
		RET(0); return;
	}
	signal_ring_rec(1, t->uid, me_strand, t->signal_waiters, 3, c->r[14]);   /* result 3: pending consumed at entry */
	klock_give();
	timeout_left(A2, timed, &ts);
	RET(0);
}
static void h_send_signal(Cpu *c) {   /* (target thread uid) */
	__atomic_thread_fence(__ATOMIC_SEQ_CST);   /* Senran v20: SVC barrier (see h_wait_signal) */
	if (!A0) { RET(E_ILLEGAL_THREAD_ID); return; }
	Thread *t = thread_of(A0);
	if (!t) { RET(E_UNKNOWN_THREAD_ID); return; }
	klock_take();
	uint32_t r = 0;
	/* Senran v23, Vita3K ThreadState::send_signal semantics in our multi-strand host:
	 * exactly one registered live waiter that has not been signalled yet is woken and
	 * the signal is not kept (pending stays 0); with no such waiter, a send while the
	 * one pending bool is set is ALREADY_SENT, otherwise pending is set for the next
	 * wait. So a second send during a wake-in-flight sets pending (the woken thread is
	 * no longer waiting on the firmware), and a third is ALREADY_SENT. Dead registered
	 * strands are skipped, never woken with the packet. */
	int target = -1;
	for (int i = 0; i < t->signal_waiters && i < 16; i++)
		if (signal_waiter_live(t, i) && !t->signal_waiter[i].signalled) { target = i; break; }
	if (signal_live_waiters(t) > 1) signal_multi_waiter++;
	if (target >= 0) { t->signal_waiter[target].signalled = 1; pthread_cond_broadcast(&kcond); }
	else if (t->signal_pending) { signal_already_sent++; r = E_ALREADY_SENT; }
	else t->signal_pending = 1;
	if (!strcmp(t->name, "CThread") && signal_log_n++ < 200)
		fprintf(stderr, "    signal: SendSignal tid %#x waiters %d -> %s\n", t->uid, t->signal_waiters, r ? "ALREADY_SENT" : target >= 0 ? "wake-waiter" : "pending");
	signal_ring_rec(0, t->uid, signal_strand(), t->signal_waiters, r ? r : target >= 0 ? 1 : 2, c->r[14]);   /* result: 1 wake, 2 pending, else error */
	klock_give();
	RET(r);
}
static void h_thread_exit_status(Cpu *c) {
	Thread *t = thread_of(A0);
	if (!t) { RET(E_UNKNOWN_THREAD_ID); return; }
	if (t->started && !t->done) { RET(E_NOT_DORMANT); return; }
	if (A1) WR32(A1, t->status);
	RET(0);
}
static void h_delay(Cpu *c) {
	uint32_t us = A0 ? A0 : 1;
	struct timespec ts = { us / 1000000, (us % 1000000) * 1000 };
	thread_waits(2, 0);
	int b = sched_block_begin();
	const uint64_t ws_t0 = waitstats_on() ? waitstats_now() : 0;
	if (ws_t0) waitstats_begin(ws_t0);
	while (nanosleep(&ts, &ts) && errno == EINTR) ;
	if (ws_t0) waitstats_sleep(ws_t0);
	thread_waits(0, 0);
	if (b) sched_block_end();
	guest_time_slept(us);
	RET(0);
}
/* (uid, *SceKernelThreadInfo): the 0x80-byte structure (vitasdk psp2common/kernel/threadmgr.h);
 * the size field must say so. Stubbed, the game read whatever was on its stack. */
static void h_thread_info(Cpu *c) {
	Thread *t = thread_of(A0);
	if (!t) { RET(E_UNKNOWN_THREAD_ID); return; }
	if (!A1) { RET(E_ILLEGAL_ADDR); return; }
	if (RD32(A1) != 0x80) { RET(E_INVALID_ARGUMENT_SIZE); return; }
	uint32_t p = A1;
	memset(G(p + 4), 0, 0x7c);
	WR32(p + 4, PROCESS_ID);
	memcpy(G(p + 8), t->name, 32);
	WR32(p + 0x28, t->attr);
	uint32_t status = t == SELF() ? 1 : (!t->started || t->done) ? 16 : t->wait_type ? 8 : 2;   /* RUNNING, DORMANT, WAITING, READY */
	WR32(p + 0x2c, status);
	{	/* a thread polling another's state in a loop is waiting for it to change (Killzone's job hand-off spins on a worker
		 * being WAITING): past a million polls of one thread, which one, as what, from where -- once per pair */
		static __thread uint32_t last_uid, polls; static __thread int said;
		if (A0 != last_uid) { last_uid = A0; polls = 0; }
		if (++polls == 1000000 && said++ < 4)
			fprintf(stderr, "    kernel: thread '%s' polled thread '%s' (uid %#x) %u times from %#x: status %u, wait type %u, wait id %#x\n",
			        SELF() ? SELF()->name : "?", t->name, A0, polls, c->r[14], status, t->wait_type, t->wait_id);
	}
	WR32(p + 0x30, t->entry);
	WR32(p + 0x34, t->stack); WR32(p + 0x38, t->stack_size);
	WR32(p + 0x3c, t->init_prio); WR32(p + 0x40, t->prio);
	WR32(p + 0x44, t->affinity); WR32(p + 0x48, t->affinity ? t->affinity : 0x70000);   /* SCE_KERNEL_CPU_MASK_USER_ALL */
	WR32(p + 0x4c, 0); WR32(p + 0x50, 0);                      /* current / last CPU */
	WR32(p + 0x54, t->wait_type); WR32(p + 0x58, t->wait_id);
	WR32(p + 0x5c, t->done ? t->status : 0);
	WR64(p + 0x60, guest_time_us());                           /* runClocks: no accounting; a time */
	RET(0);
}
static void h_thread_current_priority(Cpu *c) { RET(cur_prio()); }
static void h_change_priority(Cpu *c) {   /* (uid, priority): the scheduler (RECOMP_SCHED=vita) applies it at once; without it, kept for the queries */
	Thread *t = thread_of(A0);
	if (!t) { RET(E_UNKNOWN_THREAD_ID); return; }
	RET(0);
	sched_set_prio(t, priority_of(A1));   /* last: it may hand the caller's slot over */
}
static void h_thread_affinity(Cpu *c) { Thread *t = thread_of(A0); if (!t) { RET(E_UNKNOWN_THREAD_ID); return; } RET(t->affinity ? t->affinity : 0x70000); }
static void h_change_affinity(Cpu *c) { Thread *t = thread_of(A0); if (!t) { RET(E_UNKNOWN_THREAD_ID); return; } RET(0); sched_set_affinity(t, A1); }   /* the scheduler applies it (RECOMP_SCHED=vita) */
static void h_zero_ok(Cpu *c) { RET(0); }   /* ChangeThreadVfpException, CloseSema/CloseMutex: nothing to apply */
static void h_exit_process(Cpu *c) { fprintf(stderr, "process exited (sceKernelExitProcess %#x)\n", A0); fflush(stderr); exit(0); }
static void h_abort_handler(Cpu *c) {   /* libc's abort() ends here; a stub that returned let the program run on past its own abort */
	fprintf(stderr, "abort (sceKernelCallAbortHandler from lr %#x); last formatted string: %s\n", c->r[14], hle_last_format);
	ev_log("fail", "abort handler (lr %#x)", c->r[14]);
	fflush(stderr); exit(1);
}

/* ---- sync objects */
enum { SEMA = 1, MUTEX, LWMUTEX, LWCOND, EVF, KCOND, SEVENT, RWLOCK, MSGPIPE, CALLBACK, TIMER };
/* a thread blocked on an object: what it waits for and the condition variable it sleeps on (one
 * per host thread: a thread waits on one object at a time, and a pthread condition may serve
 * different mutexes over time), so a wake is one signal to one thread */
typedef struct Waiter {
	uint32_t tid; int prio;
	Thread *thread; struct Fiber *fiber; uint64_t epoch;   /* Senran v22 incarnation identity: grants skip a waiter whose fiber was killed or whose thread epoch moved (restart/exit) */
	int need;                       /* semaphore: the count wanted; mutex: the lock count to take */
	uint32_t bits, mode, out, udata;/* event flag / simple event: the pattern wanted, the wait mode, where the result pattern and user data go */
	int woken; uint32_t result;   /* v53: no granted flag -- v51 grant-undo reverted, a granted zombie consumes its grant as in v48 */
	uint64_t wake_ns;               /* when wake() signalled it (RECOMP_WAIT_STATS: the hand-off's latency) */
	char diag_producer[32]; uint32_t diag_producer_tid; /* queue census: who released this wait */
	pthread_cond_t *cv;
	struct Waiter *next, *prev;
} Waiter;
typedef struct Obj {
	int kind;
	uint32_t uid, work, attr;       /* lightweight objects are found by their guest work area; attr bit 0x2000: waiters queued by priority */
	pthread_mutex_t m;
	int count, max, init, recursive;/* semaphore: count/maximum/initial; mutex: lock count, recursive */
	uint32_t owner;                 /* a mutex's owner (thread uid) */
	uint32_t lwmutex;               /* a lightweight condition's mutex (work address) */
	uint32_t mutex_uid;             /* a (kernel) condition's mutex */
	uint32_t bits;                  /* an event flag's or simple event's pattern */
	uint64_t udata;                 /* a simple event's user data (the last SetEvent's) */
	uint64_t t_start, t_stop; int t_running;   /* a timer: the CLOCK_MONOTONIC start, the stop stamp, and whether it runs */
	uint32_t m_held;            /* the tid whose handler currently holds o->m (the stall dump's deadlock chain) */
	int deleted;
	int evfdbg;                 /* Senran v24: RECOMP_EVFDBG tracks this event flag */
	Waiter *head, *tail; int nwait;
	char name[32];
	struct { uint32_t tid; int n; } *readers; int nreaders, readers_cap;   /* a reader-writer lock's readers and their counts (owner/count: the writer) */
	uint8_t *ring; int cap, used, rpos;   /* a message pipe's bytes: a ring of the created size */
	uint32_t func, common, notify_arg, notifier; int ncount;   /* a callback: its function and common argument; the notifications not yet delivered */
	struct Obj *cb_next;            /* Senran v11: next callback of the same owner thread (Thread.cb_head; callbacks only) */
	int refs;                       /* Senran v47: host references (by_uid/by_work/new_obj acquire, obj_put releases); a deleted
	                                 * recyclable object is reused only at refs==0, so no waiter/handler can touch a new incarnation */
	int in_free;                    /* v47: on the recycle free list (klock) -- guards a stale reader's put from pushing twice */
	uint32_t slot;                  /* v47: its index in obj_pages (cleared when it joins the free list) */
	struct Obj *free_next;          /* v47: recycle free list link */
} Obj;
static __thread pthread_cond_t *my_cv;
static pthread_cond_t *wait_cv(void) {   /* v75: from the strand pool when one is free (see CbSleeper above) */
	if (!my_cv) {
		pthread_once(&strand_pool_once, strand_pool_keys_init);
		if (strand_pool_on()) {
			pthread_mutex_lock(&strand_pool_m);
			my_cv = strand_cv_pool; if (my_cv) strand_cv_pool = *(pthread_cond_t **)my_cv;
			pthread_mutex_unlock(&strand_pool_m);
		}
		if (!my_cv) my_cv = malloc(sizeof *my_cv);
		pthread_cond_init(my_cv, 0);   /* fresh or pooled: no waiter survives the previous owner */
		pthread_setspecific(strand_cv_key, my_cv);
	}
	return my_cv;
}
/* objects: pages of pointers (an object's address never moves, readers need no lock; a deleted
 * object stays allocated, so a stale uid or pointer is an error rather than a crash), and the
 * lightweight ones also indexed by their guest work area */
#define OBJ_PAGE 1024
/* the page directory spans the whole uid space (0x40020001 + 2 * index stays below 0x80000000): uids are never reused, and
 * a game that creates and deletes lightweight mutexes all the time passed the old 1024 pages (1,048,576 objects) after
 * about an hour of play -- the index past the directory then read the static after it as a page pointer and stored
 * through it (a crash at host address 0x1) */
#define OBJ_DIR (1 << 19)
static Obj **obj_pages[OBJ_DIR];
static int nobjs;
int kernel_obj_count(void) { return __atomic_load_n(&nobjs, __ATOMIC_RELAXED); }   /* objects ever made (uids are never reused; the mem log watches the slope) */
/* Senran v47 (RAM): Nelliel's v46 session made 617,282 kernel objects in ~586 s of play
 * (~35/frame, the CreateEventFlag job churn first seen in v10) and RSS grew 750 -> 2,617 MB
 * while textures (+214 MB), targets/views/depths (+8), heap_top (flat at +406 MB after load)
 * and the pipeline cache (flat) accounted for ~250 MB of it. The rest was the never-freed
 * Obj structs themselves: 248 B each is only ~153 MB dense, but one calloc per object from
 * ~70 host threads, interleaved with transient Vulkan/driver allocations, cost 1.6-3.3 KB of
 * RSS per object in allocator fragmentation/page pinning. Two fixes, semantics unchanged
 * (uids stay monotonic and are never reused; a deleted uid still resolves to nothing):
 *  (a) Objs come from dense slabs (2,048 at a time), never individual callocs, so even an
 *      object the game abandons without deleting costs its 248 B, not kilobytes;
 *  (b) a deleted object of a recyclable kind is reused for a later creation once its host
 *      refcount reaches zero. by_uid/by_work/new_obj acquire a reference, every caller
 *      obj_put()s it; a waiter queued in wait_on therefore pins its object until its handler
 *      returns, and the mutex is never destroyed/reinitialised across incarnations (a stale
 *      cb_wake may still lock &o->m: it then merely broadcasts a condition of the new
 *      incarnation, whose waiters re-check their wake state). CALLBACK (the owner's cb list
 *      holds it unrefcounted), MSGPIPE (ring) and RWLOCK (readers) are slab-only, never
 *      recycled. RECOMP_OBJ_RECYCLE=0 keeps the slabs but never reuses a deleted object. */
static int obj_recycle_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_OBJ_RECYCLE"); v = !e || *e != '0'; } return v; }
static int obj_recyclable(int kind) { return kind != CALLBACK && kind != MSGPIPE && kind != RWLOCK; }
static uint64_t obj_created[16], obj_deleted_n, obj_recycled_n;
static int obj_live_n, obj_free_n, obj_slab_n;
static Obj *obj_free_list;
static Obj *obj_slab; static int obj_slab_left;
#define OBJ_SLAB 2048
static Obj *obj_at(uint32_t i) { Obj **p = i / OBJ_PAGE < OBJ_DIR ? __atomic_load_n(&obj_pages[i / OBJ_PAGE], __ATOMIC_ACQUIRE) : 0; return p ? __atomic_load_n(&p[i % OBJ_PAGE], __ATOMIC_ACQUIRE) : 0; }
/* release a reference from by_uid/by_work/new_obj (NULL and non-recyclable kinds are no-ops
 * beyond the count): the last put of a deleted recyclable object parks it on the free list
 * and clears its uid slot, so the old uid stops resolving before any reuse. */
static void obj_put(Obj *o) {
	if (!o) return;
	if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL) != 0) return;
	if (!o->deleted || !obj_recyclable(o->kind) || !obj_recycle_on() || o->readers || o->ring) return;
	klock_take();
	if (!o->in_free && __atomic_load_n(&o->refs, __ATOMIC_ACQUIRE) == 0 && o->deleted) {
		o->in_free = 1; o->free_next = obj_free_list; obj_free_list = o; obj_free_n++;
		Obj **pg = obj_pages[o->slot / OBJ_PAGE];
		if (pg && pg[o->slot % OBJ_PAGE] == o) __atomic_store_n(&pg[o->slot % OBJ_PAGE], (Obj *)0, __ATOMIC_RELEASE);
	}
	klock_give();
}
static void obj_reset(Obj *o, int kind, uint32_t name, uint32_t attr) {   /* a fresh or recycled incarnation; o->m and o->refs survive */
	o->kind = kind; o->work = 0; o->attr = attr;
	o->count = o->max = o->init = o->recursive = 0;
	o->owner = o->lwmutex = o->mutex_uid = o->bits = 0;
	o->udata = 0; o->t_start = o->t_stop = 0; o->t_running = 0;
	o->m_held = 0; o->deleted = 0; o->evfdbg = 0;
	o->head = o->tail = 0; o->nwait = 0;
	o->readers = 0; o->nreaders = o->readers_cap = 0;
	o->ring = 0; o->cap = o->used = o->rpos = 0;
	o->func = o->common = o->notify_arg = o->notifier = 0; o->ncount = 0;
	o->cb_next = 0; o->free_next = 0;
	snprintf(o->name, sizeof o->name, "%s", name ? (char *)G(name) : "");
}
static int cb_created, cb_linked;   /* Senran v11: CALLBACK objects made vs linked into an owner's list (run_callbacks' fallback check) */
static Obj *new_obj(int kind, uint32_t name, uint32_t attr) {   /* returns with one reference held (obj_put it) */
	klock_take();
	if (nobjs >= 0x1ffeffff) { fprintf(stderr, "kernel: object uids used up (%d objects made): stopping\n", nobjs); abort(); }   /* (fails loudly: ~600 hours of the fastest creator seen) */
	Obj *o = 0;
	if (obj_recyclable(kind) && obj_free_list) { o = obj_free_list; obj_free_list = o->free_next; o->in_free = 0; obj_free_n--; obj_recycled_n++; }
	else {
		if (!obj_slab_left) { obj_slab = calloc(OBJ_SLAB, sizeof *obj_slab); obj_slab_left = OBJ_SLAB; obj_slab_n++; }
		o = &obj_slab[--obj_slab_left];
		pthread_mutex_init(&o->m, 0);
	}
	__atomic_add_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);   /* the creator's reference (a stale reader of the old incarnation may hold one too; its put nets out) */
	obj_reset(o, kind, name, attr);
	o->uid = 0x40020001 + 2 * nobjs;
	o->slot = (uint32_t)nobjs;
	if (!obj_pages[nobjs / OBJ_PAGE]) __atomic_store_n(&obj_pages[nobjs / OBJ_PAGE], calloc(OBJ_PAGE, sizeof(Obj *)), __ATOMIC_RELEASE);
	__atomic_store_n(&obj_pages[nobjs / OBJ_PAGE][nobjs % OBJ_PAGE], o, __ATOMIC_RELEASE);
	__atomic_store_n(&nobjs, nobjs + 1, __ATOMIC_RELEASE);   /* by_uid loads it atomically, lock-free */
	obj_created[kind & 15]++; __atomic_add_fetch(&obj_live_n, 1, __ATOMIC_RELAXED);   /* obj_delete decrements atomically outside klock */
	if (kind == CALLBACK) __atomic_add_fetch(&cb_created, 1, __ATOMIC_RELAXED);
	klock_give();
	return o;
}
static Obj *by_uid(uint32_t uid, int kind) {   /* one reference held on success (obj_put it) */
	uint32_t i = (uid - 0x40020001) / 2;
	Obj *o = (uid & 1) && i < (uint32_t)__atomic_load_n(&nobjs, __ATOMIC_ACQUIRE) ? obj_at(i) : 0;
	if (!o) return 0;
	__atomic_add_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
	/* the slot may have been cleared and the struct recycled between the load and the
	 * increment: only the exact live incarnation asked for may be handed out (uids are
	 * monotonic, so a recycled struct never matches the old uid) */
	if (o->uid != uid || o->kind != kind || o->deleted || obj_at(i) != o) { obj_put(o); return 0; }
	return o;
}
typedef struct WorkNode { Obj *o; struct WorkNode *next; } WorkNode;
static WorkNode *by_work_hash[1 << 16];
static WorkNode *work_free_list;   /* v47: unlinked nodes are reused, not freed (same fragmentation argument, 16 B at a time) */
/* vc202 queue audit: every LwMutex/Ult/LwCond operation resolved its work
 * area through the one global klock (vc202 G85: 1.57M LwMutex lock/unlock
 * + Ult/LwCond lookups in one session, all bouncing that mutex between
 * the 2 big cores and the little set the guest job threads sit on).
 * A per-host-thread cache skips klock+hash walk on a hit. Safety:
 * the entry holds a reference (the Obj can never be recycled under it),
 * and a generation bumped by every new_obj_at/unlink_work invalidates
 * entries, so a work area re-created (newest-first semantics) or
 * deleted is never served stale; a delete that skips unlink (Ult
 * destroy) is caught by the deleted check, and the generation is
 * re-read after validation so a create that completed meanwhile turns
 * the hit into a slow-path lookup. RECOMP_BYWORK_CACHE=0: old path.
 * vc203: battle still missed 341/frame against 593 hits/frame -- the
 * 4-entry direct-mapped slot ((work>>2)^kind)&3 thrashes when CRI's
 * ~316 lock pairs/frame cycle through more than 4 work areas, and one
 * global generation meant any kind's create/delete invalidated every
 * entry. Now 32 entries with a splitmix slot hash and a generation per
 * kind (a LwCond churn no longer evicts LwMutex entries). Hit/miss
 * counters are Diagnostik-only: they were two global atomic RMWs on one
 * cacheline per lookup (~934/frame) paid even in production. Bounded
 * leak: <=32 pinned Objs per host thread ever created. */
static uint32_t by_work_gen[16];   /* per kind (kinds are 1..11) */
static uint64_t by_work_hits, by_work_misses;
static int by_work_cache_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_BYWORK_CACHE"); v = !(e && *e == '0'); } return v; }
static uint32_t *by_work_gen_of(int kind) { return &by_work_gen[kind >= 0 && kind < 16 ? kind : 0]; }
typedef struct { uint32_t work, gen; int kind; Obj *o; } ByWorkEntry;   /* o: one reference held */
#define BY_WORK_CACHE_N 32
static __thread ByWorkEntry by_work_cache[BY_WORK_CACHE_N];
static unsigned by_work_slot(uint32_t work, int kind) {
	uint64_t x = ((uint64_t)work << 8) ^ (uint64_t)(uint32_t)kind;
	x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ull; x ^= x >> 27; x *= 0x94d049bb133111ebull; x ^= x >> 31;
	return (unsigned)x & (BY_WORK_CACHE_N - 1);
}
static Obj *by_work(uint32_t work, int kind) {   /* one reference held on success (obj_put it) */
	uint32_t *genp = by_work_gen_of(kind);
	if (by_work_cache_on()) {
		ByWorkEntry *e = &by_work_cache[by_work_slot(work, kind)];
		uint32_t gen = __atomic_load_n(genp, __ATOMIC_ACQUIRE);
		Obj *o = e->o;
		if (o && e->work == work && e->kind == kind && e->gen == gen
		    && o->work == work && o->kind == kind && !__atomic_load_n(&o->deleted, __ATOMIC_ACQUIRE)
		    && __atomic_load_n(genp, __ATOMIC_ACQUIRE) == gen) {
			__atomic_add_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
			if (waitstats_on()) __atomic_add_fetch(&by_work_hits, 1, __ATOMIC_RELAXED);
			return o;
		}
	}
	klock_take();
	Obj *r = 0;
	for (WorkNode *n = by_work_hash[(work >> 2) & 0xffff]; n; n = n->next) if (n->o->work == work && n->o->kind == kind && !n->o->deleted) { r = n->o; break; }
	if (r) __atomic_add_fetch(&r->refs, 1, __ATOMIC_ACQ_REL);
	uint32_t gen = __atomic_load_n(genp, __ATOMIC_RELAXED);
	klock_give();
	if (by_work_cache_on()) {
		if (waitstats_on()) __atomic_add_fetch(&by_work_misses, 1, __ATOMIC_RELAXED);
		ByWorkEntry *e = &by_work_cache[by_work_slot(work, kind)];
		Obj *old = e->o;
		if (r) __atomic_add_fetch(&r->refs, 1, __ATOMIC_ACQ_REL);   /* the cache's own reference */
		e->work = work; e->kind = kind; e->gen = gen; e->o = r;
		if (old) obj_put(old);
	}
	return r;
}
void kernel_by_work_stats(uint64_t *hits, uint64_t *misses) { *hits = __atomic_load_n(&by_work_hits, __ATOMIC_RELAXED); *misses = __atomic_load_n(&by_work_misses, __ATOMIC_RELAXED); }
static Obj *new_obj_at(int kind, uint32_t name, uint32_t attr, uint32_t work) {   /* a lightweight object, found by its work area (newest first: a work area can be reused) */
	Obj *o = new_obj(kind, name, attr);
	o->work = work;
	klock_take();
	WorkNode *n = work_free_list;
	if (n) work_free_list = n->next; else n = malloc(sizeof *n);
	n->o = o; n->next = by_work_hash[(work >> 2) & 0xffff]; by_work_hash[(work >> 2) & 0xffff] = n;
	__atomic_add_fetch(by_work_gen_of(kind), 1, __ATOMIC_ACQ_REL);   /* invalidate this kind's by_work caches (newest-first) */
	klock_give();
	return o;
}
static void unlink_work(Obj *o) {
	klock_take();
	for (WorkNode **pp = &by_work_hash[(o->work >> 2) & 0xffff]; *pp; pp = &(*pp)->next) if ((*pp)->o == o) { WorkNode *n = *pp; *pp = n->next; n->next = work_free_list; work_free_list = n; break; }
	__atomic_add_fetch(by_work_gen_of(o->kind), 1, __ATOMIC_ACQ_REL);   /* invalidate this kind's by_work caches */
	klock_give();
}
/* v47 mem-log counters: live (created, not deleted), deleted/recycled totals, free-list and
 * slab sizes, and creations per kind -- so the next session separates "game deletes, we
 * recycle" from "game abandons live objects" and names the churning kind. */
void kernel_obj_stats(int *live, uint64_t *deleted, uint64_t *recycled, int *free_n, int *slabs, uint64_t *created_by_kind) {
	*live = __atomic_load_n(&obj_live_n, __ATOMIC_RELAXED);
	*deleted = __atomic_load_n(&obj_deleted_n, __ATOMIC_RELAXED);
	*recycled = __atomic_load_n(&obj_recycled_n, __ATOMIC_RELAXED);
	*free_n = __atomic_load_n(&obj_free_n, __ATOMIC_RELAXED);
	*slabs = __atomic_load_n(&obj_slab_n, __ATOMIC_RELAXED);
	for (int i = 0; i < 16; i++) created_by_kind[i] = __atomic_load_n(&obj_created[i], __ATOMIC_RELAXED);
}
/* the wait queue (o->m held): FIFO, or by priority when the object was created with
 * SCE_KERNEL_ATTR_THREAD_PRIO (a higher-priority -- lower-numbered -- thread goes before the first lower one) */
static void enqueue(Obj *o, Waiter *w) {
	w->woken = 0; w->next = w->prev = 0;
	Waiter *at = 0;
	if (o->attr & 0x2000) for (Waiter *x = o->head; x; x = x->next) if (x->prio > w->prio) { at = x; break; }
	if (at) { w->next = at; w->prev = at->prev; if (at->prev) at->prev->next = w; else o->head = w; at->prev = w; }
	else { w->prev = o->tail; if (o->tail) o->tail->next = w; else o->head = w; o->tail = w; }
	o->nwait++;
}
static void dequeue(Obj *o, Waiter *w) {
	if (w->prev) w->prev->next = w->next; else o->head = w->next;
	if (w->next) w->next->prev = w->prev; else o->tail = w->prev;
	w->next = w->prev = 0; o->nwait--;
}
static void wake(Obj *o, Waiter *w, uint32_t result) { dequeue(o, w); w->result = result; if (waitstats_on()) { w->wake_ns = waitstats_now(); diag_strand_label(w->diag_producer, sizeof w->diag_producer); w->diag_producer_tid = cur_tid; } __atomic_store_n(&w->woken, 1, __ATOMIC_RELEASE); pthread_cond_signal(w->cv); }
/* Senran v22: is this queued waiter still its incarnation's live strand? A killed clone/zombie
 * (fiber re-init/clone/finalize over it, thread restart) stays queued until a grant, a delete or
 * its timeout reaches it; every grant path prunes dead waiters FIRST, waking them with the
 * private E_DEAD_STRAND so they exit without consuming count/bits/ownership/bytes. */
static int waiter_live(Waiter *w) {
	if (w->fiber && fiber_dead(w->fiber)) return 0;
	if (w->thread && w->epoch != __atomic_load_n(&w->thread->epoch, __ATOMIC_ACQUIRE)) return 0;
	return 1;
}
static void prune_dead(Obj *o) {   /* o->m held */
	for (Waiter *w = o->head, *n; w; w = n) { n = w->next; if (!waiter_live(w)) wake(o, w, E_DEAD_STRAND); }
}
/* RECOMP_WAIT_SPIN_US=n: a wait spins up to n us for its wake before it sleeps (o->m let go meanwhile). A job system's
 * hand-offs come within microseconds; a sleep and a wake cost more than that under load (RECOMP_WAIT_STATS: 8-13 us on
 * average on Windows in Killzone's level, up to 140 us). Off by default (an experiment) */
static int wait_spin_us(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_WAIT_SPIN_US"); v = e && *e ? atoi(e) : 0; if (v < 0) v = 0; } return v; }
static inline void cpu_relax(void) {
#if defined(__x86_64__) || defined(__i386__)
	__builtin_ia32_pause();
#elif defined(__aarch64__)
	__asm__ __volatile__("yield");
#endif
}
static uint64_t spin_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
/* block as w on o (o->m held) until woken (-> the waker's result), the deadline (WAIT_TIMEOUT,
 * *timeout = 0) or the object's deletion (the kind's WAIT_DELETE code) */
static uint32_t wait_on(Obj *o, Waiter *w, uint32_t timeout_p, uint32_t edelete, uint32_t wait_type) {
	struct timespec ts; int timed = deadline(timeout_p, &ts);
	const uint64_t ws_t0 = waitstats_on() ? waitstats_now() : 0;
	if (ws_t0) waitstats_begin(ws_t0);
	w->tid = cur_tid; w->prio = cur_prio(); w->cv = wait_cv(); w->diag_producer[0] = 0; w->diag_producer_tid = 0;
	w->thread = SELF(); w->fiber = cur_fiber; w->epoch = __atomic_load_n(&w->thread->epoch, __ATOMIC_ACQUIRE);
	if (strand_dead()) return E_DEAD_STRAND;   /* v22: never queue a killed incarnation */
	enqueue(o, w);
	thread_waits(wait_type, o->uid);
	Thread *t = cb_thread();
	if (t) cb_publish(t, &o->m, w->cv);
	int b = 0;
	if (wait_spin_us() && !w->woken && !o->deleted && waiter_live(w) && !(t && cb_pending(t))) {   /* (the spin: o->m let go, the wake seen without a sleep) */
		pthread_mutex_unlock(&o->m);
		const uint64_t until = spin_now_ns() + (uint64_t)wait_spin_us() * 1000;
		for (int k = 0; !__atomic_load_n(&w->woken, __ATOMIC_ACQUIRE) && !__atomic_load_n(&o->deleted, __ATOMIC_RELAXED); k++) { cpu_relax(); if ((k & 15) == 15 && spin_now_ns() >= until) break; }
		pthread_mutex_lock(&o->m);
	}
	while (!w->woken && !o->deleted && waiter_live(w) && !(t && cb_pending(t))) {
		if (!b) b = sched_block_begin();   /* the slot goes before the first sleep (o->m held: giving it up never waits) */
		if (!timed) pthread_cond_wait(w->cv, &o->m);
		else if (pthread_cond_timedwait(w->cv, &o->m, &ts) == ETIMEDOUT) break;
	}
	if (t) cb_publish(t, 0, 0);
	thread_waits(0, 0);
	if (ws_t0) {
		const char *prod = w->woken && w->diag_producer[0] ? w->diag_producer
			: o->deleted ? "(delete)" : (t && cb_pending(t)) ? "(callback)" : !waiter_live(w) ? "(dead-strand)" : "(timeout)";
		char waiter_label[48]; diag_strand_label(waiter_label, sizeof waiter_label);
		waitstats_queue_edge(waiter_label, prod, w->diag_producer_tid, o->kind, o->name,
		                     o->uid, o->work, w->bits, w->mode, w->need, waitstats_now() - ws_t0);
		waitstats_wait(ws_t0, w->woken ? w->wake_ns : 0);
	}
	if (b) {   /* a slot again, without o->m: a slot holder may need o->m meanwhile (the wake, the result, a deletion are all re-read under it below) */
		pthread_mutex_unlock(&o->m);
		sched_block_end();
		pthread_mutex_lock(&o->m);
	}
	if (w->woken) { timeout_left(timeout_p, timed, &ts); return w->result; }   /* a wake that raced the timeout counts as a wake; v53: even if killed after the grant (v48 -- v51 E_DEAD_STRAND+undo reverted) */
	dequeue(o, w);
	if (!waiter_live(w)) return E_DEAD_STRAND;   /* v22: killed while queued; consume nothing */
	if (o->deleted) return edelete;
	if (t && cb_pending(t)) { timeout_left(timeout_p, timed, &ts); return E_CB_RETRY; }   /* *timeout now holds what is left for the retry */
	if (timeout_p) WR32(timeout_p, 0);
	return E_WAIT_TIMEOUT;
}
/* delete: every waiter returns WAIT_DELETE; the uid and work area stop resolving */
static void obj_delete(Obj *o) {
	pthread_mutex_lock(&o->m);
	if (!o->deleted) { __atomic_add_fetch(&obj_deleted_n, 1, __ATOMIC_RELAXED); __atomic_sub_fetch(&obj_live_n, 1, __ATOMIC_RELAXED); }
	o->deleted = 1;
	for (Waiter *w = o->head; w; w = w->next) pthread_cond_signal(w->cv);
	pthread_mutex_unlock(&o->m);
	if (o->work) unlink_work(o);
}
static void h_delete_uid(Cpu *c, int kind, uint32_t eunknown) { Obj *o = by_uid(A0, kind); if (!o) { RET(eunknown); return; } obj_delete(o); obj_put(o); RET(0); }
static void h_delete_work(Cpu *c, int kind, uint32_t eunknown) { Obj *o = by_work(A0, kind); if (!o) { RET(eunknown); return; } obj_delete(o); obj_put(o); RET(0); }

/* ---- semaphores: (name, attr, init, max, opt); a wait takes `need` when the count allows, else
 * queues; a signal adds and then grants the queue in order, stopping at the first waiter it can't
 * satisfy (so a waiter for 3 isn't starved by a stream of waiters for 1) */
static void sema_grant(Obj *o) { prune_dead(o); while (o->head && o->count >= o->head->need) { o->count -= o->head->need; wake(o, o->head, 0); } }
/* a creation the kernel refuses is said once: the game then runs with a bad uid, silently */
static void refused(const char *what, uint32_t lr) { static int said; if (said++ < 8) fprintf(stderr, "    %s refused (ILLEGAL_COUNT) from lr %#x\n", what, lr); }
static void h_create_sema(Cpu *c) {
	int init = (int)A2, max = (int)A3;
	if (init < 0 || max <= 0 || init > max) { refused("CreateSema", c->r[14]); RET(E_ILLEGAL_COUNT); return; }
	Obj *o = new_obj(SEMA, A0, A1); o->count = o->init = init; o->max = max; RET(o->uid); obj_put(o);
}
static uint32_t sema_wait(Obj *o, int need, uint32_t timeout_p, int poll, uint32_t epoll, uint32_t edelete) {
	if (need <= 0 || (o->max && need > o->max)) return E_ILLEGAL_COUNT;
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t r = 0;
	if (o->count >= need && !o->head) o->count -= need;   /* queued waiters go first (they're there because the count ran short) */
	else if (poll) r = epoll;
	else { Waiter w = { .need = need }; r = wait_on(o, &w, timeout_p, edelete, 3); }
	pthread_mutex_unlock(&o->m);
	return r;
}
static uint32_t sema_signal(Obj *o, int n, uint32_t eovf) {
	if (n <= 0) return E_ILLEGAL_COUNT;
	pthread_mutex_lock(&o->m);
	uint32_t r = 0;
	if (o->max && o->count + n > o->max) r = eovf;   /* the count is left alone: the signal is refused */
	else { o->count += n; sema_grant(o); }
	pthread_mutex_unlock(&o->m);
	return r;
}
static void h_wait_sema(Cpu *c) { Obj *o = by_uid(A0, SEMA); uint32_t r_ = o ? sema_wait(o, (int)A1, A2, 0, 0, E_WAIT_DELETE) : E_UNKNOWN_SEMA_ID; obj_put(o); RET(r_); }   /* (uid, need, *timeout) */
static void h_poll_sema(Cpu *c) { Obj *o = by_uid(A0, SEMA); uint32_t r_ = o ? sema_wait(o, (int)A1, 0, 1, E_SEMA_ZERO, E_WAIT_DELETE) : E_UNKNOWN_SEMA_ID; obj_put(o); RET(r_); }
static void h_signal_sema(Cpu *c) { objev_count(A0); Obj *o = by_uid(A0, SEMA); uint32_t r_ = o ? sema_signal(o, (int)A1, E_SEMA_OVF) : E_UNKNOWN_SEMA_ID; obj_put(o); RET(r_); }
static void h_delete_sema(Cpu *c) { h_delete_uid(c, SEMA, E_UNKNOWN_SEMA_ID); }
static void h_sema_info(Cpu *c) {   /* (uid, *SceKernelSemaInfo 0x3c) */
	Obj *o = by_uid(A0, SEMA);
	if (!o) { RET(E_UNKNOWN_SEMA_ID); return; }
	if (!A1 || RD32(A1) != 0x3c) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr);
	WR32(A1 + 0x2c, o->init); WR32(A1 + 0x30, o->count); WR32(A1 + 0x34, o->max); WR32(A1 + 0x38, o->nwait);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}

/* ---- mutexes (uid) and lightweight mutexes (work area): attr bit 1 = recursive; the LwMutex
 * calls return the mutex codes + 0x40. An unlock that frees the mutex hands it to the queue head
 * directly (owner and count set by the unlocker), so a waiter can't lose it to a thread that
 * barges in between the unlock and its own wakeup. */
static uint32_t mutex_lock(Obj *o, int n, uint32_t timeout_p, int try_only, int lw) {
	uint32_t L = lw ? 0x40 : 0;
	if (n <= 0 || (!o->recursive && n != 1)) return E_ILLEGAL_COUNT;
	if (lw) lwm_ph = 3;
	if (lw && lwm_log_on()) fprintf(stderr, "    lwm-mlock enter uid %#x tid %#x\n", o->uid, cur_tid);
	pthread_mutex_lock(&o->m); o->m_held = cur_tid;
	prune_dead(o);
	if (lw) lwm_ph = 4;
	if (lw && lwm_log_on()) fprintf(stderr, "    lwm-mlock got uid %#x tid %#x\n", o->uid, cur_tid);
	uint32_t r = 0;
	if (o->deleted) r = E_UNKNOWN_MUTEX_ID + L;
	else if (o->count && o->owner == cur_tid) {
		if (!o->recursive) r = E_MUTEX_RECURSIVE + L;
		else if (o->count > INT_MAX - n) r = E_MUTEX_LOCK_OVF + L;
		else o->count += n;
	} else if (!o->count) { o->owner = cur_tid; o->count = n; }
	else if (try_only) r = E_MUTEX_FAILED_TO_OWN + L;
	else { if (lw) lwm_ph = 5; Waiter w = { .need = n }; r = wait_on(o, &w, timeout_p, lw ? E_WAIT_DELETE_LW_MUTEX : E_WAIT_DELETE_MUTEX, lw ? 7 : 6); }
	o->m_held = 0; pthread_mutex_unlock(&o->m);
	return r;
}
static void mutex_release(Obj *o) {   /* o->m held, the owner's last count gone: to the queue head, or free */
	prune_dead(o);
	o->count = 0; o->owner = 0;
	if (o->head) { Waiter *w = o->head; o->owner = w->tid; o->count = w->need; wake(o, w, 0); }
}
static uint32_t mutex_unlock(Obj *o, int n, int lw) {
	uint32_t L = lw ? 0x40 : 0;
	if (n <= 0 || (!o->recursive && n != 1)) return E_ILLEGAL_COUNT;
	if (lw) lwm_ph = 22;
	pthread_mutex_lock(&o->m); o->m_held = cur_tid;
	uint32_t r = 0;
	if (!o->count || o->owner != cur_tid) r = E_MUTEX_NOT_OWNED + L;
	else if (n > o->count) r = E_MUTEX_UNLOCK_UDF + L;
	else if (!(o->count -= n)) mutex_release(o);
	o->m_held = 0; pthread_mutex_unlock(&o->m);
	return r;
}
static uint32_t mutex_init(Obj *o, uint32_t attr, int init) {
	o->recursive = (attr & 2) != 0;
	if (init < 0 || (!o->recursive && init > 1)) return E_ILLEGAL_COUNT;
	if (init) { o->owner = cur_tid; o->count = init; }
	o->init = init;
	return 0;
}
static void h_create_mutex(Cpu *c) {   /* (name, attr, init count, opt) */
	Obj *o = new_obj(MUTEX, A0, A1);
	uint32_t r = mutex_init(o, A1, (int)A2);
	if (r) { obj_delete(o); obj_put(o); refused("CreateMutex", c->r[14]); RET(r); return; }
	RET(o->uid); obj_put(o);
}
static void h_lock_mutex(Cpu *c) { Obj *o = by_uid(A0, MUTEX); uint32_t r_ = o ? mutex_lock(o, (int)A1, A2, 0, 0) : E_UNKNOWN_MUTEX_ID; obj_put(o); RET(r_); }
static void h_trylock_mutex(Cpu *c) { Obj *o = by_uid(A0, MUTEX); uint32_t r_ = o ? mutex_lock(o, (int)A1, 0, 1, 0) : E_UNKNOWN_MUTEX_ID; obj_put(o); RET(r_); }
static void h_unlock_mutex(Cpu *c) { Obj *o = by_uid(A0, MUTEX); uint32_t r_ = o ? mutex_unlock(o, (int)A1, 0) : E_UNKNOWN_MUTEX_ID; obj_put(o); RET(r_); }
static void h_delete_mutex(Cpu *c) { h_delete_uid(c, MUTEX, E_UNKNOWN_MUTEX_ID); }
static void h_mutex_info(Cpu *c) {   /* (uid, *SceKernelMutexInfo 0x3c) */
	Obj *o = by_uid(A0, MUTEX);
	if (!o) { RET(E_UNKNOWN_MUTEX_ID); return; }
	if (!A1 || RD32(A1) != 0x3c) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr);
	WR32(A1 + 0x2c, o->init); WR32(A1 + 0x30, o->count); WR32(A1 + 0x34, o->owner); WR32(A1 + 0x38, o->nwait);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}
static void h_create_lwmutex(Cpu *c) {   /* (work, name, attr, init count, opt) */
	if (!A0) { RET(E_ILLEGAL_ADDR); return; }
	Obj *o = new_obj_at(LWMUTEX, A1, A2, A0);
	uint32_t r = mutex_init(o, A2, (int)A3);
	if (r) { obj_delete(o); obj_put(o); refused("CreateLwMutex", c->r[14]); RET(r); return; }
	obj_put(o); RET(0);
}
static Obj *lwmutex(uint32_t work) {   /* one made by hand (work area zeroed, never created) is created on first use */
	Obj *o = by_work(work, LWMUTEX);
	if (lwm_log_on()) fprintf(stderr, "    lwm-lookup work %#x -> %#x\n", work, o ? o->uid : 0);
	if (!o) { o = new_obj_at(LWMUTEX, 0, 2, work); o->recursive = 1; }
	if (lwm_log_on()) fprintf(stderr, "    lwm-obj work %#x uid %#x\n", work, o->uid);
	return o;
}
/* RECOMP_LOG_LWMUTEX=1: every failing lock/unlock of a lightweight mutex, once per (work area, call site, code) --
 * a lock count that only grows (Killzone's ScreamSynth, owner scream_tick, count 118948 at the end of a hung run)
 * means some unlock isn't landing */
static struct { uint32_t work, lr, tid, r, up; int count; char op; } lw_ring[1024]; static unsigned lw_ring_n;   /* the last operations (RECOMP_LOG_LWMUTEX) */
static void lw_log(const char *what, uint32_t work, uint32_t r, Cpu *c) {
	int on = lwm_log_on();
	lwm_ph = 7;
	if (!on) return;
	if (on) fprintf(stderr, "    lwm-log enter %s work %#x tid %#x\n", what, work, cur_tid);
	Obj *ob = by_work(work, LWMUTEX); int cnt = ob ? ob->count : -1; obj_put(ob);
	lwm_ph = 8;
	if (on) fprintf(stderr, "    lwm-log looked %s work %#x\n", what, work);
	{	unsigned k = __atomic_fetch_add(&lw_ring_n, 1, __ATOMIC_RELAXED) % 1024;
		lw_ring[k].work = work; lw_ring[k].lr = c->r[14]; lw_ring[k].up = c->r[13] + 24 > c->r[13] ? RD32(c->r[13] + 20) : 0; lw_ring[k].tid = cur_tid; lw_ring[k].r = r; lw_ring[k].count = cnt; lw_ring[k].op = what[0];
	}
	static uint32_t deep[16]; static int ndeep;
	if (!r && cnt >= 64) {   /* a recursion this deep is a leak: the operations on this lock that led here */
		int i; for (i = 0; i < ndeep && deep[i] != work; i++);
		if (i == ndeep && ndeep < 16) {
			deep[ndeep++] = work;
			fprintf(stderr, "    lwmutex %#x: lock count %d (owner %#x %s); its last operations, oldest first:\n", work, cnt, cur_tid, SELF()->name);
			unsigned end = lw_ring_n;
			for (unsigned j = end > 1024 ? end - 1024 : 0; j < end; j++) { unsigned k = j % 1024; if (lw_ring[k].work == work) fprintf(stderr, "      %c tid %#x lr %#x (stack +20: %#x) -> %#x count %d\n", lw_ring[k].op, lw_ring[k].tid, lw_ring[k].lr, lw_ring[k].up, lw_ring[k].r, lw_ring[k].count); }
		}
	}
	if (!r || r == E_MUTEX_FAILED_TO_OWN + 0x40) return;
	static struct { uint32_t work, lr, r; } seen[256]; static int n; int i;
	for (i = 0; i < n && !(seen[i].work == work && seen[i].lr == c->r[14] && seen[i].r == r); i++);
	if (i < n || n == 256) return;
	seen[n].work = work; seen[n].lr = c->r[14]; seen[n].r = r; n++;
	Obj *o = by_work(work, LWMUTEX);
	fprintf(stderr, "    lwmutex %#x %s by %#x (%s) from lr %#x: %#x; owner %#x count %d\n", work, what, cur_tid, SELF()->name, c->r[14], r, o ? o->owner : 0, o ? o->count : -1);
	obj_put(o);
}
static void h_lock_lwmutex(Cpu *c) {
	uint32_t w = A0;
	lwm_ph = 1;
	if (lwm_log_on()) fprintf(stderr, "    lwm-lock enter work %#x n %#x tid %#x lr %#x\n", w, A1, cur_tid, c->r[14]);
	if (lwm_count_on) __atomic_add_fetch(&SELF()->lw_lookup_enter, 1, __ATOMIC_RELAXED);
	Obj *o = lwmutex(w);
	if (lwm_count_on) __atomic_add_fetch(&SELF()->lw_lookup_return, 1, __ATOMIC_RELAXED);
	lwm_ph = 2;
	if (lwm_log_on()) fprintf(stderr, "    lwm-lock obj %#x owner %#x count %d\n", o->uid, o->owner, o->count);
	uint32_t r = mutex_lock(o, (int)A1, A2, 0, 1);
	lwm_ph = 6;
	if (lwm_log_on()) fprintf(stderr, "    lwm-lock done work %#x r %#x\n", w, r);
	lw_log("lock", w, r, c); lwm_ph = 0; obj_put(o); RET(r);
}
static void h_trylock_lwmutex(Cpu *c) { uint32_t w = A0; Obj *o = lwmutex(w); uint32_t r = mutex_lock(o, (int)A1, 0, 1, 1); lw_log("trylock", w, r, c); obj_put(o); RET(r); }
static void h_unlock_lwmutex(Cpu *c) {
	uint32_t w = A0;
	lwm_ph = 21;
	if (lwm_log_on()) fprintf(stderr, "    lwm-unlock enter work %#x n %#x tid %#x lr %#x\n", w, A1, cur_tid, c->r[14]);
	Obj *o = lwmutex(w); uint32_t r = mutex_unlock(o, (int)A1, 1); obj_put(o);
	lwm_ph = 23;
	if (lwm_log_on()) fprintf(stderr, "    lwm-unlock done work %#x r %#x\n", w, r);
	lw_log("unlock", w, r, c); lwm_ph = 0; RET(r);
}
static void h_delete_lwmutex(Cpu *c) { h_delete_work(c, LWMUTEX, E_UNKNOWN_LW_MUTEX_ID); }
/* for hooks.c: a lightweight mutex the calling thread holds let go of wholly, and taken again with the same count -- a game
 * holding its own lock across a call that waits for a thread that wants that lock (Killzone's video wrapper) */
int kernel_lwmutex_release_all(uint32_t work) {   /* the count let go of: 0 if this thread didn't hold it */
	Obj *o = lwmutex(work); if (!o) return 0;
	pthread_mutex_lock(&o->m); int n = o->count && o->owner == cur_tid ? o->count : 0; pthread_mutex_unlock(&o->m);
	int r = n && !mutex_unlock(o, n, 1) ? n : 0; obj_put(o); return r;
}
void kernel_lwmutex_retake(uint32_t work, int n) { if (n > 0) { Obj *o = lwmutex(work); mutex_lock(o, n, 0, 0, 1); obj_put(o); } }

/* ---- conditions, lightweight (work, name, attr, lwmutex work, opt) and on kernel mutexes (name,
 * attr, mutex uid, opt). A wait by the mutex's owner gives the mutex up (to the queue head if
 * any), sleeps, and takes it back with the same count whatever the outcome -- signalled, timed
 * out or deleted. Signal wakes the queue head, SignalAll everyone, SignalTo one named thread. */
static uint32_t cond_wait(Obj *o, Obj *mx, uint32_t timeout_p, int lw) {
	uint32_t r = 0;
	pthread_mutex_lock(&o->m); o->m_held = cur_tid;
	if (o->deleted) { o->m_held = 0; pthread_mutex_unlock(&o->m); return lw ? E_UNKNOWN_LW_COND_ID : E_UNKNOWN_COND_ID; }
	pthread_mutex_lock(&mx->m); mx->m_held = cur_tid;
	if (!mx->count || mx->owner != cur_tid) {
		mx->m_held = 0; pthread_mutex_unlock(&mx->m); o->m_held = 0; pthread_mutex_unlock(&o->m);
		static int said; if (!said++) fprintf(stderr, "    %s waited on by thread %#x without holding its mutex (returns NOT_OWNED, as the kernel's unlock would)\n", lw ? "LwCond" : "Cond", cur_tid);
		return lw ? E_LW_MUTEX_NOT_OWNED : E_MUTEX_NOT_OWNED;
	}
	int held = mx->count;
	mutex_release(mx);
	pthread_mutex_unlock(&mx->m);   /* the signaller needs only o->m, which stays held into the sleep: no signal can slip between the release and the wait */
	Waiter w = { 0 };
	r = wait_on(o, &w, timeout_p, lw ? E_WAIT_DELETE_LW_COND : E_WAIT_DELETE_COND, lw ? 11 : 10);
	o->m_held = 0; pthread_mutex_unlock(&o->m);
	int cbw = cb_wait; cb_wait = 0;   /* taking the mutex back is part of the wait, and not one a callback may interrupt: a retry re-enters with the mutex held */
	mutex_lock(mx, held, 0, 0, lw);   /* v53: retake unconditionally, as v48 (v51 dead-strand skip reverted) */
	cb_wait = cbw;
	return r;
}
static uint32_t cond_signal(Obj *o, int all, uint32_t to) {   /* to: a thread uid (SignalTo), 0 for the queue head */
	uint32_t r = 0;
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	if (all) while (o->head) wake(o, o->head, 0);
	else if (to) { Waiter *w = o->head; while (w && w->tid != to) w = w->next; if (w) wake(o, w, 0); else r = E_UNKNOWN_THREAD_ID; }
	else if (o->head) wake(o, o->head, 0);
	pthread_mutex_unlock(&o->m);
	return r;
}
static void h_create_lwcond(Cpu *c) {
	if (!A0 || !A3) { RET(E_ILLEGAL_ADDR); return; }
	Obj *o = new_obj_at(LWCOND, A1, A2, A0); o->lwmutex = A3; obj_put(o); RET(0);
}
static void h_wait_lwcond(Cpu *c) {   /* (work, *timeout) */
	Obj *o = by_work(A0, LWCOND);
	Obj *mx = o ? lwmutex(o->lwmutex) : 0;
	uint32_t r = o ? cond_wait(o, mx, A1, 1) : E_UNKNOWN_LW_COND_ID;
	obj_put(mx); obj_put(o); RET(r);
}
static void h_signal_lwcond(Cpu *c) { Obj *o = by_work(A0, LWCOND); uint32_t r_ = o ? cond_signal(o, 0, 0) : E_UNKNOWN_LW_COND_ID; obj_put(o); RET(r_); }
static void h_signal_lwcond_all(Cpu *c) { Obj *o = by_work(A0, LWCOND); uint32_t r_ = o ? cond_signal(o, 1, 0) : E_UNKNOWN_LW_COND_ID; obj_put(o); RET(r_); }
static void h_signal_lwcond_to(Cpu *c) { Obj *o = by_work(A0, LWCOND); uint32_t r_ = o ? cond_signal(o, 0, A1 ? A1 : cur_tid) : E_UNKNOWN_LW_COND_ID; obj_put(o); RET(r_); }
static void h_delete_lwcond(Cpu *c) { h_delete_work(c, LWCOND, E_UNKNOWN_LW_COND_ID); }
static void h_create_cond(Cpu *c) {
	Obj *mx = by_uid(A2, MUTEX); if (!mx) { RET(E_UNKNOWN_MUTEX_ID); return; } obj_put(mx);
	Obj *o = new_obj(KCOND, A0, A1); o->mutex_uid = A2; RET(o->uid); obj_put(o);
}
static void h_wait_cond(Cpu *c) {   /* (uid, *timeout) */
	Obj *o = by_uid(A0, KCOND), *mx = o ? by_uid(o->mutex_uid, MUTEX) : 0;
	uint32_t r = !o ? E_UNKNOWN_COND_ID : !mx ? E_UNKNOWN_MUTEX_ID : cond_wait(o, mx, A1, 0);
	obj_put(mx); obj_put(o); RET(r);
}
static void h_signal_cond(Cpu *c) { Obj *o = by_uid(A0, KCOND); uint32_t r_ = o ? cond_signal(o, 0, 0) : E_UNKNOWN_COND_ID; obj_put(o); RET(r_); }
static void h_signal_cond_all(Cpu *c) { Obj *o = by_uid(A0, KCOND); uint32_t r_ = o ? cond_signal(o, 1, 0) : E_UNKNOWN_COND_ID; obj_put(o); RET(r_); }
static void h_signal_cond_to(Cpu *c) { Obj *o = by_uid(A0, KCOND); uint32_t r_ = o ? cond_signal(o, 0, A1 ? A1 : cur_tid) : E_UNKNOWN_COND_ID; obj_put(o); RET(r_); }
static void h_delete_cond(Cpu *c) { h_delete_uid(c, KCOND, E_UNKNOWN_COND_ID); }
static void h_cond_info(Cpu *c) {   /* (uid, *SceKernelCondInfo 0x34) */
	Obj *o = by_uid(A0, KCOND);
	if (!o) { RET(E_UNKNOWN_COND_ID); return; }
	if (!A1 || RD32(A1) != 0x34) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr); WR32(A1 + 0x2c, o->mutex_uid); WR32(A1 + 0x30, o->nwait);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}

/* ---- SceUlt (the user-level thread library's synchronisation; on the firmware a user-mode
 * library whose waiters are kernel threads parked with _sceKernelWaitSignal/sceKernelSendSignal):
 * the same host objects, found by the guest object's address. Error codes are SceUlt's. */
static void h_ult_pool_size(Cpu *c) { RET(64 + 16 * (A0 + A1)); }   /* (threads, sync objects) -> work area bytes; the host keeps nothing in it */
static void h_ult_sema_create(Cpu *c) {             /* (semaphore, name, initial count, pool, opt, version) */
	if (!A0) { RET(0x80810001u); return; }
	Obj *o = new_obj_at(SEMA, A1, 0, A0); o->count = o->init = (int)A2; o->max = 0; obj_put(o); RET(0);   /* max 0: unbounded */
}
static Obj *ult_sema(uint32_t a) { Obj *o = by_work(a, SEMA); if (!o) o = new_obj_at(SEMA, 0, 0, a); return o; }
static void h_ult_sema_acquire(Cpu *c) { Obj *o = ult_sema(A0); uint32_t r = sema_wait(o, (int)A1, 0, 0, 0, 0x80810006u); obj_put(o); RET(r == E_ILLEGAL_COUNT ? E_ULT_RANGE : r); }   /* (semaphore, count): no timeout */
static void h_ult_sema_try(Cpu *c) { Obj *o = ult_sema(A0); uint32_t r = sema_wait(o, (int)A1, 0, 1, E_ULT_BUSY, 0x80810006u); obj_put(o); RET(r == E_ILLEGAL_COUNT ? E_ULT_RANGE : r); }
static void h_ult_sema_release(Cpu *c) { Obj *o = ult_sema(A0); uint32_t r = sema_signal(o, (int)A1, 0); obj_put(o); RET(r == E_ILLEGAL_COUNT ? E_ULT_RANGE : r); }
static void h_ult_sema_destroy(Cpu *c) { Obj *o = by_work(A0, SEMA); if (!o) { RET(0x80810006u); return; } obj_delete(o); obj_put(o); RET(0); }
/* ULT mutexes: taken as recursive here (a superset: a thread that double-locks deadlocks on the
 * firmware, so no shipped game does) */
static void h_ult_mutex_create(Cpu *c) { if (!A0) { RET(0x80810001u); return; } Obj *o = new_obj_at(LWMUTEX, A1, 2, A0); o->recursive = 1; obj_put(o); RET(0); }   /* (mutex, name, pool, opt, version) */
static void h_ult_mutex_lock(Cpu *c) { Obj *o = lwmutex(A0); uint32_t r = mutex_lock(o, 1, 0, 0, 1); obj_put(o); RET(r); }
static void h_ult_mutex_trylock(Cpu *c) { Obj *o = lwmutex(A0); uint32_t r = mutex_lock(o, 1, 0, 1, 1); obj_put(o); RET(r == E_MUTEX_FAILED_TO_OWN + 0x40 ? E_ULT_BUSY : r); }
static void h_ult_mutex_unlock(Cpu *c) { Obj *o = lwmutex(A0); uint32_t r = mutex_unlock(o, 1, 1); obj_put(o); RET(r == E_LW_MUTEX_NOT_OWNED ? E_ULT_PERMISSION : r); }
static void h_ult_mutex_destroy(Cpu *c) { Obj *o = by_work(A0, LWMUTEX); if (!o) { RET(0x80810006u); return; } obj_delete(o); obj_put(o); RET(0); }
static void h_ult_cond_create(Cpu *c) { if (!A0 || !A2) { RET(0x80810001u); return; } Obj *o = new_obj_at(LWCOND, A1, 0, A0); o->lwmutex = A2; obj_put(o); RET(0); }   /* (cv, name, mutex, opt, version) */
static void h_ult_cond_wait(Cpu *c) {   /* (cv): no timeout; the calling thread holds the mutex */
	Obj *o = by_work(A0, LWCOND);
	if (!o) { RET(0x80810006u); return; }
	Obj *mx = lwmutex(o->lwmutex);
	uint32_t r = cond_wait(o, mx, 0, 1);
	obj_put(mx); obj_put(o);
	RET(r == E_LW_MUTEX_NOT_OWNED ? E_ULT_PERMISSION : r);
}
static void h_ult_cond_signal(Cpu *c) { Obj *o = by_work(A0, LWCOND); uint32_t r = o ? cond_signal(o, 0, 0) : 0x80810006u; obj_put(o); RET(r); }
static void h_ult_cond_signal_all(Cpu *c) { Obj *o = by_work(A0, LWCOND); uint32_t r = o ? cond_signal(o, 1, 0) : 0x80810006u; obj_put(o); RET(r); }
static void h_ult_cond_destroy(Cpu *c) { Obj *o = by_work(A0, LWCOND); if (!o) { RET(0x80810006u); return; } obj_delete(o); obj_put(o); RET(0); }


/* ---- Senran v24: RECOMP_EVFDBG bounded event-flag tracer (diagnostic only: no bit
 * forcing, no wake). RECOMP_EVFDBG=1 tracks flags created with the name
 * "CEventFlag::Init" (the game's loader/deploy gate); RECOMP_EVFDBG=0x<uid> tracks that
 * uid; any other value is a name substring. Ring of the last 2048 events (identical
 * wait-timeouts and poll-misses coalesce into a repeat count) + per-uid counters,
 * dumped by the stall watchdog (kernel_evfdbg_dump, main.c). Unknown-uid rejects are
 * recorded too (they have no name to match). evfdbg_m is a leaf: taken with o->m held,
 * never takes another lock, prints nothing while held. */
enum { EVD_CREATE, EVD_WAIT_ENTER, EVD_IMMEDIATE, EVD_POLL, EVD_WAIT_RET, EVD_SET,
       EVD_SET_WAKE, EVD_CLEAR, EVD_CANCEL, EVD_DELETE, EVD_UNKNOWN };
static const char *const evd_kind[] = { "create", "wait_enter", "immediate", "poll",
	"wait_ret", "set", "set_wake", "clear", "cancel", "delete", "unknown-reject" };
#define EVD_RING 2048
#define EVD_MAX_UID 64
static struct { unsigned seq; uint64_t ms; int kind; uint32_t uid, before, after, pattern,
	mode, tid, fiber, lr, pc, result; int wakes; unsigned repeat; } evd_ring[EVD_RING];
static unsigned evd_seq;
static struct { uint32_t uid; char name[32]; int deleted;
	uint64_t creates, waits, timeouts, ok, multi, polls, sets, set_wakes, clears,
		cancels, deletes;
	uint32_t last_set_tid, last_set_lr, last_set_pattern; uint64_t last_set_ms; }
	evd_uid[EVD_MAX_UID];
static int evd_nuid;
static pthread_mutex_t evd_m = PTHREAD_MUTEX_INITIALIZER;
static int evd_on = -1;                 /* -1 unparsed, 0 off, 1 name, 2 uid */
static char evd_name[64] = "CEventFlag::Init";
static uint32_t evd_want_uid;
static int evfdbg_on(void) {
	int on = __atomic_load_n(&evd_on, __ATOMIC_ACQUIRE);
	if (on >= 0) return on;
	const char *e = getenv("RECOMP_EVFDBG");
	int v = 0;
	if (e && *e && strcmp(e, "0")) {
		if (!strcmp(e, "1")) v = 1;
		else if (e[0] == '0' && (e[1] == 'x' || e[1] == 'X')) { evd_want_uid = (uint32_t)strtoul(e, 0, 16); v = 2; }
		else { snprintf(evd_name, sizeof evd_name, "%s", e); v = 1; }
	}
	__atomic_store_n(&evd_on, v, __ATOMIC_RELEASE);
	return v;
}
static int evfdbg_match_create(Obj *o) {   /* at create: name (mode 1) or uid (mode 2) */
	int on = evfdbg_on();
	if (!on) return 0;
	return on == 2 ? o->uid == evd_want_uid : strstr(o->name, evd_name) != 0;
}
/* evd_m held: the counter slot for uid (created on first sight; name from the Obj) */
static int evd_slot(uint32_t uid, const char *name) {
	for (int i = 0; i < evd_nuid; i++) if (evd_uid[i].uid == uid) return i;
	if (evd_nuid >= EVD_MAX_UID) return -1;
	int i = evd_nuid++;
	memset(&evd_uid[i], 0, sizeof evd_uid[i]);
	evd_uid[i].uid = uid;
	snprintf(evd_uid[i].name, sizeof evd_uid[i].name, "%s", name ? name : "");
	return i;
}
/* record one event + bump its counters. o may be 0 (unknown-reject). tid_override:
 * the woken waiter's tid for set_wake (0 = caller). */
static void evfdbg_rec(int kind, Obj *o, uint32_t uid, uint32_t before, uint32_t after,
		uint32_t pattern, uint32_t mode, uint32_t result, int wakes,
		uint32_t tid_override, uint32_t lr) {
	if (!evfdbg_on()) return;
	if (o && !o->evfdbg && kind != EVD_UNKNOWN) return;
	extern __thread uint32_t recomp_last_pc;
	uint32_t tid = tid_override ? tid_override : cur_tid;
	uint64_t ms = mono_us() / 1000;
	pthread_mutex_lock(&evd_m);
	int i = evd_slot(uid, o ? o->name : "");
	if (i >= 0) {
		typeof(evd_uid[0]) *u = &evd_uid[i];
		switch (kind) {
		case EVD_CREATE: u->creates++; break;
		case EVD_WAIT_ENTER: u->waits++; break;
		case EVD_IMMEDIATE: u->waits++; u->ok++; break;
		case EVD_POLL: u->polls++; if (!result) u->ok++; break;
		case EVD_WAIT_RET:
			if (!result) u->ok++;
			else if (result == E_WAIT_TIMEOUT) u->timeouts++;
			else if (result == E_EVF_MULTI) { u->multi++; u->waits++; }
			break;
		case EVD_SET: u->sets++; u->set_wakes += (uint64_t)(wakes > 0 ? wakes : 0);
			u->last_set_tid = cur_tid; u->last_set_lr = lr;
			u->last_set_pattern = pattern; u->last_set_ms = ms; break;
		case EVD_CLEAR: u->clears++; break;
		case EVD_CANCEL: u->cancels++; break;
		case EVD_DELETE: u->deletes++; u->deleted = 1; break;
		default: break;
		}
	}
	/* coalesce an identical wait-timeout / poll-miss into the last ring entry */
	if (evd_seq && (kind == EVD_WAIT_RET || kind == EVD_POLL)) {
		typeof(evd_ring[0]) *l = &evd_ring[(evd_seq - 1) % EVD_RING];
		if (l->kind == kind && l->uid == uid && l->tid == tid && l->pattern == pattern
			&& l->mode == mode && l->lr == lr && l->result == result
			&& l->before == before && l->after == after) {
			l->repeat++; l->ms = ms;
			pthread_mutex_unlock(&evd_m);
			return;
		}
	}
	unsigned sq = evd_seq++;
	evd_ring[sq % EVD_RING] = (typeof(evd_ring[0])){ sq, ms, kind, uid, before, after,
		pattern, mode, tid, cur_fiber ? my_fiber_addr : 0, lr, recomp_last_pc,
		result, wakes, 1 };
	pthread_mutex_unlock(&evd_m);
}
void kernel_evfdbg_dump(void) {
	if (!evfdbg_on()) return;
	static typeof(evd_ring) snap; static typeof(evd_uid) usnap;
	unsigned total; int nuid;
	pthread_mutex_lock(&evd_m);
	memcpy(snap, evd_ring, sizeof snap); memcpy(usnap, evd_uid, sizeof usnap);
	total = evd_seq; nuid = evd_nuid;
	pthread_mutex_unlock(&evd_m);
	uint64_t now = mono_us() / 1000;
	fprintf(stderr, "  stall: evfdbg %s mode %s total %u events, %d tracked uid(s)\n",
		evd_on == 2 ? "uid" : "name", evd_on == 2 ? "" : evd_name, total, nuid);
	for (int i = 0; i < nuid; i++) {
		typeof(evd_uid[0]) *u = &usnap[i];
		fprintf(stderr, "  stall: evfdbg uid %#x name %.31s%s creates %llu waits %llu timeouts %llu ok %llu multi %llu polls %llu sets %llu set_wakes %llu clears %llu cancels %llu deletes %llu last_set tid %#x lr %#x pattern %#x age %llums\n",
			u->uid, u->name, u->deleted ? " DELETED" : "",
			(unsigned long long)u->creates, (unsigned long long)u->waits,
			(unsigned long long)u->timeouts, (unsigned long long)u->ok,
			(unsigned long long)u->multi, (unsigned long long)u->polls,
			(unsigned long long)u->sets, (unsigned long long)u->set_wakes,
			(unsigned long long)u->clears, (unsigned long long)u->cancels,
			(unsigned long long)u->deletes, u->last_set_tid, u->last_set_lr,
			u->last_set_pattern,
			(unsigned long long)(u->last_set_ms ? now - u->last_set_ms : 0));
	}
	unsigned n = total < 128 ? total : 128;
	fprintf(stderr, "  stall: evfdbg last %u of %u events\n", n, total);
	for (unsigned k = total - n; k < total; k++) {
		typeof(evd_ring[0]) *e = &snap[k % EVD_RING];
		fprintf(stderr, "  stall: evfdbg #%u t=%llums %s uid %#x bits %#x->%#x pattern %#x mode %#x tid %#x fiber %#x lr %#x pc %#x result %#x wakes %d repeat %u\n",
			e->seq, (unsigned long long)e->ms, evd_kind[e->kind], e->uid,
			e->before, e->after, e->pattern, e->mode, e->tid, e->fiber,
			e->lr, e->pc, e->result, e->wakes, e->repeat);
	}
}

/* ---- event flags: (name, attr, initial pattern, opt); attr 0x1000 (SCE_EVENT_WAITMULTIPLE) lets
 * several threads wait at once. A wait is for all (mode bit 0 clear) or any (set) of its bits;
 * when they are there the waiter gets the whole pattern and then clears the whole pattern (mode
 * bit 2, SCE_EVENT_WAITCLEAR) or just its own bits (bit 4, SCE_EVENT_WAITCLEAR_PAT). The
 * previous version had those two clears swapped: a worker waiting for its one bit with
 * WAITCLEAR_PAT wiped every other worker's bit. */
static int evf_match(uint32_t pat, uint32_t bits, uint32_t mode) { return (mode & 1) ? (pat & bits) != 0 : (pat & bits) == bits; }
static void evf_take(Obj *o, uint32_t bits, uint32_t mode, uint32_t out) {
	if (out) WR32(out, o->bits);
	if (mode & 2) o->bits = 0;
	if (mode & 4) o->bits &= ~bits;
}
static void h_create_evf(Cpu *c) {   /* (name, attr, init pattern, opt): attr WAITMULTIPLE|TH_PRIO|OPENABLE only */
	if (A1 & ~(0x1000u | 0x2000u | 0x80u)) { RET(E_ILLEGAL_ATTR); return; }
	Obj *o = new_obj(EVF, A0, A1); o->bits = o->init = A2;
	o->evfdbg = evfdbg_match_create(o);   /* v24 */
	if (o->evfdbg) evfdbg_rec(EVD_CREATE, o, o->uid, 0, o->bits, A2, A1, 0, 0, 0, c->r[14]);
	RET(o->uid); obj_put(o);
}
static uint32_t evf_wait(Obj *o, uint32_t bits, uint32_t mode, uint32_t out, uint32_t timeout_p, int poll, uint32_t lr) {
	if (!bits) { evfdbg_rec(EVD_WAIT_RET, o, o->uid, o->bits, o->bits, bits, mode, E_ILLEGAL_PATTERN, 0, 0, lr); return E_ILLEGAL_PATTERN; }
	if ((mode & ~7u) || ((mode & 2) && (mode & 4))) { evfdbg_rec(EVD_WAIT_RET, o, o->uid, o->bits, o->bits, bits, mode, E_ILLEGAL_MODE, 0, 0, lr); return E_ILLEGAL_MODE; }   /* v23: WAITCLEAR and WAITCLEAR_PAT together are illegal (one way of clearing) */
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t before = o->bits;   /* v24 EVFDBG */
	uint32_t r = 0;
	/* v23 holder rule: without WAITMULTIPLE the flag is held by its waiter(s); a wait or
	 * poll from another thread while held is EVF_MULTI. Strands of the holder tid itself
	 * may queue (host multi-strand), as before. */
	int held_by_other = 0;
	if (!(o->attr & 0x1000)) for (Waiter *w = o->head; w; w = w->next) if (w->tid != cur_tid) held_by_other = 1;
	if (held_by_other) { r = E_EVF_MULTI; evfdbg_rec(EVD_WAIT_RET, o, o->uid, before, o->bits, bits, mode, r, 0, 0, lr); }
	else if (evf_match(o->bits, bits, mode)) { evf_take(o, bits, mode, out); evfdbg_rec(poll ? EVD_POLL : EVD_IMMEDIATE, o, o->uid, before, o->bits, bits, mode, 0, 0, 0, lr); }
	else if (poll) { if (out) WR32(out, o->bits); r = E_EVF_COND; evfdbg_rec(EVD_POLL, o, o->uid, before, o->bits, bits, mode, r, 0, 0, lr); }
	else {
		evfdbg_rec(EVD_WAIT_ENTER, o, o->uid, before, o->bits, bits, mode, 0, o->nwait, 0, lr);
		Waiter w = { .bits = bits, .mode = mode, .out = out };
		r = wait_on(o, &w, timeout_p, E_WAIT_DELETE, 4);   /* the setter wrote *out and cleared for us */
		if (r == E_WAIT_TIMEOUT && out) WR32(out, o->bits);
		evfdbg_rec(EVD_WAIT_RET, o, o->uid, before, o->bits, bits, mode, r, 0, 0, lr);
	}
	pthread_mutex_unlock(&o->m);
	return r;
}
static void h_wait_evf(Cpu *c) { Obj *o = by_uid(A0, EVF); if (!o) { evfdbg_rec(EVD_UNKNOWN, 0, A0, 0, 0, A1, A2, E_UNKNOWN_EVF_ID, 0, 0, c->r[14]); RET(E_UNKNOWN_EVF_ID); return; } uint32_t r = evf_wait(o, A1, A2, A3, STK(0), 0, c->r[14]); obj_put(o); RET(r); }   /* (uid, bits, mode, *out, *timeout) */
static void h_poll_evf(Cpu *c) { Obj *o = by_uid(A0, EVF); if (!o) { evfdbg_rec(EVD_UNKNOWN, 0, A0, 0, 0, A1, A2, E_UNKNOWN_EVF_ID, 0, 0, c->r[14]); RET(E_UNKNOWN_EVF_ID); return; } uint32_t r = evf_wait(o, A1, A2, A3, 0, 1, c->r[14]); obj_put(o); RET(r); }       /* (uid, bits, mode, *out) */
static void h_set_evf(Cpu *c) {
	Obj *o = by_uid(A0, EVF); if (!o) { evfdbg_rec(EVD_UNKNOWN, 0, A0, 0, 0, A1, 0, E_UNKNOWN_EVF_ID, 0, 0, c->r[14]); RET(E_UNKNOWN_EVF_ID); return; }
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t before = o->bits;
	o->bits |= A1;
	int wakes = 0;
	for (Waiter *w = o->head, *n; w; w = n) {   /* in queue order; each sees what the earlier ones left */
		n = w->next;
		if (evf_match(o->bits, w->bits, w->mode)) {
			uint32_t wb = o->bits, wtid = w->tid, wbits = w->bits, wmode = w->mode;
			evf_take(o, w->bits, w->mode, w->out); wake(o, w, 0); wakes++;
			evfdbg_rec(EVD_SET_WAKE, o, o->uid, wb, o->bits, wbits, wmode, 0, 0, wtid, c->r[14]);
		}
	}
	evfdbg_rec(EVD_SET, o, o->uid, before, o->bits, A1, 0, 0, wakes, 0, c->r[14]);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}
static void h_clear_evf(Cpu *c) {   /* (uid, bits to keep) */
	Obj *o = by_uid(A0, EVF); if (!o) { evfdbg_rec(EVD_UNKNOWN, 0, A0, 0, 0, A1, 0, E_UNKNOWN_EVF_ID, 0, 0, c->r[14]); RET(E_UNKNOWN_EVF_ID); return; }
	pthread_mutex_lock(&o->m); uint32_t before = o->bits; o->bits &= A1;
	evfdbg_rec(EVD_CLEAR, o, o->uid, before, o->bits, A1, 0, 0, 0, 0, c->r[14]);
	pthread_mutex_unlock(&o->m); obj_put(o); RET(0);
}
/* sceKernelCancelEventFlag(uid, set pattern, *num waiting threads): every waiter is released with
 * SCE_KERNEL_ERROR_WAIT_CANCEL, then the pattern becomes the given one (no waiter is left to take it), the count goes
 * to *num (Vita3K 3ab53c9d sync_primitives.cpp Event::cancel). Unimplemented, it returned 0 and woke nobody: a title
 * that kicks its worker threads with it (PCSH00143, "Aska" workers waiting for bit 2) hung after its first frame */
static void h_cancel_evf(Cpu *c) {
	Obj *o = by_uid(A0, EVF); if (!o) { evfdbg_rec(EVD_UNKNOWN, 0, A0, 0, 0, A1, 0, E_UNKNOWN_EVF_ID, 0, 0, c->r[14]); RET(E_UNKNOWN_EVF_ID); return; }
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t before = o->bits, n = 0;
	for (Waiter *w = o->head, *nx; w; w = nx) { nx = w->next; wake(o, w, E_WAIT_CANCEL); n++; }
	o->bits = A1;
	if (A2) WR32(A2, n);
	evfdbg_rec(EVD_CANCEL, o, o->uid, before, o->bits, A1, 0, 0, (int)n, 0, c->r[14]);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}
static void h_delete_evf(Cpu *c) {
	Obj *o = by_uid(A0, EVF); if (!o) { evfdbg_rec(EVD_UNKNOWN, 0, A0, 0, 0, 0, 0, E_UNKNOWN_EVF_ID, 0, 0, c->r[14]); RET(E_UNKNOWN_EVF_ID); return; }
	pthread_mutex_lock(&o->m); uint32_t before = o->bits; int nw = o->nwait; pthread_mutex_unlock(&o->m);
	evfdbg_rec(EVD_DELETE, o, o->uid, before, before, 0, 0, 0, nw, 0, c->r[14]);
	obj_delete(o); obj_put(o); RET(0);
}
static void h_evf_info(Cpu *c) {   /* (uid, *SceKernelEventFlagInfo 0x38) */
	Obj *o = by_uid(A0, EVF);
	if (!o) { RET(E_UNKNOWN_EVF_ID); return; }
	if (!A1 || RD32(A1) != 0x38) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr); WR32(A1 + 0x2c, o->init); WR32(A1 + 0x30, o->bits); WR32(A1 + 0x34, o->nwait);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}

/* ---- sceKernelGetThreadmgrUIDClass(uid): the kind of thread-manager object a uid names. A game's generic "wait for
 * this object" (a Win32 WaitForSingleObject port) asks it and then calls the kind's own wait: one title waits for a
 * thread's end on class 1 and for a simple event on class 0xd. Unimplemented, the stub's 0 matched no kind, the wrapper
 * waited for nothing and reported the object signalled at once -- the title's start-up hand-shakes all ran ahead and it
 * sat behind a cleared screen. The numbers: thread 1 (VitaSDK SceKernelIdListType SCE_KERNEL_TMID_Thread, and that
 * title's own check), simple event 0xd (that title's check, written against the hardware), semaphore 2 / event flag 3
 * (VitaSDK's list, which follows the PSP's). Other kinds have no known number: 0 as before, reported once each. */
static void h_uid_class(Cpu *c) {
	const uint32_t uid = A0;
	if (uid && thread_of(uid)) { RET(1); return; }
	static const struct { int kind; uint32_t cls; const char *name; } k[] = {
		{SEVENT, 0xd, "simple event"}, {SEMA, 2, "semaphore"}, {EVF, 3, "event flag"},
		{MUTEX, 0, "mutex"}, {LWMUTEX, 0, "lwmutex"}, {LWCOND, 0, "lwcond"}, {KCOND, 0, "cond"}, {RWLOCK, 0, "rwlock"},
		{MSGPIPE, 0, "msgpipe"}, {CALLBACK, 0, "callback"}, {TIMER, 0, "timer"} };
	for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
		Obj *o = by_uid(uid, k[i].kind);
		if (!o) continue;
		obj_put(o);
		if (!k[i].cls) {
			static uint32_t told; if (!(told & (1u << k[i].kind))) { told |= 1u << k[i].kind; fprintf(stderr, "    sceKernelGetThreadmgrUIDClass: %s %#x -- its class number is not known, returns 0\n", k[i].name, uid); }
		}
		RET(k[i].cls); return;
	}
	static int told_unknown; if (!told_unknown) { told_unknown = 1; fprintf(stderr, "    sceKernelGetThreadmgrUIDClass: %#x is no thread-manager object here, returns 0\n", uid); }
	RET(0);
}
/* ---- simple events (sceKernelCreateSimpleEvent: name, attr, initial pattern, opt): a pattern a
 * thread waits on with WaitEvent (any of its bits), which hands back the whole pattern and the
 * 64-bit user data of the last SetEvent, and clears the bits it waited for only when the event was
 * created with SCE_KERNEL_EVENT_ATTR_AUTO_RESET (0x100). Stubbed (every call returned 0 at once) a
 * thread waiting for a job's completion ran ahead of it. */
static void h_create_sevent(Cpu *c) { Obj *o = new_obj(SEVENT, A0, A1); o->bits = o->init = A2; RET(o->uid); obj_put(o); }
static void sevent_take(Obj *o, uint32_t bits, uint32_t out, uint32_t udata) {
	if (out) WR32(out, o->bits);
	if (udata) WR64(udata, o->udata);
	if (o->attr & 0x100) o->bits &= ~bits;
}
static uint32_t sevent_wait(Obj *o, uint32_t bits, uint32_t out, uint32_t udata, uint32_t timeout_p, int poll) {
	if (!bits) return E_ILLEGAL_PATTERN;
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t r = 0;
	if (o->bits & bits) sevent_take(o, bits, out, udata);
	else if (poll) { if (out) WR32(out, o->bits); r = E_EVENT_COND; }
	else {
		Waiter w = { .bits = bits, .out = out, .udata = udata };
		r = wait_on(o, &w, timeout_p, E_WAIT_DELETE, 12);
		if (r == E_WAIT_TIMEOUT) { if (out) WR32(out, o->bits); if (udata) WR64(udata, o->udata); }
	}
	pthread_mutex_unlock(&o->m);
	return r;
}
static void h_wait_sevent(Cpu *c) { Obj *o = by_uid(A0, SEVENT); uint32_t r_ = o ? sevent_wait(o, A1, A2, A3, STK(0), 0) : E_UNKNOWN_EVENT_ID; obj_put(o); RET(r_); }   /* (uid, waitPattern, *resultPattern, *userData, *timeout) */
static void h_poll_sevent(Cpu *c) { Obj *o = by_uid(A0, SEVENT); uint32_t r_ = o ? sevent_wait(o, A1, A2, A3, 0, 1) : E_UNKNOWN_EVENT_ID; obj_put(o); RET(r_); }
/* (HLE-LIB-03) sceKernelGetEventPattern(uid, *pattern): the simple event's pattern now, nothing cleared */
static void h_get_sevent_pattern(Cpu *c) {
	Obj *o = by_uid(A0, SEVENT); if (!o) { RET(E_UNKNOWN_EVENT_ID); return; }
	pthread_mutex_lock(&o->m); const uint32_t b = o->bits; pthread_mutex_unlock(&o->m);
	if (A1) WR32(A1, b);
	obj_put(o); RET(0);
}
static void h_set_sevent(Cpu *c) {   /* (uid, setPattern, userData (r2:r3)) */
	objev_count(A0);
	Obj *o = by_uid(A0, SEVENT); if (!o) { RET(E_UNKNOWN_EVENT_ID); return; }
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	o->bits |= A1; o->udata = (uint64_t)A2 | ((uint64_t)A3 << 32);
	for (Waiter *w = o->head, *n; w; w = n) {
		n = w->next;
		if (o->bits & w->bits) { sevent_take(o, w->bits, w->out, w->udata); wake(o, w, 0); }
	}
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}
static void h_clear_sevent(Cpu *c) { Obj *o = by_uid(A0, SEVENT); if (!o) { RET(E_UNKNOWN_EVENT_ID); return; } pthread_mutex_lock(&o->m); o->bits &= A1; pthread_mutex_unlock(&o->m); obj_put(o); RET(0); }   /* (uid, bits to keep) */
static void h_delete_sevent(Cpu *c) { h_delete_uid(c, SEVENT, E_UNKNOWN_EVENT_ID); }

/* ---- kernel callbacks (sceKernelCreateCallback: name, attr, function, common): a function the
 * kernel runs on the thread that created the callback, as (notifyId, notifyCount, notifyArg,
 * common), when that thread next gives it the chance: sceKernelCheckCallback, or any *CB wait
 * (the wait is interrupted for it and goes on). A notification sets a count (the deliveries since
 * the last run), the last argument and the notifier; a callback that returns nonzero is deleted.
 * The display's vblank callback is one of these (display.c notifies it with the edges passed). */
uint32_t guest_call4(Cpu *parent, uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {   /* guest_call (main.c) takes two arguments (hle.h; np.c's callbacks too) */
	extern GuestFn guest_lookup(uint32_t a);
	GuestFn f = guest_lookup(fn & ~1u);
	if (!f) { fprintf(stderr, "callback %#x is not recompiled code\n", fn); return 0; }
	Cpu n = *parent;
	n.r[0] = a0; n.r[1] = a1; n.r[2] = a2; n.r[3] = a3;
	n.r[13] = (parent->r[13] - 512) & ~7u; n.r[14] = 0xfffffffe;
	f(&n);
	return n.r[0];
}
/* a notification for thread t: the flag, then the sleep it published (cblock is released first:
 * the waiter takes cblock under its object's mutex, so the notifier must not hold cblock while
 * taking that mutex; the mutex and condition outlive every use -- objects are never freed; a wait_cv
 * is pooled at its strand's exit, v75, and reused only by a later strand) */
static void cb_wake(Thread *t) {
	/* collect this thread's registered sleeps under cblock, broadcast after releasing it:
	 * a waiter takes cblock under its object's mutex, so holding cblock while taking that
	 * mutex would invert the order. The mutexes/conditions outlive every use (objects are
	 * never freed; wait_cv is per host thread, pooled at its exit since v75 --
	 * a broadcast collected here can land on the cond's next owner as a
	 * spurious wake, which every wait loop re-checks). */
	struct { pthread_mutex_t *m; pthread_cond_t *cv; } sleeps[64]; int n = 0;   /* Senran v15: was 16, silently dropping further strand sleeps */
	pthread_mutex_lock(&cblock);
	__atomic_store_n(&t->cb_pending, 1, __ATOMIC_RELEASE);
	for (CbSleeper *s = cb_sleepers; s && n < 64; s = s->next)
		if (s->t == t && s->m && s->epoch == __atomic_load_n(&t->epoch, __ATOMIC_ACQUIRE) && !(s->fiber && fiber_dead(s->fiber))) { sleeps[n].m = s->m; sleeps[n].cv = s->cv; n++; }   /* v22: never wake a killed incarnation to run callbacks */
	/* Senran v15: the old slot too, unless it is one of the registered sleeps -- a
	 * sleeper that published only there (kernel_cb_sleep before v15) must not be
	 * skipped just because another fiber of the thread registered. */
	if (t->wait_m && n < 64) { int seen = 0; for (int i = 0; i < n; i++) if (sleeps[i].cv == t->wait_cv) seen = 1;
		if (!seen) { sleeps[n].m = t->wait_m; sleeps[n].cv = t->wait_cv; n++; } }
	pthread_mutex_unlock(&cblock);
	for (int i = 0; i < n; i++) { pthread_mutex_lock(sleeps[i].m); pthread_cond_broadcast(sleeps[i].cv); pthread_mutex_unlock(sleeps[i].m); }
}
static uint32_t cb_notify(Obj *o, uint32_t notifier, uint32_t count, uint32_t arg) {
	pthread_mutex_lock(&o->m);
	o->ncount += count; o->notify_arg = arg; o->notifier = notifier;
	uint32_t owner = o->owner;
	pthread_mutex_unlock(&o->m);
	Thread *t = thread_of(owner);
	if (t) cb_wake(t);
	return 0;
}
/* the calling thread's pending callbacks, run in creation order -> how many ran. The display's
 * vblank callbacks are brought up to date first (their notifications come from the vblank grid,
 * not a thread).
 * Senran v11: this used to scan every kernel object ever made (nobjs) on every call -- in the
 * v10 device session 696k CB calls over a table grown to 40k+ objects by CreateEventFlag churn
 * (~1.4e10 iterations, the CRI Server Manager thread at 50.8%). Now each thread keeps its own
 * callbacks in a creation-order list (linked in h_create_callback, always maintained) and the
 * common case -- nothing notified -- returns after the vblank update and one atomic load:
 * every notification goes through cb_notify -> cb_wake, which sets cb_pending, so no pending
 * flag means no undelivered count (a notify racing this check is delivered at the next check
 * or interrupts the CB wait through the same flag, as before). Deleted callbacks are pruned
 * from the list as they are passed; a callback created (and notified) by a running callback
 * is appended at the tail and still reached in this round, as the nobjs scan reached it.
 * RECOMP_CB_LIST=0: the old nobjs scan exactly (the list is still maintained, unused).
 * A callback object made without h_create_callback (no production path does; the kernel
 * test's white-box creation does) is not on any list: cb_created != cb_linked then, and
 * run_callbacks falls back to the old scan rather than lose it. */
static int cb_list_on(void) {
	static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_CB_LIST"); v = !(e && *e == '0'); }
	return v && __atomic_load_n(&cb_created, __ATOMIC_RELAXED) == __atomic_load_n(&cb_linked, __ATOMIC_RELAXED);
}
static uint32_t run_callbacks(Cpu *c) {
	if (in_callbacks || strand_dead()) return 0;   /* v22: a killed strand runs no callback and clears no cb_pending */
	Thread *t = SELF();
	in_callbacks = 1;
	display_vblank_callbacks();
	if (cb_list_on() && !cb_pending(t)) { in_callbacks = 0; return 0; }   /* nothing notified: the early-out */
	__atomic_store_n(&t->cb_pending, 0, __ATOMIC_RELEASE);
	uint32_t ran = 0;
	if (!cb_list_on()) {
		for (int i = 0; i < nobjs; i++) {
			Obj *o = obj_at((uint32_t)i);
			if (!o || o->kind != CALLBACK || o->deleted || o->owner != t->uid) continue;
			pthread_mutex_lock(&o->m);
			int n = o->ncount; uint32_t arg = o->notify_arg, id = o->notifier;
			o->ncount = 0; o->notifier = 0;
			pthread_mutex_unlock(&o->m);
			if (!n) continue;
			ran++;
			__atomic_thread_fence(__ATOMIC_SEQ_CST);   /* v22: notifier's guest stores ordered before callback loads */
			if (guest_call4(c, o->func, id, (uint32_t)n, arg, o->common)) obj_delete(o);   /* nonzero: the callback deletes itself */
			__atomic_thread_fence(__ATOMIC_SEQ_CST);
		}
		in_callbacks = 0;
		return ran;
	}
	Obj *prev = 0;
	for (Obj *o = t->cb_head; o; ) {
		if (o->deleted) {   /* prune: only this thread unlinks its own list (a deleter elsewhere only sets the flag) */
			Obj *next = o->cb_next;
			if (prev) prev->cb_next = next; else t->cb_head = next;
			if (t->cb_tail == o) t->cb_tail = prev;
			o->cb_next = 0;
			o = next;
			continue;
		}
		pthread_mutex_lock(&o->m);
		int n = o->ncount; uint32_t arg = o->notify_arg, id = o->notifier;
		o->ncount = 0; o->notifier = 0;
		pthread_mutex_unlock(&o->m);
		if (n) {
			ran++;
			__atomic_thread_fence(__ATOMIC_SEQ_CST);
			if (guest_call4(c, o->func, id, (uint32_t)n, arg, o->common)) obj_delete(o);   /* nonzero: the callback deletes itself (pruned next round) */
			__atomic_thread_fence(__ATOMIC_SEQ_CST);
		}
		prev = o;
		o = o->cb_next;   /* re-read after guest code: a callback it created hangs off the tail and is reached */
	}
	in_callbacks = 0;
	return ran;
}
uint32_t kernel_check_callbacks(Cpu *c) { return run_callbacks(c); }
/* the run's end summary (main.c): every mutex and lightweight mutex held while threads wait on it -- its owner
 * and the waiters, by uid and name. A hang shows as threads parked in LockLwMutex; this names who holds the lock
 * (Killzone, 2026-10-16: the main thread and both SndStreamThreads in an in-level LockLwMutex(0x81c49a00), owner
 * unknown). Try-locks only: a summary taken while some thread sits inside an object's lock never blocks on it. */
void kernel_report_locks(void) {
	int said = 0;
	for (int i = 0; i < nobjs; i++) {
		Obj *o = obj_at((uint32_t)i);
		if (!o || (o->kind != MUTEX && o->kind != LWMUTEX) || o->deleted || !o->nwait) continue;
		if (pthread_mutex_trylock(&o->m)) continue;
		if (!said++) fprintf(stderr, "== contended locks (owner, waiters)\n");
		Thread *ow = o->count ? thread_of(o->owner) : 0;
		fprintf(stderr, "  %s %#x%s%.32s: owner %#x (%s) count %d; waiting:", o->kind == LWMUTEX ? "lwmutex" : "mutex", o->kind == LWMUTEX ? o->work : o->uid,
		        o->name[0] ? " " : "", o->name, o->count ? o->owner : 0, ow ? ow->name : o->count ? "?" : "free", o->count);
		for (Waiter *w = o->head; w; w = w->next) { Thread *t = thread_of(w->tid); fprintf(stderr, " %#x (%s)", w->tid, t ? t->name : "?"); }
		fprintf(stderr, "\n");
		pthread_mutex_unlock(&o->m);
	}
}
/* RECOMP_STALL_DUMP's per-thread evidence (main.c's watchdog): the innermost call site each
 * guest thread's code last executed (c->r[14] is the return address of its last call) -- the one
 * position marker a build without -DRECOMP_TRACE still has for a thread spinning in pure guest
 * code, which makes no imports and so leaves no other trace */
void kernel_hle_in(const char *name) { Thread *t = SELF(); if (t) t->in_hle = name; }
void kernel_report_fibers(void);
void kernel_report_pcs(void) {
	uint32_t kh = klock_held;   /* snapshot BEFORE the dump takes klock itself: after klock_take the
	                             * marker is the dump's own tid and every print would be self-report */
	klock_take();
	if (kh) fprintf(stderr, "  stall: klock HELD BY tid %#x (pre-dump snapshot)\n", kh);
	for (int i = 0; i < nthreads; i++) {
		Thread *t = &threads[i];
		if (!t->started || t->done || !t->cpu) continue;
		fprintf(stderr, "  stall: thread %d uid %#x %-16s lr %#x sp %#x r0 %#x r1 %#x r2 %#x r3 %#x r4 %#x r5 %#x r6 %#x r7 %#x r8 %#x r9 %#x r10 %#x r11 %#x r12 %#x hle %s\n",
		        i, t->uid, t->name, t->cpu->r[14], t->cpu->r[13], t->cpu->r[0], t->cpu->r[1], t->cpu->r[2], t->cpu->r[3],
		        t->cpu->r[4], t->cpu->r[5], t->cpu->r[6], t->cpu->r[7],
		        t->cpu->r[8], t->cpu->r[9], t->cpu->r[10], t->cpu->r[11], t->cpu->r[12], t->in_hle ? t->in_hle : "-");
		fprintf(stderr, "  stall: lwm-phas tid %#x ph %u\n", t->uid, t->lw_phase);
		/* Senran v15: the strand evidence the v14 log lacked -- callback/signal pending,
		 * what the thread waits on, and whether a fiber runs in its place. A notified
		 * callback (ncount > 0) whose owner never runs it, or a LoadThread ULT parked
		 * while its worker parks in WaitSignal, names the lost strand. */
		fprintf(stderr, "  stall: strand tid %#x %-16s cb_pending %d signal_pending %d signal_waiters %d wait_type %u wait_id %#x fiber %p\n",
		        t->uid, t->name, cb_pending(t), t->signal_pending, t->signal_waiters, t->wait_type, t->wait_id, (void *)t->fiber);
		fprintf(stderr, "  stall: exec tid %#x owner_strand %p owner_fiber %p epoch %llu exec_waiters %d run_caller %p sched_state %d s_owner %p/%p s_blocked %p/%p tls41 %#x tls43 %#x\n",
		        t->uid, (void *)t->exec_owner_strand, (void *)t->exec_owner_fiber,
		        (unsigned long long)t->exec_owner_epoch, t->exec_waiters, (void *)t->run_caller_strand,
		        t->s_state, (void *)t->s_owner_strand, (void *)t->s_owner_fiber,
		        (void *)t->s_blocked_strand, (void *)t->s_blocked_fiber,
		        t->tls_keys ? RD32(t->tls_keys + 4 * 0x41) : 0, t->tls_keys ? RD32(t->tls_keys + 4 * 0x43) : 0);
		fprintf(stderr, "  stall: signal_already_sent %u\n", signal_already_sent);
		for (Obj *o = t->cb_head; o; o = o->cb_next) {
			if (o->deleted || pthread_mutex_trylock(&o->m)) continue;
			if (o->ncount) fprintf(stderr, "  stall: callback uid %#x owner %#x ncount %d arg %#x notifier %#x func %#x\n",
			                       o->uid, o->owner, o->ncount, o->notify_arg, o->notifier, o->func);
			pthread_mutex_unlock(&o->m);
		}
		if (lwm_count_on) fprintf(stderr, "  stall: lwm-lookup-count tid %#x entered %llu returned %llu\n", t->uid,
		    (unsigned long long)__atomic_load_n(&t->lw_lookup_enter, __ATOMIC_RELAXED),
		    (unsigned long long)__atomic_load_n(&t->lw_lookup_return, __ATOMIC_RELAXED));
		if (!t->in_hle) {   /* N01b-12 diagnostic: the guest call-frame chain (each frame's saved lr) for threads in pure guest code */
			fprintf(stderr, "  stall: stack tid %#x", t->uid);
			for (int w = 0; w < 40; w++) fprintf(stderr, " %08x", ((uint32_t *)G(t->cpu->r[13]))[w]);
			fprintf(stderr, "\n");
		}
	}
	/* Senran v15: the registered CB sleeps (trylock: a dump must never deadlock the game) */
	if (!pthread_mutex_trylock(&cblock)) {
		for (CbSleeper *sl = cb_sleepers; sl; sl = sl->next)
			if (sl->t) fprintf(stderr, "  stall: cb-sleeper tid %#x %-16s\n", sl->t->uid, sl->t->name);
		pthread_mutex_unlock(&cblock);
	}
	/* who waits on which object, and whose it is: the blocked-while-holding chain */
	for (int i = 0; i < nobjs; i++) {
		Obj *o = obj_at((uint32_t)i);
		if (!o || o->deleted) continue;
		if ((o->kind == MUTEX || o->kind == LWMUTEX) && o->owner)
			fprintf(stderr, "  stall: mutex kind %d uid %#x work %#x HELD BY tid %#x count %d\n",
			        o->kind, o->uid, o->work, o->owner, o->count);
		if (o->m_held)
			fprintf(stderr, "  stall: o->m of kind %d uid %#x work %#x HELD BY tid %#x\n",
			        o->kind, o->uid, o->work, o->m_held);
		if (o->kind == EVF)
			fprintf(stderr, "  stall: evf uid %#x name %.31s attr %#x bits %#x init %#x nwait %d holder %#x\n",
			        o->uid, o->name, o->attr, o->bits, o->init, o->nwait, o->head ? o->head->tid : 0);
		for (Waiter *w = o->head; w; w = w->next)
			fprintf(stderr, "  stall: wait tid %#x on kind %d uid %#x owner %#x count %d bits %#x want %#x mode %#x fiber %p\n",
			        w->tid, o->kind, o->uid, o->owner, o->count, o->bits, w->bits, w->mode, (void *)w->fiber);
	}
	klock_give();
	kernel_report_fibers();
}
void kernel_notify_callback(uint32_t uid, uint32_t count, uint32_t arg) { Obj *o = by_uid(uid, CALLBACK); if (o) { cb_notify(o, 0, count, arg); obj_put(o); } }
int kernel_callback_valid(uint32_t uid) { Obj *o = by_uid(uid, CALLBACK); obj_put(o); return o != 0; }
/* sleep until a CLOCK_MONOTONIC time, running this thread's callbacks as they are notified
 * (DelayThreadCB, the display's CB waits) */
void kernel_cb_sleep(Cpu *c, uint64_t until_us) {
	Thread *t = SELF();
	for (;;) {
		if (strand_dead()) return;   /* v22 */
		uint64_t now = mono_us();
		if (until_us <= now) return;
		uint64_t left = until_us - now;
		if (in_callbacks) { int b = sched_block_begin(); usleep((useconds_t)left); if (b) sched_block_end(); return; }   /* no nesting: a plain sleep */
		/* a timed wait that may wake up to `slack` late (Windows: the system tick, plat_timedwait_slack_us) waits only the
		 * part beyond the slack; the rest goes in short precise sleeps (plat_sleep_ns), each followed by a look for
		 * callbacks. Before: a game's DelayThreadCB(200) took ~10 ms and its vblank thread's WaitVblankStartCB woke
		 * 0-30 ms apart -- Phantasy Star Nova's frames took two vblanks at 60 fps (PSN-NOVA-JP-60). */
		const uint64_t slack = plat_timedwait_slack_us();
		if (slack && left <= slack) {
			if (!cb_pending(t)) { int b = sched_block_begin(); plat_sleep_ns((left < 1000 ? left : 1000) * 1000); if (b) sched_block_end(); }
			else run_callbacks(c);
			continue;
		}
		left -= slack;
		struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
		ts.tv_sec += (time_t)(left / 1000000); ts.tv_nsec += (long)((left % 1000000) * 1000);
		if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
		pthread_cond_t *cv = wait_cv();
		pthread_mutex_lock(&cblock);
		cb_publish_locked(t, &cblock, cv);   /* Senran v15: register, or cb_wake skips this sleep when a fiber of the same thread is registered (above) */
		int b = cb_pending(t) ? 0 : sched_block_begin();
		while (!cb_pending(t) && !strand_dead() && pthread_cond_timedwait(cv, &cblock, &ts) != ETIMEDOUT) ;
		cb_publish_locked(t, 0, 0);
		t->wait_m = 0; t->wait_cv = 0;
		int pending = cb_pending(t);
		pthread_mutex_unlock(&cblock);
		if (b) sched_block_end();   /* the callbacks are guest code: they run on a slot */
		if (pending) run_callbacks(c);
	}
}
/* a *CB system call: the pending callbacks first (the kernel delivers them before the wait
 * begins), then the operation, repeated with the time left each time a callback interrupted it */
static void cb_call(Cpu *c, HleFn inner) {
	if (in_callbacks) { inner(c); return; }
	uint32_t a[4] = { c->r[0], c->r[1], c->r[2], c->r[3] };
	run_callbacks(c);
	cb_wait++;
	for (;;) {
		c->r[0] = a[0]; c->r[1] = a[1]; c->r[2] = a[2]; c->r[3] = a[3];
		inner(c);
		if (c->r[0] != E_CB_RETRY) break;
		run_callbacks(c);
	}
	cb_wait--;
}
static void h_create_callback(Cpu *c) {   /* (name, attr, function, common): owned by the calling thread */
	if (A1) { RET(E_ILLEGAL_ATTR); return; }
	if (!A2) { RET(E_ILLEGAL_ADDR); return; }
	Obj *o = new_obj(CALLBACK, A0, A1); o->owner = cur_tid; o->func = A2; o->common = A3;
	{ Thread *t = SELF();   /* Senran v11: the owner's callback list, creation order (run_callbacks) */
	  o->cb_next = 0;
	  if (t->cb_tail) t->cb_tail->cb_next = o; else t->cb_head = o;
	  t->cb_tail = o; }
	__atomic_add_fetch(&cb_linked, 1, __ATOMIC_RELAXED);
	RET(o->uid); obj_put(o);
}
static void h_delete_callback(Cpu *c) { h_delete_uid(c, CALLBACK, E_UNKNOWN_CALLBACK_ID); }
static void h_notify_callback(Cpu *c) { Obj *o = by_uid(A0, CALLBACK); uint32_t r_ = o ? cb_notify(o, cur_tid, 1, A1) : E_UNKNOWN_CALLBACK_ID; obj_put(o); RET(r_); }   /* (uid, notifyArg) */
static void h_cancel_callback(Cpu *c) { Obj *o = by_uid(A0, CALLBACK); if (!o) { RET(E_UNKNOWN_CALLBACK_ID); return; } pthread_mutex_lock(&o->m); o->ncount = 0; pthread_mutex_unlock(&o->m); obj_put(o); RET(0); }
static void h_callback_count(Cpu *c) { Obj *o = by_uid(A0, CALLBACK); uint32_t r_ = o ? (uint32_t)o->ncount : E_UNKNOWN_CALLBACK_ID; obj_put(o); RET(r_); }
static void h_check_callback(Cpu *c) { RET(run_callbacks(c)); }
static void h_callback_info(Cpu *c) {   /* (uid, *SceKernelCallbackInfo 0x3c) */
	Obj *o = by_uid(A0, CALLBACK);
	if (!o) { RET(E_UNKNOWN_CALLBACK_ID); return; }
	if (!A1 || RD32(A1) != 0x3c) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->owner); WR32(A1 + 0x2c, o->func); WR32(A1 + 0x30, o->common);
	WR32(A1 + 0x34, (uint32_t)o->ncount); WR32(A1 + 0x38, o->notify_arg);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}
static void h_wait_sema_cb(Cpu *c) { cb_call(c, h_wait_sema); }
static void h_wait_evf_cb(Cpu *c) { cb_call(c, h_wait_evf); }
static void h_wait_sevent_cb(Cpu *c) { cb_call(c, h_wait_sevent); }
static void h_lock_mutex_cb(Cpu *c) { cb_call(c, h_lock_mutex); }
static void h_lock_lwmutex_cb(Cpu *c) { cb_call(c, h_lock_lwmutex); }
static void h_wait_cond_cb(Cpu *c) { cb_call(c, h_wait_cond); }
static void h_wait_lwcond_cb(Cpu *c) { cb_call(c, h_wait_lwcond); }
static void h_wait_thread_end_cb(Cpu *c) { cb_call(c, h_wait_thread_end); }
static void h_wait_signal_cb(Cpu *c) { cb_call(c, h_wait_signal); }
static void h_delay_cb(Cpu *c) {
	uint32_t us = A0 ? A0 : 1;
	run_callbacks(c);
	thread_waits(2, 0);
	/* CRI audit: DelayThreadCB was invisible in the waits report (only the
	 * non-CB h_delay counted sleeps), so CRI's server loop read as pure CPU
	 * with 0.00 sleeps ms/frame and spin-vs-work was undecidable from the
	 * log. Count it the same way (diag only; includes any callback guest
	 * work run inside the sleep, which is the point: that work is CRI's). */
	const uint64_t ws_t0 = waitstats_on() ? waitstats_now() : 0;
	if (ws_t0) waitstats_begin(ws_t0);
	kernel_cb_sleep(c, mono_us() + us);
	if (ws_t0) waitstats_sleep(ws_t0);
	thread_waits(0, 0);
	guest_time_slept(us);
	RET(0);
}

/* ---- reader-writer locks (sceKernelCreateRWLock: name, attr, opt): any number of readers or
 * one writer; a reader may lock read again, the writer may lock write again only with attr bit 1
 * (recursive) and may also read; a new reader waits behind a queued writer (else a steady stream
 * of readers starves the writer, and under host scheduling that is a stall), a reader that
 * already holds it passes. An unlock that frees the lock grants the queue in order: the readers
 * up to the first writer, or that writer alone if it is first. Codes are the SDK's RW_LOCK ones. */
static int rw_reader(Obj *o, uint32_t tid) { for (int i = 0; i < o->nreaders; i++) if (o->readers[i].tid == tid) return i; return -1; }
static void rw_add_reader(Obj *o, uint32_t tid) {
	int i = rw_reader(o, tid);
	if (i >= 0) { o->readers[i].n++; return; }
	if (o->nreaders == o->readers_cap) { o->readers_cap = o->readers_cap ? 2 * o->readers_cap : 8; o->readers = realloc(o->readers, o->readers_cap * sizeof *o->readers); }
	o->readers[o->nreaders].tid = tid; o->readers[o->nreaders].n = 1; o->nreaders++;
}
static int rw_writer_queued(Obj *o) { for (Waiter *w = o->head; w; w = w->next) if (w->mode == 2) return 1; return 0; }
static void rw_release(Obj *o) {   /* o->m held, nobody holds the lock: grant the queue */
	prune_dead(o);
	for (Waiter *w = o->head, *n; w; w = n) {
		n = w->next;
		if (w->mode == 2) { if (!o->nreaders) { o->owner = w->tid; o->count = 1; wake(o, w, 0); break; } }   /* a writer behind granted readers keeps waiting */
		else { rw_add_reader(o, w->tid); wake(o, w, 0); }
	}
}
static uint32_t rwlock_lock(Obj *o, int write, uint32_t timeout_p, int try_only) {
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t r = 0;
	int held_read = rw_reader(o, cur_tid) >= 0;
	if (!write) {
		if (held_read || (!o->owner && !rw_writer_queued(o)) || o->owner == cur_tid) rw_add_reader(o, cur_tid);
		else if (try_only) r = E_RW_LOCK_FAILED_TO_LOCK;
		else { Waiter w = { .mode = 1 }; r = wait_on(o, &w, timeout_p, E_WAIT_DELETE, 14); }
	} else {
		if (o->owner == cur_tid) { if (o->attr & 2) o->count++; else r = E_RW_LOCK_RECURSIVE; }
		else if (held_read) { r = try_only ? E_RW_LOCK_FAILED_TO_LOCK : E_RW_LOCK_RECURSIVE; static int said; if (!try_only && !said++) fprintf(stderr, "    RWLock: thread %#x asked to write while reading (deadlock on the hardware; refused)\n", cur_tid); }
		else if (!o->owner && !o->nreaders) { o->owner = cur_tid; o->count = 1; }
		else if (try_only) r = E_RW_LOCK_FAILED_TO_LOCK;
		else { Waiter w = { .mode = 2 }; r = wait_on(o, &w, timeout_p, E_WAIT_DELETE, 14); }
	}
	pthread_mutex_unlock(&o->m);
	return r;
}
static uint32_t rwlock_unlock(Obj *o, int write) {
	pthread_mutex_lock(&o->m);
	uint32_t r = 0;
	if (write) {
		if (o->owner != cur_tid) r = E_RW_LOCK_NOT_OWNED;
		else if (!--o->count) { o->owner = 0; if (!o->nreaders) rw_release(o); }
	} else {
		int i = rw_reader(o, cur_tid);
		if (i < 0) r = E_RW_LOCK_NOT_OWNED;
		else if (!--o->readers[i].n) { o->readers[i] = o->readers[--o->nreaders]; if (!o->nreaders && !o->owner) rw_release(o); }
	}
	pthread_mutex_unlock(&o->m);
	return r;
}
static void h_create_rwlock(Cpu *c) { if (!A0) { RET(E_ILLEGAL_ADDR); return; } Obj *o = new_obj(RWLOCK, A0, A1); RET(o->uid); obj_put(o); }
static void h_delete_rwlock(Cpu *c) { h_delete_uid(c, RWLOCK, E_UNKNOWN_RW_LOCK_ID); }
static void h_lock_read_rwlock(Cpu *c) { Obj *o = by_uid(A0, RWLOCK); uint32_t r_ = o ? rwlock_lock(o, 0, A1, 0) : E_UNKNOWN_RW_LOCK_ID; obj_put(o); RET(r_); }   /* (uid, *timeout) */
static void h_lock_write_rwlock(Cpu *c) { Obj *o = by_uid(A0, RWLOCK); uint32_t r_ = o ? rwlock_lock(o, 1, A1, 0) : E_UNKNOWN_RW_LOCK_ID; obj_put(o); RET(r_); }
static void h_trylock_read_rwlock(Cpu *c) { Obj *o = by_uid(A0, RWLOCK); uint32_t r_ = o ? rwlock_lock(o, 0, 0, 1) : E_UNKNOWN_RW_LOCK_ID; obj_put(o); RET(r_); }
static void h_trylock_write_rwlock(Cpu *c) { Obj *o = by_uid(A0, RWLOCK); uint32_t r_ = o ? rwlock_lock(o, 1, 0, 1) : E_UNKNOWN_RW_LOCK_ID; obj_put(o); RET(r_); }
static void h_unlock_read_rwlock(Cpu *c) { Obj *o = by_uid(A0, RWLOCK); uint32_t r_ = o ? rwlock_unlock(o, 0) : E_UNKNOWN_RW_LOCK_ID; obj_put(o); RET(r_); }
static void h_unlock_write_rwlock(Cpu *c) { Obj *o = by_uid(A0, RWLOCK); uint32_t r_ = o ? rwlock_unlock(o, 1) : E_UNKNOWN_RW_LOCK_ID; obj_put(o); RET(r_); }
static void h_lock_read_rwlock_cb(Cpu *c) { cb_call(c, h_lock_read_rwlock); }
static void h_lock_write_rwlock_cb(Cpu *c) { cb_call(c, h_lock_write_rwlock); }
static void h_rwlock_info(Cpu *c) {   /* (uid, *SceKernelRWLockInfo 0x3c): lockCount is the writer's count, or the read holds */
	Obj *o = by_uid(A0, RWLOCK);
	if (!o) { RET(E_UNKNOWN_RW_LOCK_ID); return; }
	if (!A1 || RD32(A1) != 0x3c) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	int reads = 0, rwait = 0, wwait = 0;
	for (int i = 0; i < o->nreaders; i++) reads += o->readers[i].n;
	for (Waiter *w = o->head; w; w = w->next) { if (w->mode == 2) wwait++; else rwait++; }
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr);
	WR32(A1 + 0x2c, o->owner ? (uint32_t)o->count : (uint32_t)reads); WR32(A1 + 0x30, o->owner); WR32(A1 + 0x34, (uint32_t)rwait); WR32(A1 + 0x38, (uint32_t)wwait);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}

/* ---- message pipes (sceKernelCreateMsgPipe: name, type, attr, bufSize, opt): a byte stream of
 * bufSize bytes. Send/Receive(uid, buf, size, waitMode, *result, *timeout) move as much as fits
 * at once (ASAP, mode bit 0 clear) or all of it (FULL, bit 0 set), waiting otherwise; the Try
 * forms and mode bit 4 (DONT_WAIT) return MSG_PIPE_FULL/EMPTY instead; mode bit 8 (DONT_REMOVE)
 * peeks. *result gets the bytes moved. Senders go in order and receivers in order (a later FULL
 * sender can't overtake an earlier one: messages stay whole), each side's queue head served
 * first; a transfer by one side grants the other's waiters. Cancel wakes every waiter with
 * WAIT_CANCEL and counts them. */
#define PIPE_SENDER 0x10000u   /* in a waiter's mode, above the wait-mode bits */
static int pipe_try(Obj *o, int send, uint32_t buf, int size, uint32_t mode, uint32_t result_p) {   /* o->m held -> bytes moved, or -1: must wait */
	int avail = send ? o->cap - o->used : o->used;
	int n = (mode & 1) ? (avail >= size ? size : 0) : (avail < size ? avail : size);
	if (!n && size) return -1;
	for (int i = 0; i < n; i++) {
		if (send) o->ring[(o->rpos + o->used + i) % o->cap] = RD8(buf + (uint32_t)i);
		else WR8(buf + (uint32_t)i, o->ring[(o->rpos + i) % o->cap]);
	}
	if (send) o->used += n;
	else if (!(mode & 0x100)) { o->rpos = (o->rpos + n) % o->cap; o->used -= n; }
	if (result_p) WR32(result_p, (uint32_t)n);
	return n;
}
static void pipe_grant(Obj *o) {   /* o->m held: waiters whose request now fits, each side in queue order, until neither side can move */
	prune_dead(o);
	for (int progress = 1; progress; ) {
		progress = 0;
		int sblocked = 0, rblocked = 0;
		for (Waiter *w = o->head, *n; w; w = n) {
			n = w->next;
			int send = (w->mode & PIPE_SENDER) != 0;
			if (send ? sblocked : rblocked) continue;
			if (pipe_try(o, send, w->out, (int)w->bits, w->mode & 0xffff, w->udata) >= 0) { wake(o, w, 0); progress = 1; }
			else if (send) sblocked = 1; else rblocked = 1;
		}
	}
}
static uint32_t pipe_xfer(Obj *o, int send, uint32_t buf, uint32_t size, uint32_t mode, uint32_t result_p, uint32_t timeout_p, int try_only) {
	if (size > (uint32_t)o->cap) return E_ILLEGAL_SIZE;
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	uint32_t r = 0;
	int queued = 0;   /* a waiter of my side ahead of me: I queue behind it */
	for (Waiter *w = o->head; w; w = w->next) if (((w->mode & PIPE_SENDER) != 0) == send) { queued = 1; break; }
	if (!queued && pipe_try(o, send, buf, (int)size, mode, result_p) >= 0) pipe_grant(o);
	else if (try_only || (mode & 0x10)) r = send ? E_MSG_PIPE_FULL : E_MSG_PIPE_EMPTY;
	else { Waiter w = { .mode = (send ? PIPE_SENDER : 0) | (mode & 0xffff), .bits = size, .out = buf, .udata = result_p }; r = wait_on(o, &w, timeout_p, E_WAIT_DELETE, 13); }
	pthread_mutex_unlock(&o->m);
	return r;
}
static void h_create_msgpipe(Cpu *c) {   /* (name, type, attr, bufSize, opt) */
	if (!A0) { RET(E_ILLEGAL_ADDR); return; }
	if (!A3 || A3 > (64u << 20)) { RET(E_ILLEGAL_SIZE); return; }
	Obj *o = new_obj(MSGPIPE, A0, A2); o->cap = (int)A3; o->ring = malloc(A3); RET(o->uid); obj_put(o);
}
static void h_delete_msgpipe(Cpu *c) { h_delete_uid(c, MSGPIPE, E_UNKNOWN_MSG_PIPE_ID); }
static void h_send_msgpipe(Cpu *c) { Obj *o = by_uid(A0, MSGPIPE); uint32_t r_ = o ? pipe_xfer(o, 1, A1, A2, A3, STK(0), STK(1), 0) : E_UNKNOWN_MSG_PIPE_ID; obj_put(o); RET(r_); }
static void h_receive_msgpipe(Cpu *c) { Obj *o = by_uid(A0, MSGPIPE); uint32_t r_ = o ? pipe_xfer(o, 0, A1, A2, A3, STK(0), STK(1), 0) : E_UNKNOWN_MSG_PIPE_ID; obj_put(o); RET(r_); }
static void h_trysend_msgpipe(Cpu *c) { Obj *o = by_uid(A0, MSGPIPE); uint32_t r_ = o ? pipe_xfer(o, 1, A1, A2, A3, STK(0), 0, 1) : E_UNKNOWN_MSG_PIPE_ID; obj_put(o); RET(r_); }   /* (uid, buf, size, mode, *result) */
static void h_tryreceive_msgpipe(Cpu *c) { Obj *o = by_uid(A0, MSGPIPE); uint32_t r_ = o ? pipe_xfer(o, 0, A1, A2, A3, STK(0), 0, 1) : E_UNKNOWN_MSG_PIPE_ID; obj_put(o); RET(r_); }
static void h_send_msgpipe_cb(Cpu *c) { cb_call(c, h_send_msgpipe); }
static void h_receive_msgpipe_cb(Cpu *c) { cb_call(c, h_receive_msgpipe); }
static void h_cancel_msgpipe(Cpu *c) {   /* (uid, *sendersCancelled, *receiversCancelled) */
	Obj *o = by_uid(A0, MSGPIPE);
	if (!o) { RET(E_UNKNOWN_MSG_PIPE_ID); return; }
	pthread_mutex_lock(&o->m);
	prune_dead(o);
	int ns = 0, nr = 0;
	while (o->head) { if (o->head->mode & PIPE_SENDER) ns++; else nr++; wake(o, o->head, E_WAIT_CANCEL); }
	pthread_mutex_unlock(&o->m);
	if (A1) WR32(A1, (uint32_t)ns);
	if (A2) WR32(A2, (uint32_t)nr);
	obj_put(o); RET(0);
}
static void h_msgpipe_info(Cpu *c) {   /* (uid, *SceKernelMppInfo 0x3c) */
	Obj *o = by_uid(A0, MSGPIPE);
	if (!o) { RET(E_UNKNOWN_MSG_PIPE_ID); return; }
	if (!A1 || RD32(A1) != 0x3c) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	int ns = 0, nr = 0;
	for (Waiter *w = o->head; w; w = w->next) { if (w->mode & PIPE_SENDER) ns++; else nr++; }
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr);
	WR32(A1 + 0x2c, (uint32_t)o->cap); WR32(A1 + 0x30, (uint32_t)(o->cap - o->used)); WR32(A1 + 0x34, (uint32_t)ns); WR32(A1 + 0x38, (uint32_t)nr);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}

/* ---- fibers (SceFiber, libfiber.suprx on the console). A fiber is a coroutine of a thread:
 * sceFiberRun hands the thread's control to it (its entry(argOnInitialize, argOnRun) the first
 * time, or back to the instruction after the sceFiberReturnToThread/sceFiberSwitch it last left
 * by), sceFiberReturnToThread hands control back to the thread, sceFiberSwitch to another fiber
 * directly; exactly one of the thread and its fibers runs at a time, and the fiber runs AS the
 * thread (its uid, its TLS). libfiber itself can't be recompiled: its switch resumes in the middle
 * of a function, which the recompiled C cannot do -- so a fiber here is a host thread of its own,
 * over its own Cpu and the guest stack the game supplied, parked on a handoff while it isn't the
 * one running: the same way the host runs ULT ulthreads. A fiber with no context (addrContext 0)
 * starts from its entry at every Run, as the SDK's does; its stack is its OWN private guest
 * memory (P0c-3): the game cannot observe a context-less fiber's stack location (sceFiberInfo
 * reports addrContext/sizeContext 0), and the runtime's old placement -- a 512-byte carve below
 * the caller's sp -- put the fiber's frames inside a neighbouring strand's live stack region,
 * where a concurrent chain clobbered its saved registers (P0c-1: the phantom parent-set wrote
 * from a smashed saved r4; measured p0c1fu1/run-3 seq 15372-15448). The game's SceFiber (128
 * bytes it owns) holds a tag and the host object's address. */
enum { F_INIT, F_RUNNING, F_SUSPENDED };   /* Fiber.state (v75: uint8_t in the struct) */
typedef struct Fiber {
	struct Fiber *next, *hash_next;   /* v22: hash by guest address, so re-init kill is not a full list scan (combat spawns ~120k fibers) */
	Thread *thread;                   /* the thread it runs under: its identity */
	uintptr_t host_strand;            /* Senran v23: its host thread, once started (exec/slot ownership) */
	const char *name;                 /* v75: interned (fiber_name_intern), not 32 B a slot: names repeat (CThread/Cast_...), the table is capped */
	pthread_cond_t *cv;               /* v75: pooled cond (fiber_cv_pool), not 48 B a slot: returned at unregister, when no strand waits on it */
	uint32_t addr;                    /* the guest SceFiber */
	uint32_t entry, arg_init, ctx, ctx_size;
	uint32_t run_arg, run_arg_p;      /* the argOnRun handed to it by the Run/Switch resuming it, and where it asked for it to be written */
	uint32_t sp0, priv_sp0;           /* sp0: a context-less fiber's stack top (or an attach context's); priv_sp0: its private context-less stack (bump-allocated guest memory) */
	/* v75 (RAM): the flags packed -- a dead incarnation's slot is retained for
	 * identity (never reused, v49 recycling stays off), so the slot size IS
	 * the residual linear slope: 192 B -> 96 B halves it. dead/finalize are
	 * read/stored atomically (fiber_dead/fiber_kill_locked); uint8 atomics
	 * are lock-free on arm64/x86-64 and every other access is a plain
	 * compare/assign of 0/1 (state: F_INIT/F_RUNNING/F_SUSPENDED). */
	uint8_t state;
	uint8_t started, go, finalize;    /* started: it has a host thread; go: it may run; finalize: it must end */
	uint8_t dead, ended;              /* Senran v22: dead = incarnation killed (clone/re-init/finalize/restart over it): its strand must consume no wake/grant and resume no guest code. ended = entry returned (contextful): resuming it would park the caller forever */
	uint8_t registered;               /* on fiber_list/hash (unregister is idempotent) */
	uint8_t parked, restart;          /* v73: parked in fiber_park (safe to restart in place); restart: next wake re-enters the entry fresh instead of resuming */
	uint8_t cached;                   /* v76: finalized but kept (same guest address only) for re-init revival; dead=1 while cached, finalize=0 so a parked strand stays parked */
	/* Senran v73 (RAM): no Cpu here. A dead incarnation's struct is never reused (identity),
	 * and combat makes ~100k incarnations a minute, so the 352-byte Cpu was most of the
	 * slab growth (v72: 964k fibers, 942 slabs, RSS 1.83 GB). The Cpu lives on the fiber's
	 * own host-thread stack in fiber_main instead; cur_fiber_cpu below is that thread's. */
} Fiber;
static __thread Cpu *cur_fiber_cpu;
static __thread jmp_buf fiber_restart_jb; static __thread int fiber_restart_armed;   /* v73: fiber_main's restart landing pad */
static int fiber_restart_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FIBER_RESTART"); v = !e || (*e && *e != '0'); } return v; }   /* v73: this strand's Cpu (fiber_main's stack), for the watch trace */
#define FIBER_TAG 0x52424946u   /* 'FIBR' at +0 of the game's SceFiber; the Fiber's address at +8 */
static pthread_mutex_t flock = PTHREAD_MUTEX_INITIALIZER;
static Fiber *fiber_list;
/* Senran v47 (RAM): fibers are never host-freed (stale fiber_of pointers, identity checks in
 * waiters/exec ownership) and combat clones one per context-less Run, so they get the same
 * dense-slab treatment as Objs: a fresh slab slot per incarnation, never reused.
 * v53 bisect: v49's recycling (refcount + generation identity + quarantine FIFO) is REVERTED
 * wholesale -- it is a force-close suspect (v48 safe, v50/v51 assert libult Waiter.h:51, v52
 * shell-v51+libmain-v48 safe). Kernel lifecycle/identity here is v48 behaviour again: pointer
 * identity is incarnation identity, a dead incarnation is unregistered when its strand
 * exits (v67: v53 dropped those v48 exits and the registry grew unbounded), no
 * signal_kick after a clone, no fiber_kill on thread exit. The known cost is
 * back too: fiber structs accumulate (~1.5 GB over Nelliel's long v48 session) -- that RAM
 * plateau is accepted for this bisect and must not be re-fixed until the crash is isolated.
 * kernel_fiber_stats stays as a diagnostic only (once-a-minute gpu mem line): recycled/
 * quarantine/deferred are pinned 0, which is itself the in-log proof recycling is off.
 * flock held for all of it. */
static Fiber *fiber_slab; static int fiber_slab_left, fiber_slab_n, fiber_live_n;
static uint64_t fiber_created_n;
/* Senran v75 (instrumentation): which path churns incarnations. v74 slabs grew
 * 1:1 with fibers created despite restart-in-place, so either restart rarely
 * hits (clone_cross: same fiber re-Run under another guest Thread, the v74
 * exclusion; clone_unparked: same thread but the strand was blocked in an HLE
 * wait / dead / restart off) or the churn is fresh fiber_init/attach-blank
 * per job (libult init+run+finalize), which restart can never help. Cheap
 * relaxed atomics, always on, read by the gpu mem line. */
static uint64_t fibpath_restart_n, fibpath_clone_cross_n, fibpath_clone_unparked_n, fibpath_init_n, fibpath_attach_n, fibpath_reuse_n;
static int fiber_cached_n;   /* v76: finalized fibers kept for same-address re-init (cap below) */
void kernel_fiber_path_stats(uint64_t *restart, uint64_t *clone_cross, uint64_t *clone_unparked, uint64_t *init, uint64_t *attach, uint64_t *reuse, int *cached) {
	*restart = __atomic_load_n(&fibpath_restart_n, __ATOMIC_RELAXED);
	*clone_cross = __atomic_load_n(&fibpath_clone_cross_n, __ATOMIC_RELAXED);
	*clone_unparked = __atomic_load_n(&fibpath_clone_unparked_n, __ATOMIC_RELAXED);
	*init = __atomic_load_n(&fibpath_init_n, __ATOMIC_RELAXED);
	*attach = __atomic_load_n(&fibpath_attach_n, __ATOMIC_RELAXED);
	*reuse = __atomic_load_n(&fibpath_reuse_n, __ATOMIC_RELAXED);
	*cached = __atomic_load_n(&fiber_cached_n, __ATOMIC_RELAXED);
}
static int fiber_init_reuse_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FIBER_INIT_REUSE"); v = !e || (*e && *e != '0'); } return v; }   /* v76 kill switch: =0 is v75 (fresh slab + host thread per init) */
uint64_t kernel_fiber_count(void) { return __atomic_load_n(&fiber_created_n, __ATOMIC_RELAXED); }   /* incarnations ever made (v47 mem log) */
void kernel_fiber_stats(uint64_t *created, uint64_t *recycled, int *live, int *quarantine, int *slabs, uint64_t *deferred) {
	*created = __atomic_load_n(&fiber_created_n, __ATOMIC_RELAXED);
	*recycled = 0;   /* v53: recycling reverted (see above) */
	*live = __atomic_load_n(&fiber_live_n, __ATOMIC_RELAXED);
	*quarantine = 0;
	*slabs = __atomic_load_n(&fiber_slab_n, __ATOMIC_RELAXED);
	*deferred = 0;
}
static int fiber_dead(Fiber *f) { return __atomic_load_n(&f->dead, __ATOMIC_ACQUIRE) || __atomic_load_n(&f->finalize, __ATOMIC_ACQUIRE); }
/* v75: fiber names interned -- distinct names are few (CThread, Cast_*_Thread,
 * ...), each kept once in a 32-byte zero-padded buffer (h_fiber_info copies 32).
 * Capped: past the cap a shared overflow name is used, so the table is bounded
 * whatever the guest does. flock held by every caller (fiber_init). */
#define FIBER_NAME_CAP 512
static char *fiber_names[FIBER_NAME_CAP]; static int nfiber_names;
static const char *fiber_name_intern(const char *name) {   /* flock held */
	char buf[32]; snprintf(buf, sizeof buf, "%s", name ? name : "");
	for (int i = 0; i < nfiber_names; i++) if (!strcmp(fiber_names[i], buf)) return fiber_names[i];
	if (nfiber_names >= FIBER_NAME_CAP) { static const char overflow[32] = "fiber"; return overflow; }
	char *keep = calloc(1, 32); if (!keep) { static const char oom[32] = "fiber"; return oom; }
	memcpy(keep, buf, strlen(buf) + 1);
	fiber_names[nfiber_names++] = keep;
	return keep;
}
/* v75: the park cond pooled, flock-guarded like every cv use (kill broadcast,
 * park wait, resume broadcast all hold flock, and a cond returns here only at
 * unregister -- strand exit or never-started finalize -- when its only waiter
 * is gone and the incarnation is dead, so no later kill can broadcast it:
 * every kill caller checks fiber_dead first). Pool size is bounded by live
 * incarnations. This is cond-object reuse like the strand pool, NOT Fiber
 * struct recycling: identity, registration and the 5 dead-strand unregisters
 * are exactly v74. */
static pthread_cond_t *fiber_cv_pool;   /* free list through the cond's first word (re-init on reuse) */
static Fiber *fiber_alloc_locked(void) {   /* flock held; a fresh zeroed slab slot, never a reused struct (v48) */
	__atomic_add_fetch(&fiber_created_n, 1, __ATOMIC_RELAXED);
	if (!fiber_slab_left) { fiber_slab = calloc(1024, sizeof *fiber_slab); fiber_slab_left = 1024; fiber_slab_n++; }
	Fiber *f = &fiber_slab[--fiber_slab_left];
	f->cv = fiber_cv_pool;
	if (f->cv) fiber_cv_pool = *(pthread_cond_t **)f->cv; else f->cv = malloc(sizeof *f->cv);
	pthread_cond_init(f->cv, 0);
	return f;
}
#define FIBER_HASH 8192
static Fiber *fiber_hash[FIBER_HASH];
static unsigned fiber_hash_of(uint32_t addr) { return (addr >> 3) & (FIBER_HASH - 1); }
static void fiber_register_locked(Fiber *f) {
	f->next = fiber_list; fiber_list = f;
	unsigned h = fiber_hash_of(f->addr); f->hash_next = fiber_hash[h]; fiber_hash[h] = f;
	f->registered = 1; fiber_live_n++;
}
static void fiber_unregister_locked(Fiber *f) {
	if (!f->registered) return;
	f->registered = 0; fiber_live_n--;
	if (f->cv) { *(pthread_cond_t **)f->cv = fiber_cv_pool; fiber_cv_pool = f->cv; f->cv = 0; }   /* v75: no waiter survives unregister (see pool above) */
	Fiber **pp = &fiber_list; while (*pp && *pp != f) pp = &(*pp)->next; if (*pp) *pp = f->next; f->next = 0;
	pp = &fiber_hash[fiber_hash_of(f->addr)]; while (*pp && *pp != f) pp = &(*pp)->hash_next; if (*pp) *pp = f->hash_next; f->hash_next = 0;
}
/* v67: v48 unregistered a dead incarnation when its strand exited (fiber_park
 * finalize, kernel_fiber_dead_exit, Return/Switch/Attach zombie exits) -- the
 * v53 manual revert dropped those calls, so fiber_list/hash grew by every
 * incarnation ever made (v66 log: fiblive == fibers created, 185k by frame
 * 2710) and every list/hash walk under flock (thread_kill_strands,
 * fiber_kill_at_locked, finalize unregister) got slower all session: frames
 * arrived late and quantised to vblank. Restoring the v48 exits keeps the
 * registry bounded by live incarnations. The struct itself is still never
 * freed or reused (slab, v47/v53), so stale pointers stay valid. */
static void fiber_unregister(Fiber *f) {
	pthread_mutex_lock(&flock);
	fiber_unregister_locked(f);
	pthread_mutex_unlock(&flock);
}
/* cur_fiber is declared with the thread state above (wait_on needs the strand identity) */
static Fiber *fiber_of(uint32_t addr) {
	if (!addr || (addr & 7) || RD32(addr) != FIBER_TAG) return 0;
	return (Fiber *)(uintptr_t)RD64(addr + 8);
}
static pthread_cond_t *thread_fcv(Thread *t);
/* flock held: kill an incarnation. Its parked strand exits in fiber_park; a strand blocked in an
 * HLE wait aborts privately (wait_on/WaitSignal check dead; grants prune it first), and the
 * dispatch boundary exits it before guest code resumes. The Fiber is never freed: a handler may
 * already hold the pointer from fiber_of before taking flock (UAF in the old finalize/free). */
static void fiber_sever_locked(Fiber *f, int handback) {   /* flock held: drop every ownership record naming f (kill and v76 cache share this) */
	if (f->thread && f->thread->exec_fiber == f) {
		f->thread->exec_fiber = 0;
		/* the strand parked in FiberRun for this incarnation must not park forever: hand the
		 * channel back (arg 0) so the thread can run the new incarnation */
		if (handback && f->thread->run_active && !f->thread->fgo) { f->thread->fret_arg = 0; f->thread->fgo = 1; pthread_cond_broadcast(thread_fcv(f->thread)); }
	}
	/* v23: a killed token owner hands the token to the FiberRun caller (handback) or
	 * releases it; the slot owner identity follows, the slot state itself is left for
	 * the next owner's gate to claim (BLOCKED) or inherit (RUN, via fiber_resume). */
	if (f->thread && __atomic_load_n(&f->thread->exec_owner_fiber, __ATOMIC_ACQUIRE) == f) {
		if (handback && f->thread->run_active && f->thread->run_caller_strand) {
			exec_transfer(f->thread, f->thread->run_caller_strand, 0);
			f->thread->s_owner_strand = f->thread->run_caller_strand; f->thread->s_owner_fiber = 0;
		} else {
			exec_clear(f->thread);
			if (f->thread->s_owner_fiber == f) { f->thread->s_owner_strand = 0; f->thread->s_owner_fiber = 0; }
		}
	}
	if (f->thread && f->thread->fiber == f) f->thread->fiber = 0;
	if (f->thread && f->thread->s_blocked_fiber == f) { f->thread->s_blocked_fiber = 0; f->thread->s_blocked_strand = 0; }
}
static void fiber_kill_locked(Fiber *f, int handback) {
	__atomic_store_n(&f->dead, 1, __ATOMIC_SEQ_CST);
	f->finalize = 1; f->go = 0;
	if (f->cv) pthread_cond_broadcast(f->cv);
	fiber_sever_locked(f, handback);
}
static void signal_kick(void) { klock_take(); pthread_cond_broadcast(&kcond); klock_give(); }   /* wake WaitSignal zombies so they abort; not a signal: they recheck dead and consume nothing */
/* flock held: a context-less fiber starts over: clone a fresh incarnation, kill the old one
 * (parked or blocked -- either way it can no longer consume a wake meant for the new one) */
static Fiber *fiber_clone_locked(Fiber *old) {
	Fiber *f = fiber_alloc_locked();
	/* v53/v48: the guest-visible incarnation (addr/entry/ctx/name/cpu/private stack) is the
	 * old one's; the fresh struct gets its own cv (the old strand may still wait on its own). */
	pthread_cond_t *cv = f->cv;   /* v75: the pooled cond fiber_alloc_locked gave it, kept across the copy */
	*f = *old; f->next = 0; f->hash_next = 0; f->registered = 0; f->cv = cv;
	/* v24: a clone is a NEW incarnation on a not-yet-started host thread: it must not
	 * inherit the dead incarnation's host_strand (fiber_resume would transfer the exec
	 * token/slot to a strand that will never run it, and strand-keyed clears missed). */
	f->host_strand = 0;
	f->started = f->go = f->finalize = f->dead = f->ended = 0; f->parked = f->restart = 0;
	fiber_register_locked(f);
	WR64(f->addr + 8, (uint64_t)(uintptr_t)f);
	fiber_kill_locked(old, 1);
	return f;
}
/* Senran v73 (RAM): a context-less fiber starting over used to clone a fresh
 * incarnation + host thread every Run/Switch and kill the old one -- combat made
 * ~100k incarnations/minute, dead structs were never reused (identity), and RSS
 * climbed without bound (v72: 964k fibers, 1.83 GB). When the old strand is parked
 * in fiber_park (the normal Return/Switch suspension), restart it IN PLACE instead:
 * same struct, same host thread, identity unchanged, no new slab slot. fiber_park
 * longjmps back to fiber_main, which re-inits the Cpu and re-enters the entry --
 * exactly the fresh start a clone gave, minus the churn. A strand blocked in an HLE
 * wait cannot be unwound safely, so that case still clones+kills as before.
 * RECOMP_FIBER_RESTART=0 restores clone-every-time. */
static Fiber *fiber_restart_or_clone_locked(Fiber *f, Thread *t) {
	/* v74: restart ONLY under the same guest Thread. Cross-thread steal must clone+kill
	 * (v72): identity reuse there left the old Run caller parked and the target in
	 * F_RUNNING, so libult's sceFiberSwitch returned E_FIBER_STATE (0x80590006) and
	 * WorkerThread.cpp:109 asserted at boot (v73 crash, deterministic x2). Combat
	 * churn is same-thread, so the RAM saving is retained. */
	if (fiber_restart_on() && f->started && f->parked && !fiber_dead(f) && !f->finalize
	    && (!f->thread || f->thread == t)) {
		__atomic_add_fetch(&fibpath_restart_n, 1, __ATOMIC_RELAXED);   /* v75 */
		f->restart = 1; f->ended = 0;
		return f;
	}
	/* v75: name the clone reason -- cross-thread (v74 exclusion) vs the rest */
	if (f->thread && f->thread != t) __atomic_add_fetch(&fibpath_clone_cross_n, 1, __ATOMIC_RELAXED);
	else __atomic_add_fetch(&fibpath_clone_unparked_n, 1, __ATOMIC_RELAXED);
	return fiber_clone_locked(f);
}
/* flock held: kill every live fiber incarnation registered at this guest address (re-init or
 * attach over a struct whose old strand may still be blocked in a wait) */
static void fiber_kill_at_locked(uint32_t addr, Fiber *except) {
	for (Fiber *f = fiber_hash[fiber_hash_of(addr)], *next; f; f = next) {
		next = f->hash_next;   /* unregistering a never-started one rewrites its links */
		if (f->addr == addr && f != except && !fiber_dead(f)) fiber_kill_locked(f, 1);   /* v67: unregistered when its strand exits, as v48 */
	}
}
static pthread_cond_t *thread_fcv(Thread *t) { if (!t->fcv) { t->fcv = malloc(sizeof *t->fcv); pthread_cond_init(t->fcv, 0); } return t->fcv; }   /* flock held */
static void fiber_identity(Fiber *f) {   /* the fiber's host thread is the thread it runs under: uid, TLS (sceKernelGetThreadId, errno, ...) */
	Thread *t = f->thread;
	cur_tid = t->uid; cur_thread = t == &main_thread ? 0 : t; recomp_tpidruro = t->tls; cur_fiber = f; my_fiber_name = f->name;
	my_fiber_addr = f->addr; f->host_strand = my_strand();
	/* v24: this incarnation's real strand into the owner records fiber_resume filled
	 * with 0 (fresh/clone) -- only where this Fiber is the recorded owner. */
	if (__atomic_load_n(&t->exec_owner_fiber, __ATOMIC_ACQUIRE) == f)
		__atomic_store_n(&t->exec_owner_strand, my_strand(), __ATOMIC_RELEASE);
	if (t->s_owner_fiber == f) t->s_owner_strand = my_strand();
	if (t->tls_keys) WR32(t->tls_keys + 4 * 0x41, f->addr);   /* v23: TLS 0x41 = running fiber */
}
static void fiber_park(Fiber *f) {   /* flock held: until a Run/Switch resumes it; a finalize ends the host thread (its guest stack is abandoned) */
	extern __thread uint32_t recomp_switch_seq; extern __thread int recomp_excl_valid; extern __thread int recomp_excl_drop_reason;
	recomp_switch_seq++;   /* P0b diag: a fiber context switch -- rt.h's staleness check flags an strex that succeeds across it (the firmware's monitor would have been cleared) */
	recomp_excl_valid = 0; recomp_excl_drop_reason = 3;   /* P0b-2 fix B: the firmware's exclusive monitor does not survive a context switch (fiber or thread) -- a strex after this park must fail and its loop retry (monitor_test case 3 fail-before/pass-after) */
	f->parked = 1;
	while (!f->go && !f->finalize) pthread_cond_wait(f->cv, &flock);
	f->parked = 0;
	f->go = 0;
	if (f->finalize) { pthread_mutex_unlock(&flock); exec_clear_if_owner(f->thread); sched_dead_strand_exit(); fiber_unregister(f); pthread_exit(0); }   /* v67: v48 strand-exit unregister restored */
	thread_place_fiber(f->name);   /* vc203: parked job strand off little cores before guest code (repeat = pointer compare) */
	if (f->restart) {   /* v73: fresh entry on this same strand; flock released here, the caller's unlock/RET is abandoned with its frame */
		f->restart = 0;
		/* v74: mimic a fresh host thread (clone): stale TLS 0x43 of the previous
		 * incarnation must not overwrite the caller's current-ULT pointer at the
		 * exec gate; same for sched depth / callback wait state. */
		my_tls43_valid = 0; my_sched_depth = 0; cb_wait = in_callbacks = 0; kernel_hle_in(0);
		pthread_mutex_unlock(&flock);
		if (fiber_restart_armed) longjmp(fiber_restart_jb, 1);
		pthread_exit(0);
	}
	fiber_identity(f);
	tls_restore_strand(f->thread);   /* v23: this strand's 0x41/0x43 again */
	if (f->run_arg_p) WR32(f->run_arg_p, f->run_arg);
}
static void *fiber_main(void *p) {
	Fiber *f = p;
	{ char nm[16]; snprintf(nm, sizeof nm, "%s", f->name);
#ifdef __APPLE__
	  pthread_setname_np(nm);
#else
	  pthread_setname_np(pthread_self(), nm);
#endif
	  if (waitstats_on()) waitstats_name(f->name);
	}
	thread_place_fiber(f->name);   /* vc203: job fiber strand placement (Dynamic 2-big only) */
	plat_thread_guard();
	recomp_runfast();
restart_entry:   /* v73: a context-less restart longjmps here from fiber_park (flock already released there) */
	recomp_runfast();   /* v74: FPCR per incarnation, as a fresh host thread */
	fiber_restart_armed = 1;
	(void)setjmp(fiber_restart_jb);
	pthread_mutex_lock(&flock);
	fiber_identity(f);
	Cpu cpu_local; Cpu *c = &cpu_local; cur_fiber_cpu = c;   /* v73: on this host thread's stack, not in the slab struct */
	memset(c, 0, sizeof *c);
	c->r[0] = f->arg_init; c->r[1] = f->run_arg;
	c->r[13] = f->ctx ? (f->ctx + f->ctx_size) & ~7u : f->sp0; c->r[14] = 0xfffffffe; c->fpscr = 0x03000000;
	{ static int flog = -1; if (flog < 0) { const char *e = getenv("RECOMP_LOG_FIBER"); flog = e && *e && *e != '0'; }   /* Senran v3: combat spawns ~120k fibers a session (CThread/Cast/Effect); logging each start under flock stalls fiber ops -- opt-in only */
	  /* v23: rate-limited (first 200 starts, then every 5000th) so RECOMP_LOG_FIBER=1 can ship in a
	   * diagnostic build without the v13 log flood / flock stall. */
	  static uint64_t fstarts; uint64_t fs = __atomic_add_fetch(&fstarts, 1, __ATOMIC_RELAXED);
	  if (flog && (fs <= 200 || fs % 5000 == 0)) fprintf(stderr, "    fiber #%llu '%s' start addr %#x ctx %#x+%#x sp0 %#x sp %#x\n", (unsigned long long)fs, f->name, f->addr, f->ctx, f->ctx_size, f->sp0, c->r[13]); }
	pthread_mutex_unlock(&flock);
	kernel_exec_gate();   /* v23: token + slot claim + this strand's TLS 0x41/0x43 before guest code */
	extern GuestFn guest_lookup(uint32_t a);
	GuestFn fn = guest_lookup(f->entry & ~1u);
	if (fn) fn(c); else fprintf(stderr, "fiber '%s': entry %#x is not recompiled code\n", f->name, f->entry);
	/* an entry that returns: the SDK forbids it (a fiber ends by returning to its thread); hand control back so the thread isn't lost */
	fprintf(stderr, "fiber '%s' returned from its entry %#x (the SDK requires sceFiberReturnToThread)\n", f->name, f->entry);
	pthread_mutex_lock(&flock);
	Thread *t = f->thread;
	f->state = F_SUSPENDED; f->ended = 1; f->run_arg_p = 0;
	if (!fiber_dead(f)) { t->fiber = 0; if (t->exec_fiber == f) t->exec_fiber = 0; t->fret_arg = 0; t->fgo = 1; pthread_cond_broadcast(thread_fcv(t));
		tls_save43(t);   /* v23: token + slot back to the FiberRun caller */
		if (t->run_caller_strand) { exec_transfer(t, t->run_caller_strand, 0); t->s_owner_strand = t->run_caller_strand; t->s_owner_fiber = 0; }
		else exec_clear_if_owner(t); }
	fiber_park(f);   /* a later resume of an ended contextful fiber is refused in the handlers; context-less restarts in place (v73) */
	pthread_mutex_unlock(&flock);
	goto restart_entry;
}
static int fiber_resume(Fiber *f, Thread *t, uint32_t arg) {   /* flock held: f runs under t, told arg; 0 ok */
	if (fiber_dead(f) || (f->ended && f->ctx)) return -1;   /* v22: never resume a killed/ended incarnation (the caller would park forever) */
	if (f->thread && f->thread != t && __atomic_load_n(&f->thread->exec_owner_fiber, __ATOMIC_ACQUIRE) == f)
		exec_clear(f->thread);   /* v23: resumed under another Thread: the old Thread's token is released */
	f->thread = t; f->run_arg = arg; f->state = F_RUNNING; t->fiber = f; t->exec_fiber = f;   /* one execution owner of the handoff */
	/* v23: execution token + scheduler-slot ownership move to the fiber strand; the
	 * caller parks (FiberRun) or suspends (Switch) and must not run guest code. The
	 * slot state itself is inherited (RUN) or claimed at the fiber's gate (BLOCKED
	 * left by a killed incarnation). */
	exec_transfer(t, f->host_strand, f);
	t->s_owner_strand = f->host_strand; t->s_owner_fiber = f;
	(void)tls_keys_of(t);
	WR32(t->tls_keys + 4 * 0x41, f->addr);
	if (f->started) { f->go = 1; pthread_cond_broadcast(f->cv); return 0; }
	f->started = 1;
	pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 16u << 20); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
	pthread_t th; int e = pthread_create(&th, &at, fiber_main, f);
	if (e) { fprintf(stderr, "fiber '%s': pthread_create failed %d\n", f->name, e); f->started = 0; f->state = F_SUSPENDED; t->fiber = 0; t->exec_fiber = 0; exec_clear(t); return -1; }
	return 0;
}
/* Senran v22: thread restart/exit kills every other fiber incarnation of the thread and bumps
 * its epoch, so a strand left blocked in a wait by the old incarnation can neither consume the
 * new incarnation's wake/grant nor corrupt its signal registry. */
static void thread_kill_strands(Thread *t, Fiber *except) {
	__atomic_add_fetch(&t->epoch, 1, __ATOMIC_SEQ_CST);
	pthread_mutex_lock(&flock);
	for (Fiber *f = fiber_list, *next; f; f = next) {
		next = f->next;
		if (f->thread == t && f != except && !fiber_dead(f)) fiber_kill_locked(f, 0);   /* v67: unregistered when its strand exits, as v48 */
	}
	pthread_mutex_unlock(&flock);
	signal_kick();
}
static void fiber_thread_exits(void) {   /* h_exit_thread on a fiber's host thread: the thread's own host thread, parked in h_fiber_run, ends too */
	Fiber *f = cur_fiber;
	if (!f) return;
	Thread *t = f->thread;
	thread_kill_strands(t, f);
	exec_clear(t);   /* v23: the Thread ends; no strand keeps its token */
	pthread_mutex_lock(&flock);
	/* v53: no fiber_kill here -- v49 added it, v48 left this incarnation registered/RUNNING */
	t->fiber = 0; t->exec_fiber = 0; t->fexit = 1; t->fgo = 1; pthread_cond_broadcast(thread_fcv(t));
	pthread_mutex_unlock(&flock);
}
/* Senran v76 (RAM): same-address Fiber revival. v75 fibpath proved the churn is
 * fresh sceFiberInitialize per job (init 368392, restart 368389, clone 0,
 * attach 0): restart-in-place cannot help because a new slab slot + host
 * thread are made before the first Run. The narrow fix: a fiber that is
 * finalized while never-started, or started context-less and parked in
 * fiber_park (returned/switched away, NOT blocked in an HLE wait, NOT
 * running), is kept registered under its guest address (cached, dead=1 so
 * Run/Info/waiter checks stay invalid, finalize=0 so the parked strand does
 * not exit) and revived by the next sceFiberInitialize at the SAME address
 * with the new entry/arg/name/context -- the same identity continuity
 * restart-in-place already gives a re-Run. Re-init without finalize over a
 * parked/never-started fiber revives it the same way. Everything else
 * (running, HLE-blocked, contextful started, cross-address, past the cap)
 * keeps v75 kill+alloc exactly. This is NOT v49 general recycling: no
 * struct ever changes guest address, no generation identity, the 5
 * dead-strand fiber_unregister paths and the v74 same-thread restart rule
 * are untouched (a revived fiber has thread=0, no Run caller: finalize
 * severed ownership, so the v73 cross-thread assert shape cannot occur).
 * RECOMP_FIBER_INIT_REUSE=0 restores v75. flock held by callers. */
#define FIBER_CACHE_CAP 128
static int fiber_revivable_locked(Fiber *f) {
	if (!fiber_init_reuse_on() || f->finalize) return 0;
	if (f->cached) return !f->started || f->parked; /* v77: ctxful libult job fibers are the churn */
	if (fiber_dead(f) || f->state == F_RUNNING) return 0;
	return !f->started || (f->parked && f->state == F_SUSPENDED);
}
static Fiber *fiber_revive_candidate_locked(uint32_t addr) {
	Fiber *cand = 0; int n = 0;
	for (Fiber *f = fiber_hash[fiber_hash_of(addr)]; f; f = f->hash_next)
		if (f->addr == addr) { n++; if (fiber_revivable_locked(f)) cand = f; }
	if (n != 1 || !cand) return 0;   /* audit: never pick one incarnation among several at the address */
	/* live (not cached) revival only under the same guest Thread (v74 lesson);
	 * a cached fiber was severed at finalize (thread=0, no Run caller). */
	if (!cand->cached && cand->thread && cand->thread != SELF()) return 0;
	if (cur_fiber == cand) return 0;
	return cand;
}
static void fiber_revive_locked(Fiber *f, uint32_t name, uint32_t entry, uint32_t arg, uint32_t ctx, uint32_t size) {
	if (f->cached) { f->cached = 0; fiber_cached_n--; }
	__atomic_store_n(&f->dead, 0, __ATOMIC_SEQ_CST);
	f->finalize = 0; f->go = 0; f->ended = 0; f->state = F_INIT;
	f->entry = entry; f->arg_init = arg; f->ctx = ctx; f->ctx_size = size;
	f->name = fiber_name_intern((const char *)G(name));
	f->run_arg = 0; f->run_arg_p = 0; f->sp0 = ctx ? (ctx + size) & ~7u : f->priv_sp0; /* v77 sp0 hole */
	if (f->started) f->restart = 1;   /* next resume longjmps to the fresh entry (fiber_park) */
	f->thread = 0;                    /* severed at finalize/re-init; the next Run/Switch owns it */
	__atomic_add_fetch(&fibpath_reuse_n, 1, __ATOMIC_RELAXED);
}
static int fiber_cache_locked(Fiber *f) {   /* finalize path: 1 = kept for same-address re-init */
	if (!fiber_init_reuse_on() || fiber_cached_n >= FIBER_CACHE_CAP) return 0;
	if (f->started && !(f->parked && f->state == F_SUSPENDED)) return 0;
	__atomic_store_n(&f->dead, 1, __ATOMIC_SEQ_CST);   /* invalid to Run/Info/waiters while cached */
	f->go = 0; f->run_arg_p = 0; f->state = F_SUSPENDED;
	fiber_sever_locked(f, 1);
	f->thread = 0;
	f->cached = 1; fiber_cached_n++;
	return 1;
}
static uint32_t fiber_init(Cpu *c, uint32_t fiber, uint32_t name, uint32_t entry, uint32_t arg, uint32_t ctx, uint32_t size) {
	if (!fiber || !entry || !name) return E_FIBER_NULL;
	if (fiber & 7) return E_FIBER_ALIGNMENT;
	if (size && size < 512) return E_FIBER_RANGE;
	if ((!ctx) != (!size) || (size & 7) || (ctx & 7)) return E_FIBER_INVALID;
	pthread_mutex_lock(&flock);
	__atomic_add_fetch(&fibpath_init_n, 1, __ATOMIC_RELAXED);   /* v75 */
	Fiber *f = fiber_revive_candidate_locked(fiber);   /* v76: same-address revival, else fresh alloc */
	int revived = f != 0;
	if (revived) {
		if (!f->cached) fiber_sever_locked(f, 1);   /* re-init without finalize: drop the old ownership first */
		fiber_revive_locked(f, name, entry, arg, ctx, size);
	} else {
		f = fiber_alloc_locked();
		f->addr = fiber; f->entry = entry; f->arg_init = arg; f->ctx = ctx; f->ctx_size = size;
		f->name = fiber_name_intern((const char *)G(name));   /* v75 */
	}
	/* Senran v22: re-initialising a SceFiber whose old incarnation is still blocked in a wait
	 * (libult reuse) kills that incarnation first: it must not stay registered as a waiter and
	 * consume the wake/grant meant for the new incarnation. */
	fiber_kill_at_locked(fiber, f);
	if (!revived) fiber_register_locked(f);
	WR32(fiber, FIBER_TAG); WR32(fiber + 4, 0); WR64(fiber + 8, (uint64_t)(uintptr_t)f);
	pthread_mutex_unlock(&flock);
	signal_kick();
	(void)c;
	return 0;
}
void kernel_report_fibers(void) {
	if (pthread_mutex_trylock(&flock)) { fprintf(stderr, "  stall: fibers (fiber lock held)\n"); return; }
	int n = 0; for (Fiber *f = fiber_list; f; f = f->next) n++;
	fprintf(stderr, "  stall: fibers %d registered, %llu made, 0 recycled, 0 quarantined, %d slabs, 0 deferred (v53: recycling reverted)\n", n,
		(unsigned long long)fiber_created_n, fiber_slab_n);
	for (Fiber *f = fiber_list; f; f = f->next)
		fprintf(stderr, "  stall: fiber %p addr %#x name %.31s state %d started %d go %d finalize %d thread %#x entry %#x ctx %#x+%#x\n",
			(void *)f, f->addr, f->name, (int)f->state, f->started, f->go, f->finalize, f->thread ? f->thread->uid : 0, f->entry, f->ctx, f->ctx_size);
	pthread_mutex_unlock(&flock);
}
/* Senran v19: signal rescue permanently disabled. v17 periodic and v18 one-shot wakes
 * returned from WaitSignal without a libult packet for that strand; libult asserts
 * packet != NULL (Queue.h:825). Never wake a worker without a packet. */
int kernel_signal_rescue_arm(void) { return 0; }
/* Senran v16: a finalized fiber whose host thread was blocked in an HLE wait (not parked in
 * fiber_park) must not resume guest code after wake: its SceFiber tag is cleared and a restarted
 * incarnation may own the same guest stack. Checked at the import dispatch boundary (main.c). */
void kernel_fiber_dead_exit(void) {
	Fiber *f = cur_fiber; if (!f || !strand_dead()) return;
	fprintf(stderr, "    fiber: killed strand %p (%s) woke outside fiber_park; exiting instead of resuming guest code\n", (void *)f, f->name);
	exec_clear_if_owner(f->thread); sched_dead_strand_exit();   /* v23: release token/slot state for the next owner */
	fiber_unregister(f); pthread_exit(0);   /* v67: v48 strand-exit unregister restored */
}
static void h_fiber_init(Cpu *c) { RET(fiber_init(c, A0, A1, A2, A3, STK(0), STK(1))); }   /* (fiber, name, entry, argOnInitialize, addrContext, sizeContext, params[, sdk version]) */
static void h_fiber_opt_param_init(Cpu *c) { if (!A0) { RET(E_FIBER_NULL); return; } memset(G(A0), 0, 128); RET(0); }
static void fiber_stack_private(Fiber *f) {   /* P0c-3: a context-less fiber's stack is its own guest memory, not a carve below the caller */
	if (!f->priv_sp0) f->priv_sp0 = (guest_alloc(0x10000, 16) + 0x10000) & ~7u;
	f->sp0 = f->priv_sp0;
}
static void h_fiber_run(Cpu *c) {   /* (fiber, argOnRunTo, *argOnReturn): from a thread */
	Fiber *f = fiber_of(A0);
	if (!A0) { RET(E_FIBER_NULL); return; }
	if (!f) { RET(E_FIBER_INVALID); return; }
	if (cur_fiber) { RET(E_FIBER_PERMISSION); return; }
	Thread *t = SELF();
	pthread_mutex_lock(&flock);
	if (fiber_of(A0) != f || fiber_dead(f)) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }   /* v22: recheck under flock (finalize/re-init race) */
	if (f->state == F_RUNNING || t->run_active) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }   /* one Run caller owns the fgo channel */
	if (f->ended && f->ctx) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	t->tls = recomp_tpidruro;   /* this host thread IS the thread: its TLS is what its fibers share */
	tls_save43(t); t->run_caller_strand = my_strand();   /* v23: caller parks, token moves to the fiber in fiber_resume */
	if (!f->ctx) {   /* context-less: a fresh start every run, on its own private stack */
		if (f->started) f = fiber_restart_or_clone_locked(f, t);   /* v73/v74: same-thread parked strand restarts in place; else clone+kill */
		fiber_stack_private(f);
	}
	if (fiber_resume(f, t, A1)) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	t->run_active = 1;
	while (!t->fgo) pthread_cond_wait(thread_fcv(t), &flock);
	t->fgo = 0; t->run_active = 0;
	if (t->fexit) { pthread_mutex_unlock(&flock); pthread_exit(0); }   /* the fiber ended the thread */
	uint32_t ret = t->fret_arg;
	pthread_mutex_unlock(&flock);   /* v53: no signal_kick after a clone (v49 addition reverted) */
	if (A2) WR32(A2, ret);
	RET(0);
}
static void h_fiber_return(Cpu *c) {   /* (argOnReturn, *argOnRun): from a fiber, back to its thread */
	Fiber *f = cur_fiber;
	if (!f) { RET(E_FIBER_PERMISSION); return; }
	pthread_mutex_lock(&flock);
	Thread *t = f->thread;
	if (strand_dead()) { pthread_mutex_unlock(&flock); exec_clear_if_owner(t); sched_dead_strand_exit(); fiber_unregister(f); pthread_exit(0); }   /* v22 zombie return; v67 v48 unregister */
	f->state = F_SUSPENDED; f->run_arg_p = A1; t->fiber = 0; if (t->exec_fiber == f) t->exec_fiber = 0; t->fret_arg = A0; t->fgo = 1; pthread_cond_broadcast(thread_fcv(t));
	tls_save43(t);   /* v23: token + slot back to the FiberRun caller; its gate clears TLS 0x41 */
	if (t->run_caller_strand) { exec_transfer(t, t->run_caller_strand, 0); t->s_owner_strand = t->run_caller_strand; t->s_owner_fiber = 0; }
	else exec_clear_if_owner(t);
	fiber_park(f);   /* resumed by a later Run (perhaps from another thread): *argOnRun written */
	pthread_mutex_unlock(&flock);
	RET(0);
}
static void h_fiber_switch(Cpu *c) {   /* (fiber, argOnRunTo, *argOnRun): from a fiber, to another, under the same thread */
	Fiber *f = cur_fiber, *g = fiber_of(A0);
	if (!A0) { RET(E_FIBER_NULL); return; }
	if (!g) { RET(E_FIBER_INVALID); return; }
	if (!f) { RET(E_FIBER_PERMISSION); return; }
	pthread_mutex_lock(&flock);
	if (strand_dead()) { pthread_mutex_unlock(&flock); exec_clear_if_owner(f->thread); sched_dead_strand_exit(); fiber_unregister(f); pthread_exit(0); }   /* v67: v48 strand-exit unregister */
	if (fiber_of(A0) != g || fiber_dead(g)) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }
	if (g->state == F_RUNNING || (g->ended && g->ctx)) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	if (!g->ctx) {
		if (g->started) g = fiber_restart_or_clone_locked(g, f->thread);
		fiber_stack_private(g);   /* P0c-3: its own guest stack, not a carve below this fiber's sp */
	}
	f->state = F_SUSPENDED; f->run_arg_p = A2;
	tls_save43(f->thread);   /* v23: this strand's 0x43, restored when it is switched back to */
	if (fiber_resume(g, f->thread, A1)) { f->state = F_RUNNING; pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	fiber_park(f);
	pthread_mutex_unlock(&flock);   /* v53: no signal_kick after a clone */
	RET(0);
}
static void h_fiber_get_self(Cpu *c) { if (!A0) { RET(E_FIBER_NULL); return; } WR32(A0, cur_fiber ? cur_fiber->addr : 0); RET(0); }   /* (SceFiber **): 0 on a thread */
/* the internal attach pair libult creates its ULT threads with (Vita3K SceFiber.cpp is the
 * reference): give `fiber` its context stack (addrContext..+sizeContext), then run it from the
 * thread / switch to it from the current fiber. The switching fiber is suspended with r0 =
 * SCE_FIBER_OK and its argOnRun pointer saved; the target runs with argOnRunTo. */
static void fiber_attach_context(Fiber *g, uint32_t a, uint32_t sz) {
	if (a && sz) { g->ctx = a; g->ctx_size = sz; g->sp0 = (a + sz) & ~7u; }
}
/* P0b store-trace window (rt.h's WR accessors log into it): the worker's CAS state word. */
uint32_t recomp_watch_lo, recomp_watch_hi;
void recomp_watch_write(uint32_t a, uint32_t v, int width) {
	extern const char *recomp_cur_tname(void); extern __thread uint32_t recomp_last_pc;
	fprintf(stderr, "    watch write ea=%#x val=%#x w=%d pc=%#x last=%#x tid=%#x thread=%s fib=%#x hf=%p ret=%p\n",
		a, v, width, cur_fiber && cur_fiber_cpu ? cur_fiber_cpu->r[15] : (SELF() && SELF()->cpu ? SELF()->cpu->r[15] : 0), recomp_last_pc, cur_tid, recomp_cur_tname(),
		cur_fiber ? cur_fiber->addr : 0, (void *)cur_fiber, __builtin_return_address(0));
}

/* P0c-1: the ULT creation/parent-ownership chain trace (RECOMP_ULT_TRACE=1; compiled in always,
 * quiet when the env is unset). The generated libult code's spawn/adopt/parent-write sites call
 * this with an event tag and four values (per site's meaning: adopt carries the thread's current
 * parent in d, parent-* writers the value they write in b). The record table remembers each
 * object's parent as last WRITTEN by a traced writer and flags any observed change with no
 * writer in between (ULT-DIVERGENCE: the "corrupted parent" discriminator -- a producer outside
 * the traced chain, e.g. a host-side bulk copy or the fn_8c0071ae link write). Logged per event:
 * the host thread (name/uid), its fiber and scheduler slot state at the moment of the event. */
static int ult_tr_on(void) { static int on = -1; if (on < 0) on = getenv("RECOMP_ULT_TRACE") != 0; return on; }
static void ult_tr_arm_watch(void) {  /* RECOMP_WATCH_FIXED=<addr>,<len>: write-watch on a fixed window */
	static int done;
	if (done) return;
	done = 1;
	const char *wf = getenv("RECOMP_WATCH_FIXED");
	if (wf && *wf) {
		recomp_watch_lo = (uint32_t)strtoul(wf, NULL, 0);
		const char *cma = strchr(wf, ',');
		recomp_watch_hi = cma ? (uint32_t)strtoul(cma + 1, NULL, 0) : 8u;
		fprintf(stderr, "watch-fixed lo=%#x hi=%#x\n", recomp_watch_lo, recomp_watch_hi);
	}
}
void recomp_watch_fixed_arm(void) { ult_tr_arm_watch(); }   /* main.c, at start: the window watched from the first instruction */
#define ULT_TR_MAX 96
static struct { uint32_t obj, parent; unsigned seq; const char *writer; } ult_tr_objs[ULT_TR_MAX];
static unsigned ult_tr_seq;
void recomp_ult_trace(const char *tag, uint32_t a, uint32_t b, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {
	ult_tr_arm_watch();
	if (!ult_tr_on()) return;
	unsigned seq = ++ult_tr_seq;
	int is_writer = !strncmp(tag, "parent-", 7),
	    is_adopt = tag[0] == 'a' && tag[1] == 'd';   /* adopt-A..D */
	if (a && (is_writer || is_adopt)) {
		int slot = -1;
		for (int i = 0; i < ULT_TR_MAX; i++) {
			if (ult_tr_objs[i].obj == a) { slot = i; break; }
			if (slot < 0 && !ult_tr_objs[i].obj) slot = i;
		}
		if (slot >= 0) {
			if (is_writer) {
				ult_tr_objs[slot].obj = a; ult_tr_objs[slot].parent = b;
				ult_tr_objs[slot].seq = seq; ult_tr_objs[slot].writer = tag;
			} else if (!ult_tr_objs[slot].obj) {
				ult_tr_objs[slot].obj = a; ult_tr_objs[slot].parent = d;
				ult_tr_objs[slot].seq = seq; ult_tr_objs[slot].writer = "first-seen";
			} else if (ult_tr_objs[slot].parent != d) {
				fprintf(stderr, "ULT-DIVERGENCE obj=%#x parent now %#x (last written %#x by %s at seq %u) at %s seq %u\n",
					a, d, ult_tr_objs[slot].parent, ult_tr_objs[slot].writer, ult_tr_objs[slot].seq, tag, seq);
				ult_tr_objs[slot].parent = d; ult_tr_objs[slot].seq = seq; ult_tr_objs[slot].writer = "observed-change";
			}
		}
	}
	uint32_t ultid = 0;   /* the ULT current-thread slot (key 0x43): distinguishes ULT streams on one fiber */
	if (SELF()->tls_keys) ultid = RD32(SELF()->tls_keys + 4 * 0x43);
	fprintf(stderr, "ult-trace %u %s a=%#x b=%#x d=%#x e=%#x f=%#x g=%#x thr=%s tid=%#x fib=%#x hf=%p ult=%#x s=%d\n",
		seq, tag, a, b, d, e, f, g, recomp_cur_tname(), cur_tid, cur_fiber ? cur_fiber->addr : 0,
		(void *)cur_fiber, ultid, SELF()->s_state);
}

static void h_fiber_attach_and_switch(Cpu *c) {   /* (fiber, addrContext, sizeContext, argOnRunTo, *argOnRun) */
	Fiber *f = cur_fiber, *g = fiber_of(A0);
	static int attach_log = -1; if (attach_log < 0) { const char *e = getenv("RECOMP_FIBER_ATTACH_LOG"); attach_log = e && *e && *e != '0'; }
	if (attach_log && A0 && !(A0 & 3)) {
		fprintf(stderr, "fiber attach: %#x registered=%d; obj-full:", A0, g != 0);
		for (int i = -8; i < 48; i++) { if (!((i + 8) % 8)) fprintf(stderr, "\n    [%02x]", 4 * i); fprintf(stderr, " %08x", RD32(A0 + 4 * i)); }
		fprintf(stderr, "\n    ctx-bottom:");
		if (A1 && A2) for (uint32_t a = A1; a < A1 + 80; a += 4) fprintf(stderr, " %08x", RD32(a));
		fprintf(stderr, "\n    ctx-top:");
		if (A1 && A2) for (uint32_t a = (A1 + A2 - 48) & ~3u; a < A1 + A2; a += 4) fprintf(stderr, " %08x", RD32(a));
		fprintf(stderr, "\n    argOnRun@%#x:", STK(0) & ~1u);
		if (STK(0) > 0x10000) for (int i = -4; i < 12; i++) fprintf(stderr, " %08x", RD32((STK(0) & ~1u) + 4 * i));
		{ uint32_t dp = RD32(A0 + 0x94);   /* obj+0xb4: the r5 descriptor */
			fprintf(stderr, "\n    desc@%#x:", dp);
			if (dp > 0x10000) { for (int i = 0; i < 12; i++) fprintf(stderr, " %08x", RD32(dp + 4 * i));
				uint32_t own = RD32(dp); fprintf(stderr, "  cas@%#x=%08x", own + 0xa0, own > 0x10000 ? RD32(own + 0xa0) : 0);
				if (own > 0x10000) { recomp_watch_lo = own + 0xa0; recomp_watch_hi = 8; } } }   /* P0b: watch the CAS word from here on */
		fprintf(stderr, "  [ctx %#x size %#x arg %#x]\n", A1, A2, A3);
	}
	if (!A0) { RET(E_FIBER_NULL); return; }
	if (!f) { RET(E_FIBER_PERMISSION); return; }
	pthread_mutex_lock(&flock);
	if (strand_dead()) { pthread_mutex_unlock(&flock); exec_clear_if_owner(f->thread); sched_dead_strand_exit(); fiber_unregister(f); pthread_exit(0); }   /* v67: v48 strand-exit unregister */
	g = fiber_of(A0);   /* v22: recheck under flock -- two attaches to one blank struct must not both create */
	if (g && fiber_dead(g)) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }
	if (g && (g->state == F_RUNNING || (g->ended && g->ctx))) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	if (!g) {   /* a fresh SceFiber: the attach CREATES the worker fiber and switches into it.
	             * The reference asserts !fiber->addrContext here and runs the fiber at its entry
	             * (SceFiberEntry(argOnInitialize, argOnRun)); the guest's struct is blank at this
	             * point (measured, exp 7), so the entry comes from the spawning fiber itself --
	             * the ULT worker is another incarnation of the same entry shape (the 8 f0
	             * scheduler fibers all run fn_8c009536(obj); exp 8). */
		if (!A1 || !A2 || (A2 & 7) || (A1 & 7) || !f->entry) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }
		fiber_kill_at_locked(A0, 0);   /* v22: an old incarnation at this address may still be blocked in a wait */
		__atomic_add_fetch(&fibpath_attach_n, 1, __ATOMIC_RELAXED);   /* v75: attach over a blank SceFiber */
		g = fiber_alloc_locked();   /* slab slot (v47), never reused (v53) */
		g->addr = A0; g->entry = f->entry; g->arg_init = f->arg_init;
		fiber_register_locked(g);
		g->ctx = A1; g->ctx_size = A2;
		g->name = f->name;   /* v75: interned, shared with the spawning fiber (was a %.24s copy) */
		WR32(A0, FIBER_TAG); WR32(A0 + 4, 0); WR64(A0 + 8, (uint64_t)(uintptr_t)g);
	}
	if (!g->ctx && g->started && !(A1 && A2)) g = fiber_restart_or_clone_locked(g, f->thread);   /* v22/v73: context-less started target restarts, as Run/Switch do */
	fiber_attach_context(g, A1, A2);
	f->state = F_SUSPENDED; f->run_arg_p = STK(0);
	tls_save43(f->thread);   /* v23 */
	if (fiber_resume(g, f->thread, A3)) { f->state = F_RUNNING; pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	fiber_park(f);
	pthread_mutex_unlock(&flock);   /* v53: no signal_kick after a clone */
	RET(0);
}
static void h_fiber_attach_and_run(Cpu *c) {   /* (fiber, addrContext, sizeContext, argOnRunTo, *argOnReturn) */
	Fiber *f = fiber_of(A0);
	if (!A0) { RET(E_FIBER_NULL); return; }
	if (!f) { RET(E_FIBER_INVALID); return; }
	if (cur_fiber) { RET(E_FIBER_PERMISSION); return; }
	Thread *t = SELF();
	pthread_mutex_lock(&flock);
	if (fiber_of(A0) != f || fiber_dead(f)) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }
	if (f->state == F_RUNNING || t->run_active || (f->ended && f->ctx)) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	t->tls = recomp_tpidruro;   /* this host thread IS the thread: its TLS is what its fibers share */
	tls_save43(t); t->run_caller_strand = my_strand();   /* v23 */
	if (!f->ctx && f->started && !(A1 && A2)) f = fiber_restart_or_clone_locked(f, t);
	fiber_attach_context(f, A1, A2);
	if (fiber_resume(f, t, A3)) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	t->run_active = 1;
	while (!t->fgo) pthread_cond_wait(thread_fcv(t), &flock);
	t->fgo = 0; t->run_active = 0;
	if (t->fexit) { pthread_mutex_unlock(&flock); pthread_exit(0); }   /* the fiber ended the thread */
	uint32_t ret = t->fret_arg;
	pthread_mutex_unlock(&flock);   /* v53: no signal_kick after a clone */
	if (STK(0)) WR32(STK(0), ret);
	RET(0);
}
static void h_fiber_finalize(Cpu *c) {
	Fiber *f = fiber_of(A0);
	if (!A0) { RET(E_FIBER_NULL); return; }
	if (!f) { RET(E_FIBER_INVALID); return; }
	pthread_mutex_lock(&flock);
	if (fiber_of(A0) != f || fiber_dead(f)) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }
	if (f->state == F_RUNNING) { pthread_mutex_unlock(&flock); RET(E_FIBER_STATE); return; }
	WR32(f->addr, 0); WR64(f->addr + 8, 0);
	if (!fiber_cache_locked(f)) {   /* v76: parked/never-started kept for same-address re-init */
		fiber_kill_locked(f, 1);   /* v22: dead incarnation; parked strand exits, blocked strand aborts privately */
		if (!f->started) fiber_unregister_locked(f);
	}
	pthread_mutex_unlock(&flock);
	signal_kick();
	RET(0);
}
static void h_fiber_info(Cpu *c) {   /* (fiber, *SceFiberInfo 0x170): entry, argOnInitialize, addrContext, sizeContext, name[32], sizeContextMargin */
	if (!A0 || !A1) { RET(E_FIBER_NULL); return; }
	pthread_mutex_lock(&flock);
	Fiber *f = fiber_of(A0);
	if (!f || fiber_dead(f)) { pthread_mutex_unlock(&flock); RET(E_FIBER_INVALID); return; }
	memset(G(A1), 0, 0x170);
	WR32(A1, f->entry); WR32(A1 + 4, f->arg_init); WR32(A1 + 8, f->ctx); WR32(A1 + 12, f->ctx_size); memcpy(G(A1 + 16), f->name, 32); WR32(A1 + 48, 0xffffffffu);
	pthread_mutex_unlock(&flock);
	RET(0);
}

/* ---- odds and ends of the thread manager */
static void h_lwmutex_info(Cpu *c) {   /* (work, *SceKernelLwMutexInfo 0x40) */
	Obj *o = by_work(A0, LWMUTEX);
	if (!o) { RET(E_UNKNOWN_LW_MUTEX_ID); return; }
	if (!A1 || RD32(A1) != 0x40) { RET(A1 ? E_INVALID_ARGUMENT_SIZE : E_ILLEGAL_ADDR); obj_put(o); return; }
	pthread_mutex_lock(&o->m);
	WR32(A1 + 4, o->uid); memcpy(G(A1 + 8), o->name, 32); WR32(A1 + 0x28, o->attr); WR32(A1 + 0x2c, o->work);
	WR32(A1 + 0x30, (uint32_t)o->init); WR32(A1 + 0x34, (uint32_t)o->count); WR32(A1 + 0x38, o->owner); WR32(A1 + 0x3c, (uint32_t)o->nwait);
	pthread_mutex_unlock(&o->m);
	obj_put(o); RET(0);
}
/* (SceKernelCallFrame *buf, bytes, *numFrames, mode): the recompiled code keeps no guest frames to walk -- an empty backtrace */
static void h_backtrace_self(Cpu *c) { if (A2) WR32(A2, 0); RET(0); }

/* a named semaphore/mutex opened by another part of the program: found by its name among the created ones */
static void open_named(Cpu *c, int kind) {
	const char *name = A0 ? (const char *)G(A0) : "";
	uint32_t found = 0;
	klock_take();
	for (int i = nobjs - 1; i >= 0 && !found; i--) { Obj *o = obj_at((uint32_t)i); if (o && o->kind == kind && !o->deleted && o->name[0] && !strcmp(o->name, name)) found = o->uid; }
	klock_give();
	RET(found ? found : E_UID_CANNOT_FIND_BY_NAME);
}
static void h_open_sema(Cpu *c) { open_named(c, SEMA); }
static void h_open_mutex(Cpu *c) { open_named(c, MUTEX); }

/* sceKernelGetTLSAddr(key): a word of per-thread storage per key (0..255; the C library keeps
 * errno and its per-thread state there) */
/* __tls_get_addr(const TlsIndex *ti): the address, in the calling thread, of a module's thread-local
 * variable -- the thread's TLS block (TPIDRURO points at it; tls_block() lays the executable's TLS
 * template at its start) plus the variable's offset. ti->module is 0xffffffff for the executable,
 * the only module whose TLS the games address this way (Killzone keeps its per-thread Thread
 * object there; as a silent stub returning 0 its thread trampoline stored the object at guest
 * address 0 and every wait read [0] + 0xc). */
static void h_tls_get_addr(Cpu *c) {
	uint32_t module = RD32(A0), off = RD32(A0 + 4);
	static int warned;
	if (module != 0xffffffffu && !warned++) fprintf(stderr, "    __tls_get_addr: module %#x offset %#x (taken as the executable's block)\n", module, off);
	static int trace = -1; if (trace < 0) trace = getenv("RECOMP_LOG_TLS") != 0;
	if (trace) fprintf(stderr, "    tls t%#x +%#x holds %#x (lr %#x)\n", cur_tid, off, RD32(recomp_tpidruro + off), c->r[14]);
	RET(recomp_tpidruro + off);
}
static void h_tls_addr(Cpu *c) {   /* the guest thread's, not the host thread's: a fiber shares its thread's keys */
	Thread *t = SELF();
	(void)tls_keys_of(t);
	if (exec_is_owner(t)) tls_restore_strand(t);   /* v23: 0x41/0x43 are this strand's at the read point (pure import: no dispatch gate) */
	RET(A0 < 256 ? t->tls_keys + 4 * A0 : 0);
}
/* CRI audit: sceKernelGetSystemTimeWide shares sysmem.c's clock-spin bucket
 * (weak: kernel_test links kernel.c without sysmem.c and keeps the plain read) */
__attribute__((weak)) int recomp_time_spin_sleep(Cpu *c, uint64_t t);
static void h_system_time_wide(Cpu *c) { uint64_t t = guest_time_us(); if (recomp_time_spin_sleep && recomp_time_spin_sleep(c, t)) t = guest_time_us(); c->r[0] = (uint32_t)t; c->r[1] = (uint32_t)(t >> 32); }
/* the kernel timers (CreateTimer/StartTimer/GetTimerTimeWide): the game's task subsystem keeps its
 * deadlines on one of these -- with a stub that always read 0 its poll conditions could never fire.
 * Reference semantics (Vita3K Timer, kernel/src/sync_primitives.cpp + SceThreadmgr.cpp): a restart
 * continues the count from where it stopped, start() on a running timer returns 1, stop() returns 1
 * when it froze and 0 when it was already stopped, an unknown timer id is SCE_KERNEL_ERROR_UNKNOWN_
 * TIMER_ID (0x80028241) and the Wide query gives all ones for one (an error code could be taken
 * for a time). */
#define E_UNKNOWN_TIMER 0x80028241u
static void h_create_timer(Cpu *c) { Obj *o = new_obj(TIMER, A0, A1); RET(o->uid); obj_put(o); }   /* (name, attr, opt) */
static void h_start_timer(Cpu *c) {
	Obj *o = by_uid(A0, TIMER); if (!o) { RET(E_UNKNOWN_TIMER); return; }
	if (o->t_running) { obj_put(o); RET(1); return; }   /* already running: 1 (Timer::start) */
	o->t_start = mono_us() - (o->t_stop - o->t_start); o->t_running = 1; obj_put(o); RET(0);   /* continues where it stopped */
}
static void h_stop_timer(Cpu *c) {
	Obj *o = by_uid(A0, TIMER); if (!o) { RET(E_UNKNOWN_TIMER); return; }
	if (!o->t_running) { obj_put(o); RET(0); return; }   /* already stopped: 0 (Timer::stop) */
	o->t_stop = mono_us(); o->t_running = 0; obj_put(o); RET(1);
}
static uint64_t timer_us(Obj *o) { return (o->t_running ? mono_us() : o->t_stop) - o->t_start; }
static void h_get_timer_time_wide(Cpu *c) {
	Obj *o = by_uid(A0, TIMER);
	uint64_t t = o ? timer_us(o) : ~0ull;   /* unknown timer: all ones, not an error code */
	obj_put(o);
	c->r[0] = (uint32_t)t; c->r[1] = (uint32_t)(t >> 32);
}
static void h_get_timer_time(Cpu *c) {
	Obj *o = by_uid(A0, TIMER); if (!o) { RET(E_UNKNOWN_TIMER); return; }
	WR64(A1, timer_us(o)); obj_put(o); RET(0);   /* (uid, SceKernelTimerTime *t) */
}
/* DeleteTimer and SetTimerTimeWide (merged from PersonaDancingRecomp 23a5426, which the movie player of Persona 4:
 * Dancing All Night calls): Set returns the previous time and the count goes on from the new one */
static void h_delete_timer(Cpu *c) { h_delete_uid(c, TIMER, E_UNKNOWN_TIMER); }
static void h_set_timer_time_wide(Cpu *c) {   /* (uid, SceUInt64 in r2:r3) -> the previous time in r0:r1 */
	Obj *o = by_uid(A0, TIMER);
	uint64_t old = o ? timer_us(o) : ~0ull, v = (uint64_t)c->r[3] << 32 | c->r[2];
	if (o) { uint64_t now = o->t_running ? mono_us() : o->t_stop; o->t_start = now - v; }
	obj_put(o);
	c->r[0] = (uint32_t)old; c->r[1] = (uint32_t)(old >> 32);
}

/* the program's process parameters (mkimage.py's PPRM): older C libraries read their heap size
 * there; the standard streams are the console's TTYs, i.e. the host's */
uint32_t process_param;
static void h_process_param(Cpu *c) { RET(process_param); }
/* the SDK version the program was built with (SceLibKernel 9F793F84: libkernel's own copy of the
 * process parameters' +0xc, read at its start; 0 without valid ones) -- libgxm picks behaviour by it */
static void h_sdk_version(Cpu *c) { RET(process_param && RD32(process_param + 4) == 0x32505350u && RD32(process_param + 8) ? RD32(process_param + 0xc) : 0); }
/* (pid, buffer, size): the title id (RECOMP_TITLE, which vitarecomp sets) */
static void h_title_id(Cpu *c) {
	const char *t = getenv("RECOMP_TITLE");
	if (!A1 || !A2) { RET(0x80020001u); return; }
	snprintf((char *)G(A1), A2, "%s", t ? t : "");
	RET(0);
}
static void h_is_game_budget(Cpu *c) { RET(1); }   /* a game, not a system application */
static void h_std_stream(Cpu *c, int fd) { (void)c; extern uint32_t io_guest_fd(int fd); RET(io_guest_fd(dup(fd))); }
static void h_stdin(Cpu *c) { h_std_stream(c, 0); }
static void h_stdout(Cpu *c) { h_std_stream(c, 1); }
static void h_stderr(Cpu *c) { h_std_stream(c, 2); }

static void h_random_number(Cpu *c) { if (!A0) { RET(0x80020001u); return; } plat_random(G(A0), A1); RET(0); }   /* sceKernelGetRandomNumber(buf, size): libssl seeds its RNG with it */
const HleEntry hle_kernel[] = {
	{"sceKernelGetRandomNumber", h_random_number},
	{"sceUltWaitingQueueResourcePoolGetWorkAreaSize", h_ult_pool_size}, {"_sceUltWaitingQueueResourcePoolCreate", h_zero_ok},
	{"sceUltWaitingQueueResourcePoolDestroy", h_zero_ok},
	{"_sceUltSemaphoreCreate", h_ult_sema_create}, {"sceUltSemaphoreAcquire", h_ult_sema_acquire},
	{"sceUltSemaphoreTryAcquire", h_ult_sema_try}, {"sceUltSemaphoreRelease", h_ult_sema_release}, {"sceUltSemaphoreDestroy", h_ult_sema_destroy},
	{"_sceUltMutexOptParamInitialize", h_zero_ok}, {"_sceUltMutexCreate", h_ult_mutex_create}, {"sceUltMutexLock", h_ult_mutex_lock},
	{"sceUltMutexTryLock", h_ult_mutex_trylock}, {"sceUltMutexUnlock", h_ult_mutex_unlock}, {"sceUltMutexDestroy", h_ult_mutex_destroy},
	{"_sceUltConditionVariableCreate", h_ult_cond_create}, {"sceUltConditionVariableWait", h_ult_cond_wait},
	{"sceUltConditionVariableSignal", h_ult_cond_signal}, {"sceUltConditionVariableSignalAll", h_ult_cond_signal_all},
	{"sceUltConditionVariableDestroy", h_ult_cond_destroy},
	{"sceKernelGetThreadId", h_get_thread_id}, {"sceKernelGetProcessId", h_get_process_id}, {"sceKernelCreateThread", h_create_thread},
	{"sceKernelStartThread", h_start_thread}, {"sceKernelExitThread", h_exit_thread},
	{"sceKernelExitDeleteThread", h_exit_delete_thread},
	{"SceThreadmgr_0C8A38E1", h_exit_thread},   /* the system call under libkernel's sceKernelExitThread (the same NID in SceThreadmgrForDriver) */
	{"sceKernelWaitThreadEnd", h_wait_thread_end}, {"sceKernelWaitThreadEndCB", h_wait_thread_end_cb},
	{"sceKernelWaitSignal", h_wait_signal}, {"_sceKernelWaitSignal", h_wait_signal},
	{"sceKernelWaitSignalCB", h_wait_signal_cb}, {"_sceKernelWaitSignalCB", h_wait_signal_cb},
	{"sceKernelSendSignal", h_send_signal}, {"_sceKernelSendSignal", h_send_signal},
	{"sceKernelGetThreadExitStatus", h_thread_exit_status}, {"sceKernelDeleteThread", h_delete_thread},
	{"sceKernelDelayThread", h_delay}, {"sceKernelDelayThreadCB", h_delay_cb},
	{"sceKernelGetThreadInfo", h_thread_info}, {"sceKernelGetThreadCurrentPriority", h_thread_current_priority},
	{"sceKernelChangeThreadPriority", h_change_priority}, {"sceKernelGetThreadCpuAffinityMask", h_thread_affinity},
	{"sceKernelChangeThreadCpuAffinityMask", h_change_affinity}, {"sceKernelChangeThreadVfpException", h_zero_ok},
	{"sceKernelRegisterThreadEventHandler", h_register_thread_event}, {"sceKernelUnregisterThreadEventHandler", h_unregister_thread_event},
	{"sceKernelExitProcess", h_exit_process}, {"sceKernelCallModuleExit", h_exit_process}, {"sceKernelCallAbortHandler", h_abort_handler},
	{"sceKernelGetTLSAddr", h_tls_addr}, {"__tls_get_addr", h_tls_get_addr}, {"sceKernelGetProcessParam", h_process_param}, {"sceKernelGetSystemTimeWide", h_system_time_wide},
	{"sceKernelCreateTimer", h_create_timer}, {"sceKernelStartTimer", h_start_timer}, {"sceKernelStopTimer", h_stop_timer},
	{"sceKernelGetTimerTimeWide", h_get_timer_time_wide}, {"sceKernelGetTimerTime", h_get_timer_time},
	{"sceKernelDeleteTimer", h_delete_timer}, {"sceKernelSetTimerTimeWide", h_set_timer_time_wide},
	{"SceLibKernel_9F793F84", h_sdk_version}, {"sceKernelGetProcessTitleId", h_title_id}, {"sceKernelIsGameBudget", h_is_game_budget},
	{"sceKernelGetStdin", h_stdin}, {"sceKernelGetStdout", h_stdout}, {"sceKernelGetStderr", h_stderr},
	{"sceKernelCreateSema", h_create_sema}, {"sceKernelCreateSema_16XX", h_create_sema},
	{"sceKernelWaitSema", h_wait_sema}, {"sceKernelWaitSemaCB", h_wait_sema_cb}, {"sceKernelPollSema", h_poll_sema},
	{"sceKernelSignalSema", h_signal_sema}, {"sceKernelDeleteSema", h_delete_sema}, {"sceKernelGetSemaInfo", h_sema_info},
	{"sceKernelOpenSema", h_open_sema}, {"sceKernelCloseSema", h_zero_ok}, {"sceKernelOpenMutex", h_open_mutex}, {"sceKernelCloseMutex", h_zero_ok},
	{"sceKernelCreateEventFlag", h_create_evf}, {"sceKernelWaitEventFlag", h_wait_evf}, {"sceKernelWaitEventFlagCB", h_wait_evf_cb},
	{"sceKernelPollEventFlag", h_poll_evf}, {"sceKernelSetEventFlag", h_set_evf}, {"sceKernelClearEventFlag", h_clear_evf},
	{"sceKernelCancelEventFlag", h_cancel_evf},
	{"sceKernelDeleteEventFlag", h_delete_evf}, {"sceKernelGetEventFlagInfo", h_evf_info},
	{"sceKernelGetThreadmgrUIDClass", h_uid_class},
	{"sceKernelCreateSimpleEvent", h_create_sevent}, {"sceKernelDeleteSimpleEvent", h_delete_sevent}, {"sceKernelWaitEvent", h_wait_sevent}, {"sceKernelWaitEventCB", h_wait_sevent_cb},
	{"sceKernelPollEvent", h_poll_sevent}, {"sceKernelSetEvent", h_set_sevent}, {"sceKernelGetEventPattern", h_get_sevent_pattern}, {"sceKernelClearEvent", h_clear_sevent},
	{"sceKernelCreateMutex", h_create_mutex}, {"sceKernelLockMutex", h_lock_mutex}, {"sceKernelLockMutexCB", h_lock_mutex_cb},
	{"sceKernelTryLockMutex", h_trylock_mutex}, {"sceKernelUnlockMutex", h_unlock_mutex}, {"sceKernelDeleteMutex", h_delete_mutex}, {"sceKernelGetMutexInfo", h_mutex_info},
	{"sceKernelCreateCond", h_create_cond}, {"sceKernelWaitCond", h_wait_cond}, {"sceKernelWaitCondCB", h_wait_cond_cb}, {"sceKernelSignalCond", h_signal_cond},
	{"sceKernelSignalCondAll", h_signal_cond_all}, {"sceKernelSignalCondTo", h_signal_cond_to}, {"sceKernelDeleteCond", h_delete_cond}, {"sceKernelGetCondInfo", h_cond_info},
	{"sceKernelCreateLwMutex", h_create_lwmutex}, {"sceKernelLockLwMutex", h_lock_lwmutex}, {"sceKernelLockLwMutexCB", h_lock_lwmutex_cb},
	{"sceKernelTryLockLwMutex", h_trylock_lwmutex}, {"sceKernelUnlockLwMutex", h_unlock_lwmutex},
	{"sceKernelLockLwMutex2", h_lock_lwmutex}, {"sceKernelUnlockLwMutex2", h_unlock_lwmutex},
	{"sceKernelDeleteLwMutex", h_delete_lwmutex},
	{"sceKernelCreateLwCond", h_create_lwcond}, {"sceKernelWaitLwCond", h_wait_lwcond}, {"sceKernelWaitLwCondCB", h_wait_lwcond_cb},
	{"sceKernelSignalLwCond", h_signal_lwcond}, {"sceKernelSignalLwCondAll", h_signal_lwcond_all}, {"sceKernelSignalLwCondTo", h_signal_lwcond_to},
	{"sceKernelDeleteLwCond", h_delete_lwcond}, {"sceKernelGetLwMutexInfo", h_lwmutex_info},
	{"sceKernelCreateCallback", h_create_callback}, {"sceKernelDeleteCallback", h_delete_callback}, {"sceKernelNotifyCallback", h_notify_callback},
	{"sceKernelCancelCallback", h_cancel_callback}, {"sceKernelGetCallbackCount", h_callback_count}, {"sceKernelCheckCallback", h_check_callback},
	{"sceKernelGetCallbackInfo", h_callback_info},
	{"sceKernelCreateRWLock", h_create_rwlock}, {"sceKernelDeleteRWLock", h_delete_rwlock},
	{"sceKernelLockReadRWLock", h_lock_read_rwlock}, {"sceKernelLockReadRWLockCB", h_lock_read_rwlock_cb},
	{"sceKernelLockWriteRWLock", h_lock_write_rwlock}, {"sceKernelLockWriteRWLockCB", h_lock_write_rwlock_cb},
	{"sceKernelTryLockReadRWLock", h_trylock_read_rwlock}, {"sceKernelTryLockWriteRWLock", h_trylock_write_rwlock},
	{"sceKernelUnlockReadRWLock", h_unlock_read_rwlock}, {"sceKernelUnlockWriteRWLock", h_unlock_write_rwlock}, {"sceKernelGetRWLockInfo", h_rwlock_info},
	{"sceKernelCreateMsgPipe", h_create_msgpipe}, {"sceKernelDeleteMsgPipe", h_delete_msgpipe},
	{"sceKernelSendMsgPipe", h_send_msgpipe}, {"sceKernelSendMsgPipeCB", h_send_msgpipe_cb}, {"sceKernelTrySendMsgPipe", h_trysend_msgpipe},
	{"sceKernelReceiveMsgPipe", h_receive_msgpipe}, {"sceKernelReceiveMsgPipeCB", h_receive_msgpipe_cb}, {"sceKernelTryReceiveMsgPipe", h_tryreceive_msgpipe},
	{"sceKernelCancelMsgPipe", h_cancel_msgpipe}, {"sceKernelGetMsgPipeInfo", h_msgpipe_info},
	{"_sceFiberInitializeImpl", h_fiber_init}, {"_sceFiberInitializeWithInternalOptionImpl", h_fiber_init}, {"sceFiberOptParamInitialize", h_fiber_opt_param_init},
	{"sceFiberRun", h_fiber_run}, {"sceFiberSwitch", h_fiber_switch}, {"sceFiberReturnToThread", h_fiber_return}, {"sceFiberGetSelf", h_fiber_get_self},
	{"_sceFiberAttachContextAndRun", h_fiber_attach_and_run}, {"_sceFiberAttachContextAndSwitch", h_fiber_attach_and_switch},
	{"sceFiberFinalize", h_fiber_finalize}, {"sceFiberGetInfo", h_fiber_info},
	{"sceKernelBacktraceSelf", h_backtrace_self},
	{0, 0},
};
