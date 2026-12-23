/* Senran v10/v11: host thread placement on a big.LITTLE phone (thread_place.c).
 * The serial draw-translation worker, guest threads pinned by the game to one Vita
 * core, and the window/present thread each get their own big core (highest
 * cpu_capacity) when there are enough; guest threads on USER_ALL / a multi-core mask /
 * unpinned share the big set together (v11, minus the aq core); build/fence helper
 * threads go to the little cores. Best-effort and logged; RECOMP_THREAD_PLACE=0 turns
 * it all off, RECOMP_THREAD_PLACE_AQ=0 / _GUEST=0 / _GUEST_ALL=0 / _WINDOW=0 one role.
 * No-op off Linux or when cpu_capacity is missing/uniform. */
#ifndef THREAD_PLACE_H
#define THREAD_PLACE_H
#include <stdint.h>
void thread_place_aq(void);                                  /* the gfx draw worker (gfx_dispatch.c) */
void thread_place_window(void);                              /* the SDL window/present thread (window.c) */
void thread_place_guest(const char *name, uint32_t affinity); /* a guest thread (kernel.c): single-core mask -> own big core; multi/USER_ALL/0 -> the big set */
void thread_place_fiber(const char *name); /* a job fiber strand (kernel.c fiber_main/fiber_park): Dynamic exactly-2-big named job fibers -> big set; cheap no-op otherwise/repeat */
void thread_place_little(const char *what);
void thread_place_little_2big(const char *what); /* vc215: helper threads that inherited a pinned creator's big core -> little set, Dynamic exactly-2-big only, no-op otherwise */
int thread_place_big_cores(void); /* v107: topology big-core count (0 unknown/uniform) */                  /* helper threads: the little cores */
void thread_place_audio_host(const char *name); /* v112 Dynamic: identifiable host audio callback (Cubeb/AAudio): big minus aq, nice -16 best-effort; no-op in other modes */
int thread_place_dynamic_on(void); /* v112: thread_mode == 3 */
#endif
